// SPDX-License-Identifier: GPL-3.0-or-later
// One reliable, ordered message stream between this process and one member of the co-op channel (one connection; nxrt/coop_channel.h has
// the wire format). Pure protocol state: no sockets, no threads, no locks; the pump thread (coop_channel.cpp) owns it, feeds it the DATA and
// ACK bodies that arrive and sends the DATA bodies it produces.
//   Sending    queue() takes whole messages; pump() cuts them into fragments as the window opens (kWindow frames unacknowledged) and
//              sends a frame again when its timer runs out (2 x the smoothed round trip + 20 ms, 100 ms .. 2 s, doubled per retry, at
//              most 2 s), or sooner when a frame sent after it has arrived (acknowledged or reported kept early in sack) and it has
//              been out for one smoothed round trip (at least 20 ms, the reordering allowance); that rule repeats for a resent frame
//              lost again, so one loss costs about a round trip, not a timer. Frames reported kept early are not sent again.
//              Retransmits carry the current acknowledgement.
//   Receiving  on_data() keeps frames up to kWindow ahead of the next expected one, consumes them in order, rebuilds messages and hands
//              each complete one to done. A frame already consumed is only acknowledged again.
//   Desync     The two ends of a stream can disagree for good when one end started over and the other did not (a member that met us
//              again under an id it had already seen, 0.20.1: the receiver expects seq 1, the sender only sends past what it was told
//              arrived, and an acknowledgement below what was already acknowledged is ignored as old). Frames that cannot belong to a
//              stream both ends share are counted per direction: DATA beyond the window against our receiving, an acknowledgement
//              below una or past what we sent against our sending, each only kDesyncMs or more after that direction last moved on (one direction can work
//              while the other is stuck: 0.20.1, the member's sends arrived, nothing of the authority's did). desynced() is true at
//              kDesyncFrames in either, and the channel then drops the member so both ends meet again with fresh streams. Late
//              copies come within a round trip or two of progress, which resets the count.
//   Stall      A member can keep the connection alive (its keepalives arrive) and still never move our sending on: its receive path is
//              stuck, or every acknowledgement it sends is lost. That is no desync (nothing odd arrives), so it is watched on its own:
//              tx_stalled() is true when frames have been in flight for kTxStallMs without one more of them being acknowledged
//              (a cumulative acknowledgement or a sack bit counts), and the channel then drops the member like a silent one.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace nxrt::vnet {

class CoopStream {
public:
    using Payload = std::shared_ptr<const std::vector<uint8_t>>;
    using Emit = std::function<void(const uint8_t* body, size_t n)>;
    using Done = std::function<void(uint32_t type, std::vector<uint8_t>&& data)>;

    void queue(uint32_t type, Payload data);
    // Produces DATA bodies to send now, retransmits first, at most budget of them. Returns how many went to emit.
    size_t pump(int64_t now_ms, size_t budget, const Emit& emit);
    // A DATA body from the member. False: malformed (the caller drops the connection).
    bool on_data(const uint8_t* p, size_t n, int64_t now_ms, const Done& done);
    // An acknowledgement block (coop_wire::kAckBlock bytes) from the member.
    void on_ack(const uint8_t* block, int64_t now_ms);

    // A frame arrived since the last acknowledgement went out (in a DATA or an ACK).
    bool ack_due() const { return ack_due_; }
    void put_ack(uint8_t* block) const;   // writes our acknowledgement block
    void ack_sent() { ack_due_ = false; }

    size_t queued_bytes() const { return queued_bytes_; }   // payload not yet acknowledged
    bool busy() const { return !out_.empty() || !flight_.empty(); }

    static constexpr uint32_t kDesyncFrames = 8;
    static constexpr int64_t kDesyncMs = 5000;
    // The ends no longer share this stream (Desync above).
    bool desynced() const;
    // Frames in flight and no acknowledgement progress for kTxStallMs (Stall above).
    static constexpr int64_t kTxStallMs = 15000;
    bool tx_stalled(int64_t now_ms) const { return tx_busy_ms_ >= 0 && now_ms - tx_busy_ms_ >= kTxStallMs; }
    int64_t tx_stall_for(int64_t now_ms) const { return tx_busy_ms_ < 0 ? 0 : now_ms - tx_busy_ms_; }
    size_t flight_bytes() const;   // payload bytes in flight (sent, not yet acknowledged)
    // For the channel's log lines: the counters both ends' lines can be lined up by.
    uint32_t next_seq() const { return next_seq_; }
    uint32_t una() const { return una_; }
    uint32_t rx_next() const { return rx_next_; }
    size_t early() const { return early_.size(); }
    size_t in_flight() const { return flight_.size(); }
    uint32_t beyond_window() const { return rx_.odd; }   // DATA beyond the window since our receiving last moved on
    uint32_t acks_below() const { return tx_.odd; }      // acknowledgements below una (or past next_seq) since our sending moved on

private:
    struct Direction {
        int64_t progress_ms = -1;   // last move on (-1: none yet)
        uint32_t odd = 0;           // frames that cannot belong to a shared stream, counted kDesyncMs after progress_ms
        void progress(int64_t now_ms) {
            progress_ms = now_ms;
            odd = 0;
        }
    };
    void odd(int64_t now_ms, Direction& d);
    struct Out {
        uint32_t type = 0;
        Payload data;
        size_t off = 0;
        bool started = false;
    };
    struct Flight {
        std::vector<uint8_t> body;
        size_t payload = 0;
        int64_t sent_ms = 0;
        int tries = 0;
        uint64_t sent_no = 0;   // send order of its latest copy (every frame sent counts one)
        bool sacked = false;    // the receiver keeps it early: never sent again
    };
    int rto_ms(int tries) const;
    void consume(const uint8_t* p, size_t n, const Done& done, bool* bad);

    // sending
    std::deque<Out> out_;
    std::map<uint32_t, Flight> flight_;   // by seq
    uint32_t next_seq_ = 1;
    uint32_t una_ = 1;                    // lowest seq not acknowledged
    uint64_t sends_ = 0;                  // frames sent so far (send order)
    uint64_t arrived_no_ = 0;             // the latest send order known to have arrived
    int srtt_ms_ = -1;
    size_t queued_bytes_ = 0;
    // receiving
    uint32_t rx_next_ = 1;
    std::map<uint32_t, std::vector<uint8_t>> early_;   // seq -> body, ahead of rx_next_
    bool ack_due_ = false;
    bool assembling_ = false;
    uint32_t msg_type_ = 0;
    uint64_t msg_total_ = 0;
    std::vector<uint8_t> msg_;
    // when the frames now in flight last made progress (first sent, or an acknowledgement moved); -1: nothing in flight
    int64_t tx_busy_ms_ = -1;
    // desync, per direction
    Direction rx_, tx_;
};

}  // namespace nxrt::vnet

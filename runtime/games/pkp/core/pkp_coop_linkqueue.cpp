// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, Link Play's request queue on a member (pkp_coop_internal.h; RE: modding-docs coop-v2/VISITOR-SERVICES-RE.md
// sections 11 and 15). The queue is u16s at world +0x9218378 (layout::kWorldRequests): q[0] requests sent, q[1] answers taken, q[4] (+8)
// the strict kind in flight (0xffff when none). A strict send sets q[4] and the answer of that kind clears it (0x226ac0..0x226b18).
//   0x2159c0(q, rec, entries) (entry hook) sends the talk-end record (type u16 rec +0x3b8: 0xa, or 0xb when items are involved) that the
//   talk-end walk 0x480b60 (its one caller, 0x48190c) built: rec = 0x3b0 bytes copied into the message, +0x3b0 a counted object (count
//   u32 +0x20, freed by 0x1ad7290 at 0), +0x3ba / +0x3bc; entries = the up to four 0x50-byte actor entries (+0xe handle). Type 0xb goes
//   only while q[0] == q[1] and q[4] >= 0x23; otherwise the game returns before any write and the record is lost. The host then never
//   applies it: no job, no reward, no item transfer, and the creature stays owned by the member, so the host's job tick (0x3b39a4) and
//   everyone else's talks skip it from then on. Pickups and other requests are in flight often, so this happens in normal play.
//   Here a member in a session keeps such a record (and every later one, so they go in order) and sends it through the game's own
//   0x2159c0 from the frame tick once the queue is idle again and the player walks, one at a time (the send makes the queue busy until
//   its answer). The record is popped only when q[0] moved (the game sent it), so none goes twice; one the game would not send is
//   tried kTries times. Kept records are dropped when the session ends, at the next session start, and the oldest past kHeldMax.
//   0x214954(q) (entry hook), the visitor's queue reset at session start (only caller 0x534c74): it zeroes q[0..3] and leaves q[4]. q[4]
//   is otherwise reset only when the world is built (0x214890 from its constructor 0x2009a0, once per process). So a strict request
//   still out when a session ended left q[4] set in every later session of that process, and each talk-end record with items was
//   refused. The answer of the old session never comes; here q[4] is cleared with q[0..3], as the world's own reset does.
//
// A gimmick's release at the end of a use takes the same queue on a member, and is lost the same way. The classes' close functions
// build a release record (type 0x1a; 0x19 / 0xf for some container kinds) and send it with the generic request send 0x214974(q, rec)
// only after `bl 0x313418` answered true, which on a visitor is 0x214910(q): q[0] == q[1]. A false answer skips the record and
// nothing tries again (the close is one-shot: its flags are cleared on entry, 0x7b69e8 / 0x83c2d0). 0x214974 itself also refuses a
// strict record (rec +0x274 bit 6 clear, as these memset records are) while q[0] != q[1] or q[4] < 0x23, silently. The host then
// keeps the member as the object's owner (its record handler 0x221d00 is the release: 0x538f60 take 0, quiet 0, then the container
// bookkeeping), so every other player's press shows "Someone else is using this right now." for the rest of the session. The gates
// (the `tbz w0, #0` after `bl 0x313418`; the false branch only skips the send and joins the true one after it):
//   0x7b8b68 in 0x7b8960, class 0x3268000's close (slot 22 0x7b7860): records 0x19 / 0x1a sent at 0x7b8dec, 0xf at 0x7b8c5c
//   0x82a558 in 0x82a460, class 0x32762f8's close: record 0x1a sent at 0x82a62c
//   0x7e20b0 in 0x7e2030 (class 0x326d7e0), 0x83bec0 in 0x83bc40 and 0x83c288 in 0x83c228 (class 0x3278b08), 0x83e310 in 0x83e1c0:
//     vt+0x490(g, force, 6, 1), whose queued path in 0x76792c builds record 0x1a and sends it at 0x767b84
// (0x85b430, the 0x327cf68 classes' release, sends record 0x1a at 0x85b7e0 with no gate; 0x214974 can still refuse it.) Here, on a
// member in a session, a false gate is turned true, and 0x214974 called from one of those sends (by its return address) keeps the
// record when the queue would refuse it or older records wait; the frame tick sends it with the game's own 0x214974 once the queue is
// idle. A host's release needs the sender to be the owner (0x538f60), so a late or repeated release of an object someone else took
// meanwhile changes nothing. Should the queue stay busy for kReleaseWait, the object is also given back at once with the forced
// SyncGimmickOwnership the classes use elsewhere (owner::give_back_cell); the record still goes once it can. A new take of the same
// object by this member drops a release still kept for it (that use ends with a release of its own).
#include "core/pkp_coop_internal.h"
// The sequence numbers (RE: VISITOR-SERVICES-RE.md section 11, HELD-EVENTS-RE.md). A strict request carries seq u16 msg +0x3ba; the
// receive check 0x2148a0(q, msg, &sender) takes it only when it is the next one: on the host (GM+0x90 bit 1) msg seq == q[sender - 1]
// + 1 (sender 1..4; 0x216860 then counts q[sender - 1] up), on a visitor (bit 2) an answer's seq == q[1] + 1 (the reply 0x226280 counts
// q[1] up at 0x2262b4). Anything else is dropped with no answer. Pipelined kinds skip the check (0x21486c). Once one strict request
// was dropped, nothing answers it: the member's q[0] != q[1] for the rest of the session, every later strict request and every
// talk-end record with items (kept here) wait for good, so the member's talk outcomes (jobs, rewards, item hand-overs) never reach
// the host. The co-op channel is one reliable, in-order stream per member, so a seq past the expected one means requests were lost
// before it (or one side's counter was reset without the other: the host zeroes q[slot] at MemberAdd 0x546190, the member at session
// start 0x214954); a seq at or before it is a resend of one already taken (the game resends kinds 25 / 26), kept dropped (no double
// apply). So, in a co-op session:
//   - entry 0x2148a0: a strict request (host) or answer (member) ahead of the expected seq brings the counter up to it (seq - 1), and
//     the game's check then takes it; logged with both values. A seq behind stays dropped: a resend, or a member whose counter was
//     reset while the host's was not (co-op's rejoin resets both, MemberAdd and session start), logged.
//   - a member's q[0] != q[1] with q[1] still for kStallGiveUp: the requests out are given up (q[1] = q[0]) and the strict kind in
//     flight cleared as its answer would (0x226ac0..0x226b18: 0x243ce0(player, 0, 8, 0, 0x51, 0), player +0xa988 bit 1 cleared,
//     q[4] = 0xffff; player = [[main + 0x3561928] + 0x30]). Their effects are lost (one pickup, one release), not the session's.
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <array>
#include <atomic>
#include <deque>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::linkqueue {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kSendRecord = 0x2159c0;   // (q, rec, entries)
constexpr uint64_t kGmSession = 0x90;     // GM ([main + layout::kGameState]) + : u8, bit 1 host, bit 2 visitor
constexpr uint64_t kMsgSeq = 0x3ba, kMsgType = 0x3b8;
constexpr uint64_t kPlayerRef = 0x3561928, kPlayerOf = 0x30;   // main + : -> +0x30 the local player (0x226ad0)
constexpr uint64_t kPlayerWait = 0x243ce0;                     // (player, 0, 8, 0, 0x51, 0): the strict request's wait ended
constexpr uint64_t kPlayerWaitFlags = 0xa988;                  // player + : u8, bit 1 the strict request's wait
constexpr double kStallGiveUp = 15.0;   // q[1] still this long while q[0] != q[1]: the requests out are given up (an answer is one RTT)
constexpr uint32_t kSeqLogMax = 32;     // resync lines per session, then counted
constexpr uint64_t kSendRequest = 0x214974;  // (q, rec): the generic request send
constexpr uint64_t kFreeCounted = 0x1ad7290;  // (object): a counted object whose count reached 0
constexpr size_t kRecordSize = 0x3c0, kEntriesSize = 4 * 0x50;
constexpr size_t kEntrySize = 0x50, kEntryActor = 0xe;   // a talk-end entry and its u16 actor id
constexpr uint64_t kRecordCounted = 0x3b0, kRecordType = 0x3b8, kCount = 0x20;
constexpr uint64_t kRecordCell = 0x258, kRecordKind = 0x2be;   // release records: packed cell u32 (x 12, y 8, z 12 bits), kind u16
constexpr uint16_t kTalkEndItems = 0xb;
constexpr uint64_t kSent = 0, kAnswered = 2, kStrictKind = 8;   // q offsets
constexpr uint16_t kNoKind = 0xffff, kStrictIdle = 0x23;          // q[4] >= kStrictIdle: no strict request in flight
constexpr size_t kHeldMax = 16;   // the queue's own window for requests ahead of their answers
constexpr int kTries = 3;
constexpr double kWaitLog = 10.0;
constexpr double kReleaseWait = 3.0;   // a release answer takes well under 1 s; the forced give-back is the designed fallback
// The return addresses of the release sends into 0x214974 (main offsets), see above.
constexpr uint64_t kReleaseSends[] = {0x7b8df0, 0x7b8c60, 0x82a630, 0x767b88, 0x85b7e4};
// 0x85b430's record (sent at 0x85b7e4) is also a building kit's start: state +0x367 = 6 (pkp_coop_buildstart.cpp). The host's apply
// 0x221d00 tests the owner first (0x538f60 at 0x221d84), so a kit start given back by Sync before its record goes is refused there
// ("The host did not accept that build", gate 2). Such a record waits for the queue with no timed give-back (only a drop gives it back).
constexpr uint64_t kKitStartSend = 0x85b7e4, kRecordState = 0x367;
constexpr uint8_t kKitStart = 6;

enum class Kind : uint8_t { TalkEnd, Release };

struct Held {
    Kind kind = Kind::TalkEnd;
    std::array<uint8_t, kRecordSize> rec;
    std::array<uint8_t, kEntriesSize> entries;
    int tries = 0;
    double since = 0;      // kept at
    bool given = false;    // a release: given back by Sync after kReleaseWait
    bool kit_start = false;   // a release that is a building kit's start: no timed give-back (see kKitStartSend)
};

struct State {
    std::deque<Held> held;
    bool sending = false;   // our own call into 0x2159c0 / 0x214974 is running
    double since = 0;       // the front record waits since
    bool logged_wait = false;
    uint32_t gates_opened = 0;   // gates turned true (logged the first few)
    uint16_t stall_sent = 0, stall_answered = 0;   // a member's counters when they last moved, and since when
    double stall_since = 0;
    bool stall_logged = false;
    uint32_t resyncs = 0, behind = 0;   // receive checks moved / resends dropped this session
    alignas(16) std::array<uint8_t, kRecordSize> rec;   // the record and entries as the call reads them (guest addresses)
    alignas(16) std::array<uint8_t, kEntriesSize> entries;
};
State& st() {
    static State s;
    return s;
}

uint64_t queue() {
    const uint64_t world = guest::rd<uint64_t>(base() + layout::kWorld);
    return guest::ok(world, 8) && guest::ok(world + layout::kWorldRequests, kStrictKind + 2) ? world + layout::kWorldRequests : 0;
}

// The game's own test in 0x2159c0 (0x215a38..0x215a50) for a type 0xb record, and 0x214974's for a strict record.
bool idle(uint64_t q) {
    return guest::rd<uint16_t>(q + kSent) == guest::rd<uint16_t>(q + kAnswered) && guest::rd<uint16_t>(q + kStrictKind) >= kStrictIdle;
}

// The game is in the host's world as a visitor (Joining or Member). Everything this file keeps and sends goes on the game's own Link Play,
// not on the co-op channel, so a channel drop (Member -> Joining, pkp_coop_link.cpp) changes nothing for it; only the game leaving the
// world does. Was Member only: a channel blip dropped every kept release unsent (its object stayed the member's on the host for the
// session) and the stall watch and seq checks stopped.
bool in_host_world() { return link::visiting(); }

uint64_t counted(const Held& h) {
    uint64_t p;
    std::memcpy(&p, h.rec.data() + kRecordCounted, sizeof p);
    return guest::ok(p, kCount + 4) ? p : 0;
}

template <typename T>
T field(const Held& h, uint64_t off) {
    T v;
    std::memcpy(&v, h.rec.data() + off, sizeof v);
    return v;
}

void hold_ref(uint64_t p) {
    if (p) std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(p + kCount)).fetch_add(1, std::memory_order_acq_rel);
}

// Gives back the reference the kept record holds, freeing the object as the game does when it was the last. Without a guest context
// (reset) the last reference is left, so nothing is freed off the game thread.
void drop_ref(::Ctx* c, uint64_t p) {
    if (!p) return;
    std::atomic_ref<uint32_t> n(*reinterpret_cast<uint32_t*>(p + kCount));
    for (uint32_t v = n.load(std::memory_order_acquire); v;) {
        if (v == 1 && !c) return;
        if (n.compare_exchange_weak(v, v - 1, std::memory_order_acq_rel)) {
            if (v == 1) guest::call(c, base() + kFreeCounted, p);
            return;
        }
    }
}

void clear(::Ctx* c, const char* why) {
    State& s = st();
    if (!s.held.empty()) NXLOG_W(kTag, "Co-op Link Play queue: %zu kept records dropped (%s)", s.held.size(), why);
    for (const Held& h : s.held) drop_ref(c, counted(h));
    s.held.clear();
    s.logged_wait = false;
}

const char* name(Kind k) { return k == Kind::Release ? "gimmick release" : "talk-end"; }

// A release record about to be dropped unsent: the object is given back by Sync first (unless that was done already), so no release
// is ever lost.
void give_back_unsent(::Ctx* c, Held& h, const char* why) {
    if (h.kind != Kind::Release || h.given) return;
    h.given = true;
    const uint32_t cell = field<uint32_t>(h, kRecordCell);
    const uint16_t kind = field<uint16_t>(h, kRecordKind);
    NXLOG_W(kTag, "Co-op Link Play queue: a gimmick release %s; kind %u at (%u,%u,%u) is given back by Sync", why, kind, cell & 0xfff,
            (cell >> 12) & 0xff, cell >> 20);
    owner::give_back_cell(c, kind, cell);
}

// Keeps the record (and, for a talk-end record, its entries) at the back of the queue.
void keep(::Ctx* c, Kind kind, uint64_t q, uint64_t rec, uint64_t entries, bool kit_start = false) {
    State& s = st();
    if (s.held.size() >= kHeldMax) {
        NXLOG_W(kTag, "Co-op Link Play queue: more than %zu records waiting; the oldest (%s) is dropped", kHeldMax,
                name(s.held.front().kind));
        give_back_unsent(c, s.held.front(), "is dropped from a full queue");
        drop_ref(c, counted(s.held.front()));
        s.held.pop_front();
    }
    Held h;
    h.kind = kind;
    std::memcpy(h.rec.data(), reinterpret_cast<const void*>(rec), kRecordSize);
    if (entries) std::memcpy(h.entries.data(), reinterpret_cast<const void*>(entries), kEntriesSize);
    else h.entries.fill(0);
    hold_ref(counted(h));
    h.kit_start = kit_start;
    h.since = qpc::seconds();
    if (s.held.empty()) s.since = h.since;
    s.held.push_back(h);
    if (kind == Kind::Release) {
        const uint32_t cell = field<uint32_t>(h, kRecordCell);
        NXLOG_I(kTag, "Co-op Link Play queue: gimmick release%s kept (record type %u, kind %u, cell (%u,%u,%u); requests %u sent / %u "
                "answered, strict kind %u; %zu kept)", kit_start ? " (a building kit's start: no timed give-back)" : "",
                field<uint16_t>(h, kRecordType), field<uint16_t>(h, kRecordKind), cell & 0xfff,
                (cell >> 12) & 0xff, cell >> 20, guest::rd<uint16_t>(q + kSent), guest::rd<uint16_t>(q + kAnswered),
                guest::rd<uint16_t>(q + kStrictKind), s.held.size());
    } else {
        NXLOG_I(kTag, "Co-op Link Play queue: talk-end record with items kept (requests %u sent / %u answered, strict kind %u; %zu kept)",
                guest::rd<uint16_t>(q + kSent), guest::rd<uint16_t>(q + kAnswered), guest::rd<uint16_t>(q + kStrictKind),
                s.held.size());
    }
}

// A release kept for kReleaseWait while the queue stays busy: the object is given back by Sync now (once), so the others can use it
// while the record waits.
void give_back_waiting(::Ctx* c) {
    const double now = qpc::seconds();
    for (Held& h : st().held)
        if (!h.kit_start && now - h.since >= kReleaseWait) give_back_unsent(c, h, "waited for a busy queue");
}

}  // namespace

int on_send_record(::Ctx* c) {
    State& s = st();
    if (s.sending || !in_host_world()) return 0;
    const uint64_t q = c->x[0], rec = c->x[1], entries = c->x[2];
    if (!guest::ok(q, kStrictKind + 2) || !guest::ok(rec, kRecordSize) || !guest::ok(entries, kEntriesSize)) return 0;
    if (guest::rd<uint16_t>(rec + kRecordType) != kTalkEndItems || !local_player()) return 0;
    if (s.held.empty() && idle(q)) return 0;   // the game sends it now
    keep(c, Kind::TalkEnd, q, rec, entries);
    return 1;   // the game would have dropped it, or it waits behind an older one
}

int on_release_gate(::Ctx* c, uint64_t site) {
    if ((c->x[0] & 1) || !in_host_world()) return 0;
    c->x[0] = 1;   // the release record is built; 0x214974's hook below keeps it until the queue takes it
    State& s = st();
    if (s.gates_opened++ < 8)
        NXLOG_I(kTag, "Co-op Link Play queue: a gimmick release at main+0x%llx found a request in flight; it is kept instead of skipped",
                static_cast<unsigned long long>(site));
    return 0;
}

int on_send_request(::Ctx* c) {
    State& s = st();
    if (s.sending || !in_host_world()) return 0;
    const uint64_t from = c->x[30] - base();
    bool release = false;
    for (uint64_t r : kReleaseSends) release = release || from == r;
    if (!release) return 0;
    const uint64_t q = c->x[0], rec = c->x[1];
    if (!guest::ok(q, kStrictKind + 2) || !guest::ok(rec, kRecordSize)) return 0;
    const bool kit = from == kKitStartSend && guest::ok(rec + kRecordState, 1) && guest::rd<uint8_t>(rec + kRecordState) == kKitStart;
    if (kit) buildstart::on_kit_start_sent(c, c->x[19], rec);   // 0x85b430 keeps the kit in x19 across the send
    if (s.held.empty() && idle(q)) return 0;   // the game sends it now
    keep(c, Kind::Release, q, rec, 0, kit);
    c->x[0] = 0;   // every caller ignores the answer (each reads its record's counted object next)
    return 1;
}

void on_take(::Ctx* c, uint16_t kind, uint32_t cell) {
    State& s = st();
    const size_t before = s.held.size();
    for (auto it = s.held.begin(); it != s.held.end();) {
        if (it->kind == Kind::Release && field<uint16_t>(*it, kRecordKind) == kind && field<uint32_t>(*it, kRecordCell) == cell) {
            NXLOG_I(kTag, "Co-op Link Play queue: kind %u at (%u,%u,%u) was taken again; its kept release is dropped", kind,
                    cell & 0xfff, (cell >> 12) & 0xff, cell >> 20);
            drop_ref(c, counted(*it));
            it = s.held.erase(it);
        } else {
            ++it;
        }
    }
    if (s.held.size() != before) {
        s.since = qpc::seconds();
        s.logged_wait = false;
    }
}

namespace {

bool co_op_session() { return link::is_authority() ? link::in_session() : in_host_world(); }

void say_resync(const char* side, uint16_t seq, uint16_t had, uint16_t type, unsigned slot) {
    State& s = st();
    if (++s.resyncs <= kSeqLogMax)
        NXLOG_W(kTag, "Co-op Link Play queue: %s: seq %u (kind %u, sender slot %u) is ahead of the expected %u: requests before it were "
                "lost or a counter was reset; the counter goes to %u and the game takes it (%u this session)", side, seq, type, slot,
                static_cast<uint16_t>(had + 1), static_cast<uint16_t>(seq - 1), s.resyncs);
}

// A member: the requests out with no answer for kStallGiveUp are given up, as their answers would end them.
void watch_stall(::Ctx* c) {
    State& s = st();
    const uint64_t q = queue();
    if (!q || !in_host_world()) return;
    const uint16_t sent = guest::rd<uint16_t>(q + kSent), answered = guest::rd<uint16_t>(q + kAnswered);
    const double now = qpc::seconds();
    if (sent == answered || sent != s.stall_sent || answered != s.stall_answered) {
        s.stall_sent = sent;
        s.stall_answered = answered;
        s.stall_since = now;
        s.stall_logged = false;
        return;
    }
    if (now - s.stall_since < kStallGiveUp) return;
    const uint16_t kind = guest::rd<uint16_t>(q + kStrictKind);
    uint64_t player = guest::deref(base() + kPlayerRef);
    player = player ? guest::deref(player + kPlayerOf) : 0;
    NXLOG_W(kTag, "Co-op Link Play queue: %u request(s) out with no answer for %.0f s (%u sent / %u answered, strict kind %u): given up "
            "as answered, so later requests and kept records go (%zu kept); their own effects are lost", static_cast<uint16_t>(sent - answered),
            now - s.stall_since, sent, answered, kind, s.held.size());
    guest::wr<uint16_t>(q + kAnswered, sent);
    if (kind < kStrictIdle) {
        if (player && guest::ok(player + kPlayerWaitFlags, 1)) {
            guest::call_n<6>(c, base() + kPlayerWait, {player, 0, 8, 0, 0x51, 0}, guest::scratch(c));
            guest::wr<uint8_t>(player + kPlayerWaitFlags, guest::rd<uint8_t>(player + kPlayerWaitFlags) & ~uint8_t{2});
        }
        guest::wr<uint16_t>(q + kStrictKind, kNoKind);
        NXLOG_I(kTag, "Co-op Link Play queue: strict kind %u's wait ended as its answer would (player %s)", kind, player ? "found" : "missing");
    }
    s.stall_sent = s.stall_answered = sent;
    s.stall_since = now;
}

}  // namespace

int on_receive_check(::Ctx* c) {
    if (!co_op_session()) return 0;
    const uint64_t q = c->x[0], msg = c->x[1], sender = c->x[2];
    const uint64_t gm = guest::deref(base() + layout::kGameState);
    if (!gm || !guest::ok(gm + kGmSession, 1) || !guest::ok(q, kStrictKind + 2) || !guest::ok(msg + kMsgType, 4)) return 0;
    const uint8_t sess = guest::rd<uint8_t>(gm + kGmSession);
    const uint16_t seq = guest::rd<uint16_t>(msg + kMsgSeq), type = guest::rd<uint16_t>(msg + kMsgType);
    uint64_t at = 0;
    unsigned slot = 0;
    const char* side = nullptr;
    if (sess & 2) {
        if (!guest::ok(sender, 1)) return 0;
        slot = guest::rd<uint8_t>(sender);
        if (slot < 1 || slot > 4) return 0;   // the game drops it
        at = q + (slot - 1) * 2;
        side = "the host, a member's request";
    } else if (sess & 4) {
        at = q + kAnswered;
        side = "this member, the host's answer";
    } else {
        return 0;
    }
    const uint16_t had = guest::rd<uint16_t>(at);
    const uint16_t ahead = static_cast<uint16_t>(seq - static_cast<uint16_t>(had + 1));
    if (ahead == 0) return 0;   // the next one: the game takes it
    State& s = st();
    if (ahead < 0x8000) {
        say_resync(side, seq, had, type, slot);
        guest::wr<uint16_t>(at, static_cast<uint16_t>(seq - 1));
        return 0;
    }
    if (++s.behind <= kSeqLogMax)
        NXLOG_I(kTag, "Co-op Link Play queue: %s: seq %u (kind %u, sender slot %u) is at or before the expected %u: a resend of one "
                "already taken, dropped as the game does (%u this session)", side, seq, type, slot, static_cast<uint16_t>(had + 1), s.behind);
    return 0;
}

int on_session_reset(::Ctx* c) {
    // The game's own reset at the start of a join (0x214954): the visitor bit and the channel come 10-20 s later, so this gates only
    // on not being the authority (was Member only: never true here, a strict kind left from an earlier session stayed for good).
    if (link::is_authority()) return 0;
    NXLOG_I(kTag, "Co-op Link Play queue: the game reset its request queue (standing %s)", link::standing_name(link::standing()));
    clear(c, "a new Link Play session started");
    st().resyncs = st().behind = 0;
    st().stall_since = qpc::seconds();
    const uint64_t q = c->x[0];
    if (!guest::ok(q + kStrictKind, 2)) return 0;
    const uint16_t kind = guest::rd<uint16_t>(q + kStrictKind);
    if (kind == kNoKind) return 0;
    guest::wr<uint16_t>(q + kStrictKind, kNoKind);
    NXLOG_I(kTag, "Co-op Link Play queue: request kind %u was still out from an earlier session; cleared at session start", kind);
    return 0;   // the game's own reset zeroes q[0..3]
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    watch_stall(c);
    if (s.held.empty()) return;
    if (!in_host_world()) return clear(c, "the game left the host's world");
    const uint64_t q = queue();
    if (!q) return;
    if (!idle(q)) {
        give_back_waiting(c);
        if (!s.logged_wait && qpc::seconds() - s.since > kWaitLog) {
            s.logged_wait = true;
            NXLOG_W(kTag, "Co-op Link Play queue: %zu kept records wait %.0f s for the queue (requests %u sent / %u answered, strict "
                    "kind %u)", s.held.size(), qpc::seconds() - s.since, guest::rd<uint16_t>(q + kSent),
                    guest::rd<uint16_t>(q + kAnswered), guest::rd<uint16_t>(q + kStrictKind));
        }
        return;
    }
    Held& h = s.held.front();
    // A talk-end record waits until the player walks (its answer starts the host's job); a release goes at once, as the close sends it.
    if (h.kind == Kind::TalkEnd && !session::can_walk(in_game)) return;
    s.rec = h.rec;
    s.entries = h.entries;
    const uint16_t before = guest::rd<uint16_t>(q + kSent);
    s.sending = true;
    if (h.kind == Kind::Release)
        guest::call(c, base() + kSendRequest, q, reinterpret_cast<uint64_t>(s.rec.data()));
    else
        guest::call(c, base() + kSendRecord, q, reinterpret_cast<uint64_t>(s.rec.data()), reinterpret_cast<uint64_t>(s.entries.data()));
    s.sending = false;
    if (guest::rd<uint16_t>(q + kSent) == before && ++h.tries < kTries) return;
    if (guest::rd<uint16_t>(q + kSent) == before) {
        NXLOG_W(kTag, "Co-op Link Play queue: a kept %s record was not sent after %d tries; dropped", name(h.kind), kTries);
        give_back_unsent(c, h, "could not be sent");
    }
    else
        NXLOG_I(kTag, "Co-op Link Play queue: kept %s record sent after %.1f s (%zu left)", name(h.kind), qpc::seconds() - h.since,
                s.held.size() - 1);
    drop_ref(c, counted(h));
    s.held.pop_front();
    s.since = qpc::seconds();
    s.logged_wait = false;
}

bool unanswered() {
    const uint64_t q = queue();
    return q && guest::rd<uint16_t>(q + kSent) != guest::rd<uint16_t>(q + kAnswered);
}

bool kept() {
    return !st().held.empty();
}

bool kept_talk_end(uint16_t actor) {
    if (!actor) return false;
    for (const Held& h : st().held) {
        if (h.kind != Kind::TalkEnd) continue;
        for (size_t e = 0; e < 4; ++e) {   // the up to four 0x50-byte entries, the u16 actor id at +0xe (0x2159c0's send)
            uint16_t id;
            std::memcpy(&id, h.entries.data() + e * kEntrySize + kEntryActor, sizeof id);
            if (id == actor) return true;
        }
    }
    return false;
}

void reset() {
    clear(nullptr, "co-op stopped");
    st().gates_opened = 0;
}

}  // namespace nxrt::games::pkp::coop::linkqueue

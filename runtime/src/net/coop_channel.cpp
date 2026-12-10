// SPDX-License-Identifier: GPL-3.0-or-later
// The co-op channel's engine: the pump thread, membership and the drain queue (see coop_channel.h; wire format in nxrt/coop_channel.h).
// Lock: mu_ guards what the API reads and writes (view, outbox, drain queue); everything else belongs to the pump thread, which never
// calls the port with mu_ held.
#include "coop_channel.h"

#include <algorithm>
#include <chrono>

#include "coop_channel_wire.h"
#include "nxrt/coop_channel.h"
#include "nxrt/coop_flight.h"
#include "nxrt/config.h"
#include "nxrt/log.h"
#include "vnet.h"

namespace nxrt::vnet {

using namespace coop_wire;

namespace {
constexpr int kHelloEveryMs = 1000;      // broadcast: members that open their channel later find us
constexpr int kKeepaliveMs = 500;        // to a joined member we have sent nothing to for this long
constexpr int kHelloReplyGapMs = 200;    // at most one answering HELLO per member this often
constexpr int kReopenWaitMs = 250;       // between tries to open a port while in no session
constexpr int kIdleWaitMs = 10, kBusyWaitMs = 2;   // receive wait per pump round
constexpr size_t kRecvPerRound = 512;
constexpr size_t kFramesPerRound = 64;  // DATA frames per pump round, all members together (paces bulk sends)

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
int node_of(uint32_t ip) { return static_cast<int>(ip & 0xFFu) - 1; }
}  // namespace

CoopChannel::CoopChannel(PortOpener opener) : opener_(std::move(opener)), tx_(kMaxDatagram) {
    thread_ = std::thread([this] { run(); });
}

void CoopChannel::stop() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    std::lock_guard<std::mutex> lk(stop_mu_);
    if (thread_.joinable()) thread_.join();
}

CoopChannel::~CoopChannel() { stop(); }

// ---- API side -----------------------------------------------------------------------------------------------------------------------

void CoopChannel::push(Item&& it) {
    std::lock_guard<std::mutex> lk(mu_);
    inbox_.push_back(std::move(it));
}

bool CoopChannel::send(int node, uint32_t type, Payload data) {
    std::lock_guard<std::mutex> lk(mu_);
    if (stop_ || self_ < 0) return false;
    if (node == self_) {
        Item it;
        it.kind = Item::kMessage;
        it.node = node;
        it.type = type;
        it.data = std::move(data);
        inbox_.push_back(std::move(it));
        return true;
    }
    if (!joined_.count(node)) {   // logged once per node and type every kRefusedLogMs, with the count since the last line
        Refused& r = refused_[{node, type}];
        ++r.count;
        const int64_t now = now_ms();
        if (r.logged_ms < 0 || now - r.logged_ms >= kRefusedLogMs) {
            NXLOG_W("net", "coop channel: send of type %u (%zu bytes) to node %d refused: it has not joined (or left); %u refused since "
                    "the last line", type, data->size(), node, r.count);
            r.logged_ms = now;
            r.count = 0;
        }
        return false;
    }
    outbox_bytes_[node] += data->size();
    outbox_.push_back({node, type, std::move(data)});
    return true;
}

int CoopChannel::send_all(uint32_t type, const Payload& data) {
    std::lock_guard<std::mutex> lk(mu_);
    if (stop_ || self_ < 0) return 0;
    for (const int node : joined_) {
        outbox_bytes_[node] += data->size();
        outbox_.push_back({node, type, data});
    }
    if (joined_.empty())
        NXLOG_D("net", "coop channel: send of type %u (%zu bytes) to every member: nobody has joined", type, data->size());
    return static_cast<int>(joined_.size());
}

size_t CoopChannel::queued_bytes(int node) const {
    std::lock_guard<std::mutex> lk(mu_);
    size_t n = 0;
    if (auto it = outbox_bytes_.find(node); it != outbox_bytes_.end()) n += it->second;
    if (auto it = stream_bytes_.find(node); it != stream_bytes_.end()) n += it->second;
    return n;
}

std::vector<CoopChannel::Item> CoopChannel::take(size_t max) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<Item> out;
    const size_t n = std::min(max, inbox_.size());
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        out.push_back(std::move(inbox_.front()));
        inbox_.pop_front();
    }
    return out;
}

int CoopChannel::self() const {
    std::lock_guard<std::mutex> lk(mu_);
    return self_;
}

int CoopChannel::authority() const {
    std::lock_guard<std::mutex> lk(mu_);
    return authority_;
}

std::vector<int> CoopChannel::members() const {
    std::lock_guard<std::mutex> lk(mu_);
    return {joined_.begin(), joined_.end()};
}

// ---- pump thread ----------------------------------------------------------------------------------------------------------------------

void CoopChannel::run() {
    log_set_thread_name("coop-channel");
    std::vector<uint8_t> rx(kMaxDatagram);
    bool busy = false;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(mu_);
            if (stop_) break;
            if (!port_) {
                lk.unlock();
                if (!open_port()) {
                    lk.lock();
                    cv_.wait_for(lk, std::chrono::milliseconds(kReopenWaitMs), [this] { return stop_; });
                    continue;
                }
            }
        }
        if (port_->local_ip() != my_ip_) {
            session_down("this process left the session");
            continue;
        }
        for (size_t i = 0; i < kRecvPerRound; ++i) {
            uint32_t src = 0;
            const int r = port_->recv(rx.data(), rx.size(), &src, i == 0 ? (busy ? kBusyWaitMs : kIdleWaitMs) : 0);
            if (r < 0) {
                session_down("the session's socket closed");
                break;
            }
            if (r == 0) break;
            on_frame(src, rx.data(), static_cast<size_t>(r), now_ms());
        }
        if (port_) busy = tick(now_ms());
#if NXRT_TESTTOOLS
        if (port_) chaos_flush(now_ms());
#endif
    }
    if (port_) {
        const int64_t now = now_ms();
        send_frame((my_ip_ & 0xFFFFFF00u) | 0xFFu, kBye, 0, nullptr, 0, now);
        // to 0, as the subnet-wide one: a closing BYE is a leave, never "it dropped us" (on_frame)
        for (auto& [node, pe] : peers_) send_frame(ip_of(node), kBye, 0, nullptr, 0, now);
        NXLOG_I("net", "coop channel: closed");
        flight_shutdown("the channel closed");
        port_.reset();
    }
}

bool CoopChannel::open_port() {
    std::unique_ptr<SessionPort> p = opener_(coop_channel::kPort);
    if (!p) return false;
    const uint32_t ip = p->local_ip();
    if (!ip) return false;
    uint32_t conn = 0;
    while (!conn) conn = static_cast<uint32_t>(rng_());
    port_ = std::move(p);
    my_ip_ = ip;
    host_ip_ = port_->host_ip();
    my_conn_ = conn;
    last_bcast_ms_ = 0;
    peers_.clear();
    gone_.clear();
    const int self = node_of(my_ip_), auth = node_of(host_ip_);
    {
        std::lock_guard<std::mutex> lk(mu_);
        self_ = self;
        authority_ = auth;
        joined_.clear();
        Item it;
        it.kind = Item::kJoin;
        it.node = self;
        it.authority = self == auth;
        inbox_.push_back(std::move(it));
    }
    NXLOG_I("net", "coop channel: in the session as node %d (%s)%s, authority node %d", self, ip_str(my_ip_).c_str(),
            self == auth ? ", the authority" : "", auth);
    return true;
}

void CoopChannel::flight_shutdown(const char* why) {
    if (!had_members_) return;
    had_members_ = false;
    coop_flight::dump(cofr::kDumpShutdown, why);
}

void CoopChannel::session_down(const char* why) {
    NXLOG_I("net", "coop channel: out of the session (%s): %zu member(s) leave", why, peers_.size());
    flight_shutdown(why);
    std::vector<int> nodes;
    for (auto& [node, pe] : peers_)
        if (pe.joined) nodes.push_back(node);
    peers_.clear();
    gone_.clear();
    port_.reset();
    std::lock_guard<std::mutex> lk(mu_);
    for (const int node : nodes) {
        Item it;
        it.kind = Item::kLeave;
        it.node = node;
        it.authority = node == authority_;
        inbox_.push_back(std::move(it));
    }
    Item me;
    me.kind = Item::kLeave;
    me.node = self_;
    me.authority = self_ == authority_;
    inbox_.push_back(std::move(me));
    self_ = authority_ = -1;
    joined_.clear();
    outbox_.clear();
    outbox_bytes_.clear();
    stream_bytes_.clear();
    my_ip_ = host_ip_ = my_conn_ = 0;
}

void CoopChannel::drop_peer(int node, const char* why, bool tell, int64_t now) {
    auto it = peers_.find(node);
    if (it == peers_.end()) return;
    const uint32_t conn = it->second.conn;
    Gone& g = gone_[node];
    if (std::find(g.conns.begin(), g.conns.end(), conn) == g.conns.end()) {
        g.conns.push_back(conn);
        if (g.conns.size() > kGoneKept) g.conns.erase(g.conns.begin());
    }
    g.bye_ms = now;
    NXLOG_I("net", "coop channel: node %d: connection %08x dropped and refused from now on (%zu refused there)%s", node, conn,
            g.conns.size(), tell ? ", told with a goodbye" : "");
    if (tell) send_frame(ip_of(node), kBye, conn, nullptr, 0, now);
    forget_peer(node, why);
}

void CoopChannel::forget_peer(int node, const char* why) {
    auto it = peers_.find(node);
    if (it == peers_.end()) return;
    const bool joined = it->second.joined;
    peers_.erase(it);
    NXLOG_I("net", "coop channel: node %d %s", node, why);
    if (!joined) return;
    std::lock_guard<std::mutex> lk(mu_);
    joined_.erase(node);
    outbox_bytes_.erase(node);
    stream_bytes_.erase(node);
    outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(), [node](const Pending& p) { return p.node == node; }), outbox_.end());
    Item item;
    item.kind = Item::kLeave;
    item.node = node;
    item.authority = node == authority_;
    inbox_.push_back(std::move(item));
}

// Nothing else gives a process a new id while the session lives (my_conn_ was set in open_port only), so after a gap longer than
// kPeerTimeoutMs a member and this process went on refusing each other until the session itself ended: 195 to 227 s in the logs of
// #827, with story steps finished meanwhile shared with nobody. The members still here are forgotten, not refused: a stream kept across
// the change would carry sequence numbers the member's new stream to us does not take (frames beyond its window, acks it ignores).
void CoopChannel::renew_conn(int64_t now) {
    uint32_t conn = 0;
    while (!conn || conn == my_conn_) conn = static_cast<uint32_t>(rng_());
    NXLOG_I("net", "coop channel: this process's connection %08x -> %08x", my_conn_, conn);
    my_conn_ = conn;
    std::vector<int> nodes;
    for (const auto& [node, pe] : peers_) nodes.push_back(node);
    for (const int node : nodes) forget_peer(node, "meets this process again under its new connection id");
    last_bcast_ms_ = now - kHelloEveryMs;   // say HELLO on the next tick
    NXLOG_I("net", "coop channel: new connection id after losing a member; the session goes on");
}

void CoopChannel::on_frame(uint32_t src, const uint8_t* p, size_t n, int64_t now) {
    Header h;
    if (!get_header(p, n, &h) || src == my_ip_ || !same_subnet(src, my_ip_)) return;
    const int node = node_of(src);
    if (node < 0 || node >= 0xFE) return;
    if (auto gi = gone_.find(node); gi != gone_.end()) {
        Gone& g = gi->second;
        if (std::find(g.conns.begin(), g.conns.end(), h.conn) != g.conns.end()) {
            // a connection we dropped: tell it again, in case it has not heard (our goodbye was lost)
            if (h.kind != kBye && now - g.bye_ms >= kHelloReplyGapMs) {
                send_frame(src, kBye, h.conn, nullptr, 0, now);
                g.bye_ms = now;
            }
            ++g.ignored;
            if (g.log_ms < 0 || now - g.log_ms >= 5000) {
                // to our current id: the old id is still a live sender, not late frames on the legs
                NXLOG_I("net", "coop channel: node %d: a frame (kind %u, to our %08x%s) of its dropped connection %08x ignored; %llu so far",
                        node, static_cast<unsigned>(h.kind), h.peer_conn, h.peer_conn == my_conn_ ? ", our current id" : "", h.conn,
                        static_cast<unsigned long long>(g.ignored));
                g.log_ms = now;
            }
            return;
        }
    }
    auto it = peers_.find(node);
    if (h.kind == kBye) {
        if (it == peers_.end() || it->second.conn != h.conn) return;
        if (h.peer_conn == 0) {   // it closed its channel (the subnet-wide BYE): it left, and its old id stays refused
            drop_peer(node, "left (goodbye)", false, now);
        } else if (h.peer_conn == my_conn_) {
            // it dropped us and is still in the session: forget it without refusing its id (it keeps that id and meets our new one;
            // a refusal answered its next frame with a BYE that made it do the same, coop_channel.h Failure)
            forget_peer(node, "left (goodbye)");
            renew_conn(now);
        }   // else a BYE to an id we no longer use: old, nothing to do
        return;
    }
    if (it != peers_.end() && it->second.conn != h.conn) {
        NXLOG_I("net", "coop channel: node %d: connection %08x -> %08x (frame kind %u, to our %08x; ours %08x)", node, it->second.conn,
                h.conn, static_cast<unsigned>(h.kind), h.peer_conn, my_conn_);
        drop_peer(node, "came back as a new connection", false, now);
        it = peers_.end();
    }
    if (it == peers_.end()) {
        it = peers_.try_emplace(node).first;
        it->second.conn = h.conn;
        NXLOG_I("net", "coop channel: node %d (%s) found as connection %08x (frame kind %u, to our %08x; ours %08x)", node,
                ip_str(src).c_str(), h.conn, static_cast<unsigned>(h.kind), h.peer_conn, my_conn_);
    }
    Peer& pe = it->second;
    pe.last_rx_ms = now;
    if (h.peer_conn != my_conn_) {   // it does not know this connection yet: say who we are, use nothing else of the frame
        const bool bcast_from_joined = pe.joined && h.peer_conn == 0;   // its periodic broadcast: nothing to answer
        if (!bcast_from_joined && now - pe.last_hello_ms >= kHelloReplyGapMs) send_hello(node, pe, now);
        return;
    }
    if (!pe.joined) {
        pe.joined = true;
        had_members_ = true;
        send_hello(node, pe, now);   // the other side may still be waiting for our answer
        NXLOG_I("net", "coop channel: node %d joined%s (its connection %08x, ours %08x)", node,
                node == node_of(host_ip_) ? " (the authority)" : "", pe.conn, my_conn_);
        std::lock_guard<std::mutex> lk(mu_);
        joined_.insert(node);
        Item item;
        item.kind = Item::kJoin;
        item.node = node;
        item.authority = node == authority_;
        inbox_.push_back(std::move(item));
    }
    const uint8_t* body = p + kHeader;
    const size_t len = n - kHeader;
    if (h.kind == kAck) {
        if (len >= kAckBlock) pe.stream.on_ack(body, now);
    } else if (h.kind == kData) {
        const bool ok = pe.stream.on_data(body, len, now, [this, node](uint32_t type, std::vector<uint8_t>&& data) {
            Item item;
            item.kind = Item::kMessage;
            item.node = node;
            item.type = type;
            item.data = std::make_shared<const std::vector<uint8_t>>(std::move(data));
            push(std::move(item));
        });
        if (!ok) drop_peer(node, "sent a malformed frame: dropped", true, now);
    }
}

void CoopChannel::send_frame(uint32_t dst, uint8_t kind, uint32_t peer_conn, const uint8_t* body, size_t n, int64_t now) {
#if !NXRT_TESTTOOLS
    (void)now;
#endif
    put_header(tx_.data(), {static_cast<Kind>(kind), my_conn_, peer_conn});
    if (n) std::copy_n(body, n, tx_.data() + kHeader);
#if NXRT_TESTTOOLS
    chaos_send(dst, tx_.data(), kHeader + n, now);
#else
    port_->send(dst, tx_.data(), kHeader + n);
#endif
}

#if NXRT_TESTTOOLS
void CoopChannel::chaos_send(uint32_t dst, const uint8_t* data, size_t n, int64_t now) {
    if (!chaos_init_) {
        chaos_init_ = true;
        chaos_drop_ = config_get_int("test", "coop_drop", 0);
        chaos_dup_ = config_get_int("test", "coop_dup", 0);
        chaos_delay_ms_ = config_get_int("test", "coop_delay_ms", 0);
        const int64_t seed = config_get_int("test", "coop_seed", 1);
        chaos_rng_.seed(static_cast<uint32_t>(seed));
        chaos_sum_ms_ = now;
        NXLOG_W("net", "coop channel: TEST IMPAIRMENT %s: drop 1/%lld, dup 1/%lld, delay up to %lld ms, seed %lld",
                (chaos_drop_ > 0 || chaos_dup_ > 0 || chaos_delay_ms_ > 0) ? "ON" : "off", static_cast<long long>(chaos_drop_),
                    static_cast<long long>(chaos_dup_), static_cast<long long>(chaos_delay_ms_), static_cast<long long>(seed));
    }
    if (chaos_drop_ > 0 && chaos_rng_() % static_cast<uint64_t>(chaos_drop_) == 0) {
        if (++chaos_dropped_ % 100 == 1) NXLOG_I("net", "coop channel: test impairment dropped %llu datagrams so far", static_cast<unsigned long long>(chaos_dropped_));
        return;
    }
    const int copies = (chaos_dup_ > 0 && chaos_rng_() % static_cast<uint64_t>(chaos_dup_) == 0) ? (++chaos_duped_, 2) : 1;
    for (int i = 0; i < copies; ++i) {
        if (chaos_delay_ms_ > 0) {
            ++chaos_delayed_;
            const int64_t d = static_cast<int64_t>(chaos_rng_() % static_cast<uint64_t>(chaos_delay_ms_ + 1));
            chaos_q_.push_back({now + d, dst, std::vector<uint8_t>(data, data + n)});
        } else {
            port_->send(dst, data, n);
        }
    }
}

void CoopChannel::chaos_flush(int64_t now) {
    if (chaos_init_ && now - chaos_sum_ms_ >= 60000) {
        chaos_sum_ms_ = now;
        NXLOG_I("net", "coop channel: test impairment, totals: dropped %llu, duplicated %llu, delayed %llu (%zu queued now)", static_cast<unsigned long long>(chaos_dropped_),
                static_cast<unsigned long long>(chaos_duped_), static_cast<unsigned long long>(chaos_delayed_), chaos_q_.size());
    }
    for (auto it = chaos_q_.begin(); it != chaos_q_.end();) {
        if (it->due_ms <= now) {
            port_->send(it->dst, it->bytes.data(), it->bytes.size());
            it = chaos_q_.erase(it);
        } else {
            ++it;
        }
    }
}
#endif

void CoopChannel::send_hello(int node, Peer& pe, int64_t now) {
    send_frame(ip_of(node), kHello, pe.conn, nullptr, 0, now);
    pe.last_hello_ms = pe.last_tx_ms = now;
}

bool CoopChannel::tick(int64_t now) {
    if (now - last_bcast_ms_ >= kHelloEveryMs) {
        send_frame((my_ip_ & 0xFFFFFF00u) | 0xFFu, kHello, 0, nullptr, 0, now);
        last_bcast_ms_ = now;
    }
    std::vector<int> dead;
    for (auto& [node, pe] : peers_) {
        if (now - pe.last_rx_ms > coop_channel::kPeerTimeoutMs) dead.push_back(node);
        else if (pe.joined && now - pe.last_tx_ms >= kKeepaliveMs) send_hello(node, pe, now);
    }
    bool lost_member = false;
    for (const int node : dead) {
        lost_member |= peers_.at(node).joined;
        drop_peer(node, "timed out", true, now);
    }
    // A stream the two ends no longer share (coop_stream.h Desync) never heals: drop the member and take a new id ourselves, so both
    // meet again with fresh streams even when it drops us at the same time (two refused old ids and no renewal would refuse for good).
    std::vector<int> desynced;
    for (auto& [node, pe] : peers_)
        if (pe.joined && pe.stream.desynced()) desynced.push_back(node);
    for (const int node : desynced) {
        const CoopStream& s = peers_.at(node).stream;
        NXLOG_W("net",
                "coop channel: node %d: the stream no longer matches (to it: seq %u, una %u, %zu in flight, %u acks below una; from "
                "it: next %u, %zu kept early, %u frames beyond the window): dropped to meet again",
                node, s.next_seq(), s.una(), s.in_flight(), s.acks_below(), s.rx_next(), s.early(), s.beyond_window());
        coop_flight::dump(cofr::kDumpDesync, ("stream to node " + std::to_string(node) + " no longer matches").c_str());
        drop_peer(node, "dropped: its stream no longer matches ours", true, now);
        lost_member = true;
    }
    // A member that keeps its keepalives coming but never acknowledges what we sent (coop_stream.h Stall): its sends held and the
    // outbox growing for as long as it stays joined. Dropped like a silent one; every lease it held ends by "owner left".
    std::vector<int> stalled;
    for (auto& [node, pe] : peers_)
        if (pe.joined && pe.stream.tx_stalled(now)) stalled.push_back(node);
    for (const int node : stalled) {
        const CoopStream& s = peers_.at(node).stream;
        const size_t bytes = s.flight_bytes();
        NXLOG_W("net",
                "coop channel: node %d dropped: no ack progress for %lld s (%zu bytes in flight, %zu frames; seq %u, una %u, %zu bytes "
                "queued behind them)",
                node, static_cast<long long>(s.tx_stall_for(now) / 1000), bytes, s.in_flight(), s.next_seq(), s.una(),
                s.queued_bytes() - bytes);
        char why[96];
        snprintf(why, sizeof why, "timed out: no ack progress for %d s (%zu bytes in flight)",
                 static_cast<int>(CoopStream::kTxStallMs / 1000), bytes);
        coop_flight::dump(cofr::kDumpDesync, ("node " + std::to_string(node) + " stalled: " + why).c_str());
        drop_peer(node, why, true, now);
        lost_member = true;
    }
    // the session lives on: a member that comes back meets a new id, not a refused one. An address that never joined (a straggler
    // of a member that left) costs the others nothing.
    if (lost_member) renew_conn(now);

    std::deque<Pending> fresh;
    {
        std::lock_guard<std::mutex> lk(mu_);
        fresh.swap(outbox_);
        outbox_bytes_.clear();
    }
    for (Pending& m : fresh) {
        auto it = peers_.find(m.node);
        if (it != peers_.end() && it->second.joined) it->second.stream.queue(m.type, std::move(m.data));
    }

    size_t budget = kFramesPerRound;
    bool busy = false;
    if (!peers_.empty()) {
        std::vector<std::pair<const int, Peer>*> order;
        for (auto& e : peers_) order.push_back(&e);
        rr_ = (rr_ + 1) % order.size();
        std::rotate(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(rr_), order.end());
        for (auto* e : order) {
            const int node = e->first;
            Peer& pe = e->second;
            if (!pe.joined) continue;
            const uint32_t dst = ip_of(node);
            const size_t sent = pe.stream.pump(now, budget, [&](const uint8_t* body, size_t n) {
                send_frame(dst, kData, pe.conn, body, n, now);
            });
            if (sent) pe.last_tx_ms = now;
            budget -= sent;
            if (pe.stream.ack_due()) {
                uint8_t ack[kAckBlock];
                pe.stream.put_ack(ack);
                send_frame(dst, kAck, pe.conn, ack, sizeof ack, now);
                pe.stream.ack_sent();
                pe.last_tx_ms = now;
            }
            busy = busy || pe.stream.busy();
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    stream_bytes_.clear();
    for (auto& [node, pe] : peers_)
        if (pe.stream.queued_bytes()) stream_bytes_[node] = pe.stream.queued_bytes();
    return busy;
}

}  // namespace nxrt::vnet

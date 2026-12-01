// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's Link Play health lines (pkp_coop_linkhealth.h): what each part of the game's session still does, one
// line per subsystem, so stage V5's test has evidence in a tester log.
#include "core/pkp_coop_linkhealth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "nxrt/coop_channel.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::linkhealth {

namespace {

constexpr const char* kTag = "pkp";

constexpr double kEvery = 60.0;       // seconds between two sets of lines
constexpr double kFirst = 5.0;        // seconds after the session came up (or the group changed) before a set, so the world has loaded
constexpr double kGap = 1.0;          // a snapshot that stood still longer than this is a gap
constexpr size_t kRemoteSlots = 3;    // the player manager's slots +0x38, +0x40, +0x48
constexpr uint64_t kSnapshotSeq = 0x27b4, kSnapshotWriter = 0x27b6;   // actor: u16 sequence of the last applied record, u8 its writer's index
constexpr uint64_t kNetPending = 0x28;                                 // NM: u32 messages in the reliable queue (RE-A1-A2-A6-A7 5)
constexpr uint32_t kUnknownIndex = 0xff;

// The entry hooks (pkp_coop.cpp), by main offset.
constexpr uint64_t kBuildChange = 0x202760;                                        // the ChangeBlock builder (a member's send)
constexpr uint64_t kApplyChange = 0x549d8c, kApplyAdd = 0x54a62c, kApplyRemove = 0x54a97c;   // the host's apply handlers
constexpr uint64_t kApplyReplace = 0x54b1c0, kApplyPickUp = 0x5545b0, kApplyActivate = 0x54ecc4;
constexpr uint64_t kReplReceive = 0x20ea80, kReplQueue = 0x3f4344;                 // BlockReplication: a member's receive, the host's queue
constexpr uint64_t kCreateNpc = 0x2c2480, kCreateHandled = 0x54bacc;               // create an NPC (a visitor's is the request), the host's handler
constexpr uint64_t kGimmickApply = 0x54d7e4;                                       // SyncGimmickParam's apply

struct Counts {
    uint32_t terrain_sent = 0;
    uint32_t applied[6] = {};   // change, add, remove, replace, pick up, activate
    uint32_t repl_received = 0, repl_queued = 0;
    uint32_t npc_requested = 0, npc_made = 0, npc_handled = 0;
    uint32_t gimmick = 0;
    uint32_t steps = 0, replays = 0, buys = 0;
};

struct Avatar {
    bool have = false;
    uint16_t seq = 0;
    uint8_t writer = 0;
    double moved_at = 0.0;       // when the sequence last changed
    uint32_t moves = 0, gaps = 0;
    double longest = 0.0;        // the longest stand-still since the last set of lines
};

struct Vec {
    float x = 0, y = 0, z = 0;
};

// What another process reports of itself (LinkHealth).
struct Peer {
    uint8_t index = kUnknownIndex;
    uint8_t stage = 0;
    Vec at;
    uint16_t placed = 0;
    uint32_t hash = 0;
    double seen = -1.0;
};

struct State {
    bool up = false;
    double next = 0.0;
    double last = 0.0;                    // the last set of lines
    size_t members = 0;
    Counts now, shown;
    std::array<Avatar, kRemoteSlots> avatars;
    std::unordered_map<uint8_t, Peer> peers;   // by node
};
State& st() {
    static State s;
    return s;
}

float distance(const Vec& a, const Vec& b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

uint64_t player_at(uint64_t slot) {
    const uint64_t m = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!guest::ok(m, slot + 8)) return 0;
    const uint64_t p = guest::rd<uint64_t>(m + slot);
    return guest::ok(p, kSnapshotWriter + 1) && guest::ok(p + layout::kPosition, 12) ? p : 0;
}

Vec place_of(uint64_t player) {
    Vec v;
    std::memcpy(&v, reinterpret_cast<const void*>(player + layout::kPosition), sizeof v);
    return v;
}

// The node whose report names this Link Play index, or -1.
int node_of_index(const State& s, uint8_t index) {
    for (const auto& [node, p] : s.peers)
        if (p.index == index) return node;
    return -1;
}

// Every frame: how often each remote avatar's snapshot moves, and its longest stand-still.
void watch_avatars(State& s, double now) {
    for (size_t i = 0; i < kRemoteSlots; ++i) {
        Avatar& a = s.avatars[i];
        const uint64_t p = player_at(layout::kManagerPlayer + 8 * (i + 1));
        if (!p) {
            a = Avatar{};
            continue;
        }
        const uint16_t seq = guest::rd<uint16_t>(p + kSnapshotSeq);
        a.writer = guest::rd<uint8_t>(p + kSnapshotWriter);
        if (!a.have) {
            a = Avatar{};
            a.have = true;
            a.seq = seq;
            a.moved_at = now;
            continue;
        }
        if (seq == a.seq) continue;
        const double stood = now - a.moved_at;
        if (stood > kGap) ++a.gaps;
        a.longest = std::max(a.longest, stood);
        a.seq = seq;
        a.moved_at = now;
        ++a.moves;
    }
}

std::string when(double age) { return journal::fmt("%.0f s old", age); }

void avatars_line(State& s, double now, double window) {
    size_t shown = 0;
    const uint64_t me = player_at(layout::kManagerPlayer);
    const Vec here = me ? place_of(me) : Vec{};
    for (size_t i = 0; i < kRemoteSlots; ++i) {
        Avatar& a = s.avatars[i];
        const uint64_t p = player_at(layout::kManagerPlayer + 8 * (i + 1));
        if (!p || !a.have) continue;
        ++shown;
        const double age = now - a.moved_at;
        const double longest = std::max(a.longest, age > kGap ? age : 0.0);
        const int node = node_of_index(s, a.writer);
        const Vec at = place_of(p);
        std::string who = "index " + std::to_string(a.writer);
        std::string report = "no report from it yet";
        if (node >= 0) {
            const Peer& peer = s.peers[static_cast<uint8_t>(node)];
            who += journal::fmt(", n%d %s", node, notice::name_of(static_cast<uint8_t>(node)).c_str());
            const double old = now - peer.seen;
            report = peer.stage == stage_here()
                         ? journal::fmt("its own report (%.0f, %.0f, %.0f) %.0f apart (%s)", peer.at.x, peer.at.y, peer.at.z, distance(at, peer.at), when(old).c_str())
                         : journal::fmt("it reports area %u, here is %u (%s)", peer.stage, stage_here(), when(old).c_str());
        }
        NXLOG_I(kTag, "Co-op health avatars: slot %zu (%s): snapshot age %.2f s, %u moves and %u gaps over %.1f s in %.0f s (longest stand-still %.1f s); at (%.0f, %.0f, %.0f), "
                      "%s; this player at (%.0f, %.0f, %.0f)",
                i + 1, who.c_str(), age, a.moves, a.gaps, kGap, window, longest, at.x, at.y, at.z, report.c_str(), here.x, here.y, here.z);
        a.moves = a.gaps = 0;
        a.longest = 0.0;
    }
    if (shown != s.members)
        NXLOG_I(kTag, "Co-op health avatars: %zu remote avatars in this world for %zu other members (area %u)", shown, s.members, stage_here());
}

void terrain_line(const State& s, double window) {
    const Counts &n = s.now, &p = s.shown;
    NXLOG_I(kTag, "Co-op health terrain: in %.0f s ChangeBlock built %u (session %u), host applies %u (change %u, add %u, remove %u, replace %u, pick up %u, activate %u), "
                  "replication received %u, queued %u (session: applied %u, received %u, queued %u); the per-area terrain hash is not read",
            window, n.terrain_sent - p.terrain_sent, n.terrain_sent,
            n.applied[0] + n.applied[1] + n.applied[2] + n.applied[3] + n.applied[4] + n.applied[5] -
                (p.applied[0] + p.applied[1] + p.applied[2] + p.applied[3] + p.applied[4] + p.applied[5]),
            n.applied[0] - p.applied[0], n.applied[1] - p.applied[1], n.applied[2] - p.applied[2], n.applied[3] - p.applied[3],
            n.applied[4] - p.applied[4], n.applied[5] - p.applied[5], n.repl_received - p.repl_received, n.repl_queued - p.repl_queued,
            n.applied[0] + n.applied[1] + n.applied[2] + n.applied[3] + n.applied[4] + n.applied[5], n.repl_received, n.repl_queued);
}

void creatures_line(const State& s, double window) {
    const Counts &n = s.now, &p = s.shown;
    uint32_t placed = 0, hash = 0;
    const bool read = trace::chara_census(&placed, &hash);
    NXLOG_I(kTag, "Co-op health creatures: area %u: %s%u characters placed, data id hash %08x; in %.0f s creates run here %u, as a request to the host %u, host handled %u",
            stage_here(), read ? "" : "records not readable: ", placed, hash, window, n.npc_made - p.npc_made, n.npc_requested - p.npc_requested,
            n.npc_handled - p.npc_handled);
    const double now = qpc::seconds();
    for (const auto& [node, peer] : s.peers) {
        if (peer.seen < 0.0) continue;
        const char* verdict = peer.stage != stage_here() ? "another area" : (peer.placed == placed && peer.hash == hash) ? "the same" : "DIFFERENT";
        NXLOG_I(kTag, "Co-op health creatures: n%u (%s) reports area %u: %u characters, hash %08x (%s): %s", node,
                notice::name_of(node).c_str(), peer.stage, peer.placed, peer.hash, when(now - peer.seen).c_str(), verdict);
    }
}

void gimmicks_line(const State& s, double window) {
    NXLOG_I(kTag, "Co-op health gimmicks: SyncGimmickParam applied here %u in %.0f s (session %u); its senders are per class and are not counted; states that differ "
                  "after the digest are the sync audit's lines",
            s.now.gimmick - s.shown.gimmick, window, s.now.gimmick);
}

void requests_line(const State& s, double window) {
    NXLOG_I(kTag, "Co-op health requests: in %.0f s general-request steps made here %u, replays (kind 6) run here %u, challenge buys %u (session %u, %u, %u)", window,
            s.now.steps - s.shown.steps, s.now.replays - s.shown.replays, s.now.buys - s.shown.buys, s.now.steps, s.now.replays, s.now.buys);
}

void session_line(const State& s) {
    const uint64_t nm = guest::deref(base() + layout::kNetManager);
    std::string members;
    for (int node : link::members()) members += journal::fmt(" n%d %zu B", node, nxrt::coop_channel::queued_bytes(node));
    if (!nm || !guest::ok(nm, layout::kNetQualityPing + 4)) {
        NXLOG_I(kTag, "Co-op health session: the network manager is not readable; channel queue:%s", members.empty() ? " none" : members.c_str());
        return;
    }
    NXLOG_I(kTag, "Co-op health session: game queue %u pending, quality level %u, worst loss %.2f %%, worst ping %d ms; our channel's queued bytes:%s; the resend and "
                  "duplicate counts are the session slice's hooks",
            guest::rd<uint32_t>(nm + kNetPending), guest::rd<uint32_t>(nm + layout::kNetQualityLevel),
            guest::rd<int32_t>(nm + layout::kNetQualityLoss) / 100.0, guest::rd<int32_t>(nm + layout::kNetQualityPing),
            members.empty() ? " none" : members.c_str());
}

// This process's own side, to everyone (shared through the authority).
void report() {
    uint32_t placed = 0, hash = 0;
    trace::chara_census(&placed, &hash);
    const uint64_t me = player_at(layout::kManagerPlayer);
    Vec at;
    if (me) at = place_of(me);
    uint32_t bits[3];
    std::memcpy(bits, &at, sizeof bits);
    link::share(wire::Type::LinkHealth,
                wire::Writer(link::self()).u8(charown::own_index()).u8(stage_here()).u32(bits[0]).u32(bits[1]).u32(bits[2])
                    .u16(static_cast<uint16_t>(placed > 0xffff ? 0xffff : placed)).u32(hash).take());
}

}  // namespace

void note(Note n) {
    Counts& c = st().now;
    switch (n) {
        case Note::GeneralStep: ++c.steps; break;
        case Note::GeneralReplay: ++c.replays; break;
        case Note::ChallengeBuy: ++c.buys; break;
    }
}

int on_site(::Ctx*, uint64_t site) {
    Counts& c = st().now;
    switch (site) {
        case kBuildChange: ++c.terrain_sent; break;
        case kApplyChange: ++c.applied[0]; break;
        case kApplyAdd: ++c.applied[1]; break;
        case kApplyRemove: ++c.applied[2]; break;
        case kApplyReplace: ++c.applied[3]; break;
        case kApplyPickUp: ++c.applied[4]; break;
        case kApplyActivate: ++c.applied[5]; break;
        case kReplReceive: ++c.repl_received; break;
        case kReplQueue: ++c.repl_queued; break;
        case kCreateNpc: ++(link::visiting() ? c.npc_requested : c.npc_made); break;   // a visitor's create is a RequestCreateNPC
        case kCreateHandled: ++c.npc_handled; break;
        case kGimmickApply: ++c.gimmick; break;
        default: break;
    }
    return 0;
}

void on_report_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    Peer p;
    p.index = r.u8();
    p.stage = r.u8();
    uint32_t bits[3] = {r.u32(), r.u32(), r.u32()};
    p.placed = r.u16();
    p.hash = r.u32();
    if (!r.ok() || origin == link::self()) return;
    std::memcpy(&p.at, bits, sizeof bits);
    p.seen = qpc::seconds();
    st().peers[origin] = p;
}

void tick(::Ctx*, bool in_game) {
    State& s = st();
    if (!link::in_session()) {
        if (s.up) s = State{};
        return;
    }
    const double now = qpc::seconds();
    if (!s.up) {
        s.up = true;
        s.last = now;
        s.next = now + kFirst;
        s.members = link::member_count();
    }
    if (!in_game) return;
    watch_avatars(s, now);
    if (const size_t members = link::member_count(); members != s.members) {   // the group changed: a set soon, to see how it settled
        s.members = members;
        s.next = std::min(s.next, now + kFirst);
        const std::vector<int> nodes = link::members();   // a leaver's report goes
        for (auto it = s.peers.begin(); it != s.peers.end();)
            it = std::find(nodes.begin(), nodes.end(), it->first) == nodes.end() ? s.peers.erase(it) : std::next(it);
    }
    if (now < s.next) return;
    const double window = now - s.last;
    s.next = now + kEvery;
    s.last = now;
    NXLOG_I(kTag, "Co-op health: set at node %u (%s), %zu other members, area %u", link::self(), link::is_authority() ? "the authority" : "a member", s.members,
            stage_here());
    report();
    avatars_line(s, now, window);
    terrain_line(s, window);
    creatures_line(s, window);
    gimmicks_line(s, window);
    requests_line(s, window);
    session_line(s);
    s.shown = s.now;
}

void on_session_change(bool, bool) { reset(); }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::linkhealth

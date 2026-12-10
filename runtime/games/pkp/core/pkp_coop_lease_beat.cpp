// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's claim beats (pkp_coop_lease.h). The owner side marks what it holds (beat_mine); every kBeatEvery a
// member sends its marks to the authority in one ClaimBeat (wire.h), flagged while it is in its own trip window, so the authority
// keeps its claims through its load. A member in its window sends the flag even with no marks, and once more without it when the
// window ends. The route is not held by the trip window (pkp_coop_link.cpp), so beats pass both sides' loads. On the authority a mark
// beats its own claim at once, with no message.
#include "core/pkp_coop_lease.h"

#include <algorithm>
#include <vector>

#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_internal.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::lease {

namespace {

constexpr double kBeatEvery = 2.0;   // three beats in a beaten kind's 6 s ttl (the channel's own receive timeout)
constexpr size_t kPerMessage = 255;  // ClaimBeat's u8 count
constexpr uint8_t kInWindow = 1;     // ClaimBeat flags bit 0: the sender is in its own trip window

struct Mark {
    uint8_t kind;
    uint64_t key;
    uint32_t word;   // beat_mine's latest
    uint32_t gen;    // the claim generation the owner holds (0: unknown)
};

struct State {
    std::vector<Mark> marks;   // since the last beat
    double sent = 0;
    bool window = false;   // the last beat said "in my window"
};
State& st() {
    static State s;
    return s;
}

void send(const std::vector<Mark>& marks, bool window) {
    size_t at = 0;
    do {
        const size_t n = std::min(kPerMessage, marks.size() - at);
        wire::Writer w(link::self());
        w.u8(window ? kInWindow : 0).u8(static_cast<uint8_t>(n));
        for (size_t i = 0; i < n; ++i) w.u8(marks[at + i].kind).u64(marks[at + i].key).u32(marks[at + i].word);
        w.u32(epoch::world());
        for (size_t i = 0; i < n; ++i) w.u32(marks[at + i].gen);
        link::to_authority(wire::Type::ClaimBeat, w.take());
        at += n;
    } while (at < marks.size());
}

}  // namespace

void beat_mine(const Kind& k, uint64_t key, uint32_t word, uint32_t gen) {
    if (!link::in_session()) return;
    const uint8_t kind = static_cast<uint8_t>(k.id);
    if (link::is_authority()) {
        detail::beaten(link::self(), kind, key, word, gen);
        return;
    }
    State& s = st();
    const auto it = std::find_if(s.marks.begin(), s.marks.end(), [&](const Mark& m) { return m.kind == kind && m.key == key; });
    if (it == s.marks.end()) s.marks.push_back(Mark{kind, key, word, gen});
    else it->word = word, it->gen = gen;
}

void on_beat_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint8_t flags = r.u8();
    const uint8_t n = r.u8();
    if (!r.ok() || !link::is_authority()) return;
    detail::in_window(origin, (flags & kInWindow) != 0);
    std::vector<Mark> marks;
    for (uint8_t i = 0; i < n; ++i) {
        const uint8_t kind = r.u8();
        const uint64_t key = r.u64();
        const uint32_t word = r.u32();
        if (!r.ok()) return;
        marks.push_back(Mark{kind, key, word, 0});
    }
    const uint32_t world = r.u32();
    for (Mark& m : marks) m.gen = r.u32();
    if (!r.ok()) {
        NXLOG_W("pkp", "Co-op lease: a ClaimBeat from node %u with %u mark(s) is short (no epoch or generations): not counted", origin, n);
        return;
    }
    if (!epoch::accept(origin, world, "a ClaimBeat (its marks are not counted)", n ? marks[0].key : 0)) return;
    for (const Mark& m : marks) detail::beaten(origin, m.kind, m.key, m.word, m.gen);
}

namespace detail {

void beat_tick() {
    State& s = st();
    if (!link::in_session() || link::is_authority()) {
        s.marks.clear();
        s.window = false;
        return;
    }
    const double now = qpc::seconds();
    if (now - s.sent < kBeatEvery) return;
    const bool window = entry::in_trip();
    if (s.marks.empty() && !window && !s.window) return;
    send(s.marks, window);
    s.marks.clear();
    s.sent = now;
    s.window = window;
}

void beat_reset() { st() = State{}; }

}  // namespace detail

}  // namespace nxrt::games::pkp::coop::lease

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's claim beats (pkp_coop_lease.h). The owner side marks what it holds (beat_mine); every kBeatEvery a
// member sends its marks to the authority in one ClaimBeat (wire.h), flagged while it is in its own trip window, so the authority
// keeps its claims through its load. A member in its window sends the flag even with no marks, and once more without it when the
// window ends. The route is not held by the trip window (pkp_coop_link.cpp), so beats pass both sides' loads. On the authority a mark
// beats its own claim at once, with no message.
#include "core/pkp_coop_lease.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "core/pkp_coop_internal.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::lease {

namespace {

constexpr double kBeatEvery = 2.0;   // three beats in a beaten kind's 6 s ttl (the channel's own receive timeout)
constexpr size_t kPerMessage = 255;  // ClaimBeat's u8 count
constexpr uint8_t kInWindow = 1;     // ClaimBeat flags bit 0: the sender is in its own trip window

struct State {
    std::vector<std::pair<uint8_t, uint64_t>> marks;   // (kind, key) since the last beat
    double sent = 0;
    bool window = false;   // the last beat said "in my window"
};
State& st() {
    static State s;
    return s;
}

void send(const std::vector<std::pair<uint8_t, uint64_t>>& marks, bool window) {
    size_t at = 0;
    do {
        const size_t n = std::min(kPerMessage, marks.size() - at);
        wire::Writer w(link::self());
        w.u8(window ? kInWindow : 0).u8(static_cast<uint8_t>(n));
        for (size_t i = 0; i < n; ++i) w.u8(marks[at + i].first).u64(marks[at + i].second);
        link::to_authority(wire::Type::ClaimBeat, w.take());
        at += n;
    } while (at < marks.size());
}

}  // namespace

void beat_mine(const Kind& k, uint64_t key) {
    if (!link::in_session()) return;
    const uint8_t kind = static_cast<uint8_t>(k.id);
    if (link::is_authority()) {
        detail::beaten(link::self(), kind, key);
        return;
    }
    State& s = st();
    const auto mark = std::make_pair(kind, key);
    if (std::find(s.marks.begin(), s.marks.end(), mark) == s.marks.end()) s.marks.push_back(mark);
}

void on_beat_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint8_t flags = r.u8();
    const uint8_t n = r.u8();
    if (!r.ok() || !link::is_authority()) return;
    detail::in_window(origin, (flags & kInWindow) != 0);
    for (uint8_t i = 0; i < n; ++i) {
        const uint8_t kind = r.u8();
        const uint64_t key = r.u64();
        if (!r.ok()) return;
        detail::beaten(origin, kind, key);
    }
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

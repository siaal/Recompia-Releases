// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's held story events (pkp_coop_internal.h; RE: modding-docs coop-v2/HELD-EVENTS-RE.md).
// A queued event whose flag word (rec +0x704) has bit 22 waits, on a Link Play visitor, until 0x313418 says so: on a visitor that is
// "Link Play's request counters are equal" (block map +0x9218378: u16 requests sent, u16 answers taken). Every co-op member is a
// visitor. Once one request goes unanswered the two never meet again, and every such event (story text, the scene after a placement)
// waits for the rest of the session; when the member drops home, the visitor bit clears and they all play at once.
//   0x313418 (entry hook), on a member in a session: when the counters have stood unequal, without the answers moving, for kStall
//   seconds, the answer is "ready" (as at home) for EVERY caller. While they are equal, or still moving, the game's own test runs.
//   The nine callers (RE-Q14-Q16-Q23 Q15: the event queue's ready test 0x479c60, a state predicate, the release closes of the
//   classes 0x3268000 / 0x32762f8 / 0x326d7e0 / 0x3278b08 and 0x83e1c0, and 0x841c40's per-frame release) are one stall seen by nine
//   consumers; each tolerates the flip (a release record is kept by linkqueue, a retried block just runs). The six close gates also
//   have their own midhooks (pkp_coop_linkqueue.cpp: true at once, as their close is one-shot). No caller list remains; each
//   caller's first answer in a stall is logged, which also shows a tenth caller.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::held {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kStall = 5.0;
constexpr size_t kLoggedMax = 16;
constexpr double kLogEvery = 5.0;   // a caller's answer is logged again after this long

struct State {
    bool unequal = false;    // the counters stood unequal at the last call
    uint16_t sent = 0, answered = 0;
    double since = 0;        // when they became unequal, or last moved
    bool passing = false;    // the last answer was ours; logged once per stall
    uint32_t passed = 0;     // answers let through in this stall
    struct Logged {
        uint64_t from;
        double at;
    };
    std::vector<Logged> logged;   // the callers whose answer was logged in this stall
};
State& st() {
    static State s;
    return s;
}

}  // namespace

int on_visitor_sync(::Ctx* c) {
    if (link::standing() != link::Standing::Member) return 0;
    State& s = st();
    const uint64_t bm = guest::rd<uint64_t>(base() + layout::kWorld);
    if (!guest::ok(bm, 8) || !guest::ok(bm + layout::kWorldRequests, 4)) return 0;
    const uint16_t sent = guest::rd<uint16_t>(bm + layout::kWorldRequests), answered = guest::rd<uint16_t>(bm + layout::kWorldRequests + 2);
    const double t = qpc::seconds();
    if (sent == answered) {
        if (s.passing)
            NXLOG_I(kTag, "Co-op held events: Link Play's request counters met again (%u); %u stall answers were given", sent, s.passed);
        s = State{};
        return 0;   // the game's own test passes
    }
    if (!s.unequal || sent != s.sent || answered != s.answered) {
        s.unequal = true;
        s.sent = sent;
        s.answered = answered;
        s.since = t;
        return 0;
    }
    if (t - s.since < kStall) return 0;
    if (!s.passing) {
        s.passing = true;
        NXLOG_W(kTag,
                "Co-op held events: Link Play's request counters stand at %u sent / %u answered for %.0f s; whatever waits on them "
                "runs now, as at home",
                sent, answered, t - s.since);
    }
    ++s.passed;
    const uint64_t from = c->x[30] - base();
    State::Logged* seen = nullptr;
    for (State::Logged& l : s.logged)
        if (l.from == from) seen = &l;
    if (!seen && s.logged.size() < kLoggedMax) {
        s.logged.push_back({from, t});
        NXLOG_I(kTag, "Co-op held events: 313418 stall override for main+0x%llx (%u sent / %u answered, stalled %.1f s)",
                static_cast<unsigned long long>(from), sent, answered, t - s.since);
    } else if (seen && t - seen->at >= kLogEvery) {
        seen->at = t;
        NXLOG_I(kTag, "Co-op held events: 313418 stall override for main+0x%llx again (%u answers given in this stall)",
                static_cast<unsigned long long>(from), s.passed);
    }
    c->x[0] = 1;
    return 1;
}

// A stall's clock is the session's whose counters it read: a session that starts while one stood unequal starts its own.
void on_session_change() {
    State& s = st();
    if (s.unequal)
        NXLOG_I(kTag, "Co-op held events: the session changed while the request counters stood at %u sent / %u answered (%u held events "
                "let through); the stall is forgotten", s.sent, s.answered, s.passed);
    s = State{};
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::held

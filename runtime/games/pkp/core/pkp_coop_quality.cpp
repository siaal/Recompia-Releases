// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the game's "connection is unstable" notice is not shown in a co-op session (pkp_coop_internal.h; RE: modding-docs
// coop-v2/UNSTABLE-RE.md), and a log line says when the game's level changes.
//
// The "connection is unstable" message and the signal icon come only from the game's link-quality step 0x53ca60 (the network manager's
// tick): the worst member's ping (mean of the last ten round trips, ms; NM+0xb337c) and loss (10000 minus the ratio of packets received to
// packets the peer says it sent, 1/10000; NM+0xb3378) give the level NM+0xb336c (0 good, 1 and 2 unstable, 3 the warning before the game's
// 20 s self-disconnect, which co-op holds: pkp_coop_cutoff.cpp)
// and the bars NM+0xb3370. Its thresholds are those of a local wireless link (level 1 from 330 ms), and its ping is measured on the game
// thread, so a session over the internet or a long frame on either PC raises it while the game plays fine (#936). The level's only readers
// are the HUD widget 0x14a, its animations and a cue timer, so at the simulation step's entry (after the network tick, before the HUD
// reads it in the same frame) levels 1, 2 and 3 are written back as 0 with empty bars. Level 3 was kept while the game's own
// self-disconnect (ping over 1499 ms for 20 s, NM+0xb3374) still happened, as its warning; co-op holds that cut (pkp_coop_cutoff.cpp),
// so there is nothing to warn of. The game's level is logged with the ping and loss that raised it, so a run still says when the link
// was slow.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstdint>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::quality {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kLogGap = 2.0;   // seconds between two lines

constexpr double kGapWindow = 5.0;   // seconds of frame gaps the level line looks back over

struct State {
    uint32_t level = 0;
    double logged = -100.0;
    double last_step = 0;      // the previous simulation step
    double worst_gap = 0;      // the longest time between two steps in the current window
    double gap_since = 0;      // the window's start
};
State& st() {
    static State s;
    return s;
}

}  // namespace

int on_sim_step(::Ctx*) {
    if (!link::in_session()) return 0;
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    if (!guest::ok(nm, layout::kNetQualityPing + 4)) return 0;
    const uint32_t level = guest::rd<uint32_t>(nm + layout::kNetQualityLevel);
    State& s = st();
    const double now = qpc::seconds();
    // A long frame here delays this process's answers to the others' pings, which raises their ping: the line says how long the
    // longest frame of the last few seconds was, so a stall can be told from the network.
    if (s.last_step > 0 && now - s.last_step > s.worst_gap) s.worst_gap = now - s.last_step;
    s.last_step = now;
    const double worst = s.worst_gap;
    if (now - s.gap_since > kGapWindow) {
        s.gap_since = now;
        s.worst_gap = 0;
    }
    if (level >= 1 && level <= 3) {   // 0 is good already
        guest::wr<uint32_t>(nm + layout::kNetQualityLevel, 0);
        guest::wr<uint32_t>(nm + layout::kNetQualityBars, 0);   // f32 0.0
    }
    if (level == s.level || now - s.logged < kLogGap) return 0;
    s.level = level;
    s.logged = now;
    NXLOG_I(kTag, "Co-op link: the game's quality level is now %u%s (ping %d ms, loss %d/10000; longest frame here in the last %.0f-%.0f s: %.0f ms)",
            level, level >= 1 && level <= 3 ? ", not shown" : "", guest::rd<int32_t>(nm + layout::kNetQualityPing),
            guest::rd<int32_t>(nm + layout::kNetQualityLoss), kGapWindow, 2 * kGapWindow, worst * 1000.0);
    return 0;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::quality

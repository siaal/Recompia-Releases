// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's world epoch (pkp_coop_epoch.h).
#include "core/pkp_coop_epoch.h"

#include <random>

#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::epoch {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kStale{"epoch.stale", journal::Area::Sync, 10.0};

struct State {
    uint32_t world = 0;
    uint32_t refused = 0;   // messages refused since the epoch last changed
};
State& st() {
    static State s;
    return s;
}

}  // namespace

uint32_t world() { return st().world; }

void bump(const char* why) {
    State& s = st();
    if (!link::in_session() || !link::is_authority()) return;
    const uint32_t was = s.world;
    if (!++s.world) s.world = 1;
    NXLOG_I(kTag, "Co-op epoch: world epoch %u -> %u (%s; %zu member(s); %u message(s) refused under the old one)", was, s.world, why,
            link::member_count(), s.refused);
    s.refused = 0;
    group::send_whole();
}

void learn(uint32_t e, const char* via) {
    State& s = st();
    if (link::is_authority() || e == s.world) return;
    NXLOG_I(kTag, "Co-op epoch: member took the authority's world epoch %u (was %u) from %s", e, s.world, via);
    s.world = e;
}

bool accept(int node, uint32_t theirs, const char* what, uint64_t key) {
    State& s = st();
    if (theirs == s.world) return true;
    ++s.refused;
    flight::claim(0, key, node, 4, 0);
    refuse::say(kStale, node, "%s from node %d (key 0x%llx) carries world epoch %u, this authority's is %u: not applied", what, node,
                static_cast<unsigned long long>(key), theirs, s.world);
    return false;
}

void on_session_change(bool joined, bool authority) {
    State& s = st();
    const uint32_t was = s.world;
    s.refused = 0;
    if (joined && authority) {
        std::random_device rd;
        s.world = rd() | 1u;
        NXLOG_I(kTag, "Co-op epoch: session opened here: world epoch %u (random)", s.world);
    } else {
        s.world = 0;
        NXLOG_I(kTag, "Co-op epoch: %s a session: world epoch %u forgotten%s", joined ? "joined" : "left", was,
                joined ? " (a member learns the authority's from its GroupState or EntryDone)" : "");
    }
}

}  // namespace nxrt::games::pkp::coop::epoch

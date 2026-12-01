// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's give log (co-op robustness plan R12, RE: modding-docs coop-v2/robustness/RE-Q2-Q4.md Q4). The one
// funnel of "an item enters a player's bag" is 0x2e49c0(player, stack, &res, w3, w4, w5, w6, w7): the item is u16[stack + 8] & 0x1fff,
// w7 bit 0 posts the kind-10 notice. Three wrappers call it (0x2e4970 quiet, returns 0x2e499c; 0x2e4ea4 with message and notice,
// returns 0x2e4ec8; 0x2e4ed8, returns 0x2e4ef4) and 11 callers call it directly. Origin is not readable at the funnel (through a
// wrapper x30 is the wrapper's), so each wrapper's entry is hooked too and the caller is read there. 0x3bcdc0 is not a give funnel
// (it queues the item-get scene; the bag add is the scene's own event, later): the shared gives stay where they are hooked
// (pkp_coop_catchup.cpp: the script command 0xbea and the character reward list).
//
// This part decides nothing: every give, in a session, is one line (tag "Co-op give:") with the player's slot, the item, the way in,
// the caller's return address and the actor's cause when the authority runs it for a member, so a tester log classes the callers
// RE could not read (0x497920, 0x498f8c, 0x4953e0, 0x4acef8, 0x4b0908, 0x5868c0, 0x5a3d40, 0xd85e0, 0xdb5e0) and the share rule can
// be decided from evidence (project rule 6.8). A caller's first kFirst gives are all said, then every kEvery-th with its count (the
// counts are the process's, never reset: they only thin the log).
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::gives {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kFunnel = 0x2e49c0, kQuiet = 0x2e4970, kMessage = 0x2e4ea4, kNoticeOnly = 0x2e4ed8;
constexpr uint64_t kQuietRet = 0x2e499c, kMessageRet = 0x2e4ec8, kNoticeOnlyRet = 0x2e4ef4;   // the wrappers' calls of the funnel
constexpr uint64_t kItemOf = 8;       // stack + : u16, the item in its low 13 bits
constexpr uint16_t kItemMask = 0x1fff;
constexpr uint32_t kFirst = 3, kEvery = 25;

struct Seen {
    uint64_t entry, from;
    uint32_t count;
};

struct State {
    std::vector<Seen> seen;
};
State& st() {
    static State s;
    return s;
}

const char* via_name(uint64_t entry) {
    switch (entry) {
    case kQuiet: return "quiet wrapper 0x2e4970";
    case kMessage: return "wrapper with message 0x2e4ea4";
    case kNoticeOnly: return "wrapper 0x2e4ed8";
    default: return "direct 0x2e49c0";
    }
}

}  // namespace

int on_give(::Ctx* c, uint64_t entry) {
    if (!link::in_session()) return 0;
    const uint64_t from = c->x[30] - base();
    if (entry == kFunnel && (from == kQuietRet || from == kMessageRet || from == kNoticeOnlyRet)) return 0;   // said at the wrapper's entry
    uint32_t n = 0;
    State& s = st();
    Seen* row = nullptr;
    for (Seen& r : s.seen)
        if (r.entry == entry && r.from == from) row = &r;
    if (!row) {
        s.seen.push_back(Seen{entry, from, 0});
        row = &s.seen.back();
    }
    n = ++row->count;
    if (n > kFirst && n % kEvery) return 0;
    const uint64_t stack = c->x[1];
    const int item = guest::ok(stack + kItemOf, 2) ? guest::rd<uint16_t>(stack + kItemOf) & kItemMask : -1;
    actor::Cause who;
    const bool have = actor::now(&who);
    NXLOG_I(kTag, "Co-op give: item %d to player object 0x%llx%s via %s from main+0x%llx (%u so far from there)%s%s", item,
            static_cast<unsigned long long>(c->x[0]), c->x[0] == local_player() ? " (this process's own player)" : "", via_name(entry),
            static_cast<unsigned long long>(from), n, have ? ", run for " : "", have ? actor::name(who).c_str() : "");
    return 0;
}

}  // namespace nxrt::games::pkp::coop::gives

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the contents scheduler's trigger lists (modding-docs coop-v2/sync-overhaul/RE-Q5-Q11-Q14-scheduler.md 14.1), read as
// the game walks them. One walk for every co-op file that looks for a record in a list (the building-done repair, the intents'
// "a record waits" test).
//
// SC = *(*(main + layout::kGameState) + layout::kContentsScheduler). A list at SC + layout::kContentsLists + i * kContentsListSize:
// +0x10 its first node, u32 +0x24 its record count; a node: +0 the record, +0x10 the next node (the list's own address ends it).
// The walk stops at the count, at kWalkMax nodes, at a null node or at the list itself.
#pragma once
#include <cstdint>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

namespace nxrt::games::pkp::contentslists {

constexpr uint32_t kWalkMax = 4096;   // nodes walked in one trigger list

// The scheduler SC, or 0 while the game state or it is not there.
inline uint64_t scheduler(uint64_t base) {
    const uint64_t gm = guest::rd<uint64_t>(base + layout::kGameState);
    return gm && guest::ok(gm + layout::kContentsScheduler, 8) ? guest::rd<uint64_t>(gm + layout::kContentsScheduler) : 0;
}

// How a walk ended: every node seen, fn asked to stop at a record, or a list or node that could not be read.
enum class Walk : uint8_t { Ended, Stopped, Broken };

// Calls fn(record) for each record of the list at SC + list, in list order, until fn returns true.
template <class Fn>
Walk each_record(uint64_t sc, uint64_t list, Fn&& fn) {
    const uint64_t l = sc + list;
    if (!guest::ok(l, layout::kContentsListCount + 4)) return Walk::Broken;
    const uint32_t n = guest::rd<uint32_t>(l + layout::kContentsListCount);
    uint64_t node = guest::rd<uint64_t>(l + layout::kContentsListFirst);
    for (uint32_t i = 0; i < n && i < kWalkMax && node && node != l; ++i) {
        if (!guest::ok(node, layout::kContentsNodeNext + 8)) return Walk::Broken;
        const uint64_t rec = guest::rd<uint64_t>(node);
        node = guest::rd<uint64_t>(node + layout::kContentsNodeNext);
        if (fn(rec)) return Walk::Stopped;
    }
    return Walk::Ended;
}

}  // namespace nxrt::games::pkp::contentslists

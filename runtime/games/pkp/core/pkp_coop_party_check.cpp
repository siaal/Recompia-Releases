// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's party check (co-op robustness plan R12, RE: modding-docs coop-v2/robustness/RE-Q5-Q6-Q26.md, coop-v2/
// party-checks/conditions.md section 4). The party rows (pkp_coop_party_table.inc) answer a one-player check of the authority's
// contents evaluator for the whole party, so a record the poller queues because a teammate stood in a box or held an item is
// queued by the authority with nothing that says whose it is. The actor (pkp_coop_actor.cpp) asks here, at queue time, for the record's
// own condition: which teammate met a widened leaf that this process's own player does not. That teammate is the record's cause
// ("check"), so its scene, warp and give go to that player and not to the host. Derived from the condition and the world at the
// moment, never from an answer remembered earlier: an AND that failed after a widened leaf answered could not leave a stale witness
// for the next record.
//
// A leaf is read with the layout the evaluator reads it with (V conditions.md, the lifted handlers):
//   0xbb8 (0x129d14), a place: u32 words at +8 .. +0x1c are the box's min x, y, z and max x, y, z (each an s16), tested as
//         pkp_coop_party.cpp's box_holds does.
// The other widened kinds are named and said once each (the leaf's argument layout is not read for Check yet): 0x7e4 / 0x7da / 0x7e5
// (an item or a category in a bag), 0xc80 / 0xc81 (near a creature), 0xb62 (a placed thing near), 0xa41 (the owner area), 0x87a /
// 0x87c (a follower): their records are queued with no cause, as the authority's own.
#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"

#include <algorithm>
#include <string>
#include <vector>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::party {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint32_t kBoxKind = 0xbb8;
constexpr uint64_t kBoxWords = 0x20;   // the leaf's bytes: kind, negate, six bounds
// The widened kinds whose leaf layout Check does not read.
constexpr uint32_t kNotDerived[] = {0x7e4, 0x7da, 0x7e5, 0xc80, 0xc81, 0xb62, 0xa41, 0x87a, 0x87c};

}  // namespace

bool check_of(uint64_t cond, uint8_t* node, uint32_t* kind, std::string* what) {
    static std::vector<uint32_t> said;   // game thread: the kinds named once
    bool found = false;
    contentslists::each_leaf(cond, kBoxKind, kBoxWords, [&](uint64_t leaf, uint64_t left) {
        if (left < kBoxWords) return false;
        int16_t box[6];
        for (int i = 0; i < 6; ++i) box[i] = static_cast<int16_t>(guest::rd<uint32_t>(leaf + 8 + i * 4) & 0xffff);
        uint8_t index = 0;
        if (!box_witness(box, &index)) return false;
        const int n = charown::node_of(index);
        if (n < 0) {   // the member's index is learned from its claim asks: not yet, or it is the authority's own
            NXLOG_I(kTag, "Co-op party check: a teammate with member index %u stands in a 0xbb8 box, but no node has that index here yet: "
                    "the record runs as the authority's own", index);
            return false;
        }
        *node = static_cast<uint8_t>(n);
        *kind = kBoxKind;
        *what = "leaf 0xbb8: the box " + std::to_string(box[0]) + "," + std::to_string(box[1]) + "," + std::to_string(box[2]) + ".." +
                std::to_string(box[3]) + "," + std::to_string(box[4]) + "," + std::to_string(box[5]) + " holds that player's cell, not this one's";
        found = true;
        return true;
    });
    if (found) return true;
    for (const uint32_t k : kNotDerived) {
        if (std::find(said.begin(), said.end(), k) != said.end()) continue;
        if (contentslists::each_leaf(cond, k, 0x20, [](uint64_t, uint64_t) { return true; }) != contentslists::Scan::Found) continue;
        said.push_back(k);
        NXLOG_I(kTag, "Co-op party check: a record's condition has leaf 0x%x, which the party rows widen; its cause is not derived (the "
                "leaf's layout is not read for Check): the record runs as the authority's own", k);
    }
    return false;
}

}  // namespace nxrt::games::pkp::coop::party

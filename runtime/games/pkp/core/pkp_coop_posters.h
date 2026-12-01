// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's notice posters (co-op robustness plan R12 and R14, RE: modding-docs coop-v2/robustness/RE-Q2-Q4.md
// Q2). Every contents notice goes through one notifier, 0x1353a0(SC, list, p3, p4), called from 39 places: 33 small wrappers (the
// posters) and 6 inline ones. Each writes its payload into the notice block (kind u32 at SC+0x11aae0, its fields beside it), calls the
// notifier with the kind's trigger list, and clears the block. The 39 call sites, by the notifier's return address in the poster, are
// the rows of pkp_coop_posters.inc: nothing else writes the block (RE Q2: a scan of every function that touches SC+0x11a000..).
//
// Since slice R14 every process takes its own player's notices in its own scheduler, and the records they queue run under the
// record claims (pkp_coop_claims.h). A row says how: claimed (the default), or per player (kLocal: the records act on the notifying
// process's own player, so they run on every process with no claim). The notifier's entry hook (pkp_coop_feed.cpp) checks each
// poster against its row (a poster in no row, or a known list that differs, is a refusal).
#pragma once
#include <cstddef>
#include <cstdint>

namespace nxrt::games::pkp::coop::posters {

enum Flag : uint8_t {
    kLocal = 1,   // per player: a record its notice queues runs on every process, with no claim (pkp_coop_claims.cpp)
};

struct Row {
    const char* name;     // "ended scene"
    uint64_t entry;       // the poster's entry (main offset)
    uint64_t ret;         // the return address of its notifier call
    uint8_t kind;         // the notice kind it writes
    uint8_t list;         // the trigger list's index (SC + kContentsLists + list * kContentsListSize; the notifier's x1); 0: not checked
    uint8_t flags;
    const char* why;      // what the row means for co-op
};

size_t count();
const Row& row(size_t i);
// The row of the poster whose notifier call returns at ret (a main offset); the row's index, or -1.
int by_ret(uint64_t ret);
uint64_t list_offset(const Row& r);   // SC + this
// A notice kind whose posters are per player (kLocal): its records act on the process's own player (a stage entry's warps).
bool local_kind(uint32_t kind);

}  // namespace nxrt::games::pkp::coop::posters

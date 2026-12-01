// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the notice posters' table (pkp_coop_posters.h). The rows are pkp_coop_posters.inc.
#include "core/pkp_coop_posters.h"

#include "core/pkp_layout.h"

namespace nxrt::games::pkp::coop::posters {

namespace {

#define ROW(name, entry, ret, kind, list, why) {name, entry, ret, kind, list, 0, why},
#define NOTE(name, entry, ret, kind, why) {name, entry, ret, kind, 0, 0, why},
#define LOCAL(name, entry, ret, kind, why) {name, entry, ret, kind, 0, kLocal, why},

const Row kRows[] = {
#include "core/pkp_coop_posters.inc"
};
#undef LOCAL
#undef NOTE
#undef ROW

constexpr size_t kRowCount = sizeof kRows / sizeof kRows[0];
static_assert(kRowCount == 39, "the notifier 0x1353a0 has 39 call sites (RE-Q2-Q4.md Q2)");

// The lists the checked rows name, by the offsets the RE read from the posters (SC +).
constexpr uint64_t list_at(uint8_t i) { return layout::kContentsLists + i * layout::kContentsListSize; }
static_assert(list_at(4) == layout::kContentsTalkedList && list_at(5) == 0x8d0e0 && list_at(7) == 0x954f0 && list_at(9) == 0x9d900 &&
                  list_at(14) == 0xb2328 && list_at(15) == 0xb6530 && list_at(16) == 0xba738 && list_at(19) == 0xc6d50 &&
                  list_at(20) == 0xcaf58 && list_at(26) == 0xe3b88 && list_at(27) == 0xe7d90 && list_at(30) == 0xf43a8 &&
                  list_at(31) == 0xf85b0,
              "the posters' trigger lists");

}  // namespace

size_t count() { return kRowCount; }

const Row& row(size_t i) { return kRows[i]; }

int by_ret(uint64_t ret) {
    for (size_t i = 0; i < kRowCount; ++i)
        if (kRows[i].ret == ret) return static_cast<int>(i);
    return -1;
}

uint64_t list_offset(const Row& r) { return list_at(r.list); }

bool local_kind(uint32_t kind) {
    for (const Row& r : kRows)
        if (r.kind == kind && (r.flags & kLocal)) return true;
    return false;
}

}  // namespace nxrt::games::pkp::coop::posters

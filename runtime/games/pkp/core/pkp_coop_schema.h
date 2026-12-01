// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's generated field table (pkp_coop_schema.inc) as one constexpr array, with the compile-time lookups the
// hand tables are checked against (robustness census C-119, A-150, A-244, A-255: the table is the one source of "which save fields are
// shared, where, with which bits, covered by which digest domain"). The hand tables that carry behaviour the table cannot (the group
// record's per-byte masks, the unlock lists' strings and learn calls, the digest domains' repairs) static_assert their geometry
// against it, so a field added to the table without a row there, or a row that drifts from the table, stops the build.
#pragma once
#include <cstddef>
#include <cstdint>

#include "core/pkp_layout.h"

namespace nxrt::games::pkp::coop::schema {

struct Row {
    const char* name;
    uint32_t tag;       // the field table's hash of the field's directory name
    uint64_t own;       // R + : the first element
    uint32_t size, count, stride;
    uint64_t mirror;    // R + : the visitor's copy's first element (0: none)
    uint32_t mask;      // 0: every bit; else byte j keeps (mask >> 8 * (j & 3)) & 0xff
    uint8_t domain;     // the digest domain that covers it (0: none)
};

inline constexpr Row kRows[] = {
#define PKP_FIELD(name, tag, own, size, count, stride, mirror, mask, domain) {name, tag, own, size, count, stride, mirror, mask, domain},
#include "core/pkp_coop_schema.inc"
#undef PKP_FIELD
};
inline constexpr size_t kRowCount = sizeof kRows / sizeof kRows[0];

// A row that maps exactly `bytes` bytes at `own` (one element, or a packed run) with that visitor copy (0: none).
constexpr bool has_block(uint64_t own, uint64_t bytes, uint64_t mirror) {
    for (const Row& r : kRows)
        if (r.own == own && r.mirror == mirror && uint64_t{r.count} * r.size == bytes && (r.count == 1 || r.stride == r.size)) return true;
    return false;
}

// A row of `count` elements of one byte, `stride` apart from `own`, whose shared bits include `bit`.
constexpr bool has_run(uint64_t own, uint32_t count, uint32_t stride, uint8_t bit) {
    for (const Row& r : kRows)
        if (r.own == own && r.size == 1 && r.count == count && (count == 1 || r.stride == stride) && (r.mask & 0xffu & bit)) return true;
    return false;
}

// The element count of the row at `own` (0: none).
constexpr uint32_t count_at(uint64_t own) {
    for (const Row& r : kRows)
        if (r.own == own) return r.count;
    return 0;
}
// The id bounds the table's counts give (census A-251): the one definitions in pkp_layout.h agree with the rows' element counts.
static_assert(count_at(0x6cfdf6) == layout::kRecipeMax, "m_recipeHistory: recipe ids 1..kRecipeMax");
static_assert(count_at(0x6d7df7) == layout::kTipMax, "m_tutorialHistory: tip ids 1..kTipMax");
static_assert(count_at(0x6f89b0) == layout::kHabitatMax, "m_habitatHistory: habitat ids 1..kHabitatMax");
static_assert(count_at(0x6fa1a5) == layout::kDexMax, "m_creatureDexHistory: dex numbers 1..kDexMax");

}  // namespace nxrt::games::pkp::coop::schema

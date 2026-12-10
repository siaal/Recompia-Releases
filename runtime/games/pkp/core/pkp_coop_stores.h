// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's authority-owned stores, one reader each (read only). The flight recorder hashes them as digest
// categories 65.. (table order) and diffs them to catch a member's write outside the sync path. Each reader returns (key, value) for
// every key whose value is not 0, keys ascending (absent = 0); values hold shared bits only.
//
//   QuestState       key: quest id 1..1000. value: low byte of its state word (save root + layout::quest_word(id)); the word's 0x100
//                    (this process's catch-up flag) is left out. From pkp_coop_trace.cpp / pkp_coop_story.cpp state_at.
//   ContentProgress  key: the claims key, content id << 48 | index in the entry's sorted records << 32 | record id (pkp_coop_claims.h
//                    detail::key_of), records of loaded active entries. value: bits 0..7 progress +0xc (0 idle, 1 queued/running,
//                    2 spent); bits 8..9 progress +0xe bits 0 (edge done) and 1 (the "ran" bit); bit 16 record +0x2c bit 0 (done).
//                    Left out: the queued bit, run pc, runs count. From pkp_coop_claims.cpp spend(), pkp_coop_reconcile.cpp.
//   BuildSlot        key: build record slot 0..15, active ones. value: bits 0..7 record +0x18 (SetBuildState's mirror), bits 8..15
//                    the building's +0x51 state, bits 16..23 its +0x57 step (0xff each with no placed object here), bit 24 set.
//                    Left out: record +0x20 (worker IsMine), timers. From pkp_coop_builddone.cpp, buildstart, census.
//
// Game thread only (BuildSlot calls the placed-object lookup 0x7716c0 with c).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::stores {

enum class Store : uint8_t { QuestState, ContentProgress, BuildSlot };

struct Entry {
    uint64_t key;
    uint32_t value;
};

constexpr uint8_t kFirstCategory = 65;

size_t count();
const char* name(Store s);
constexpr uint8_t category(Store s) { return static_cast<uint8_t>(kFirstCategory + static_cast<uint8_t>(s)); }
// The store's entries into out (cleared first), keys ascending; false (out empty) when not readable now.
bool read(::Ctx* c, Store s, std::vector<Entry>& out);

}  // namespace nxrt::games::pkp::coop::stores

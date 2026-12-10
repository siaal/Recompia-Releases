// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's authority-owned store readers (pkp_coop_stores.h).
#include "core/pkp_coop_stores.h"

#include <algorithm>

#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

namespace nxrt::games::pkp::coop::stores {

namespace {

constexpr uint32_t kSortedMax = 600;   // an entry's sorted records (0x131da0 loads 600 nodes at most)
constexpr uint64_t kProgBytes = layout::kContentsProgFlags + 1;
constexpr uint8_t kProgDoneBit = 0x1;  // progress +0xe bit 0: an edge record is done
constexpr uint32_t kNoObject = 0xff;
constexpr uint32_t kBuildActive = 1u << 24;

bool quest_states(std::vector<Entry>& out) {
    const uint64_t r = guest::deref(base() + layout::kSaveRoot);
    if (!r || !guest::ok(r + layout::kQuestWords, layout::kQuestWordsEnd - layout::kQuestWords)) return false;
    for (uint32_t id = 1; id <= layout::kQuestWordCount; ++id)
        if (const uint8_t v = static_cast<uint8_t>(guest::rd<uint16_t>(r + layout::quest_word(id)))) out.push_back({id, v});
    return true;
}

uint32_t record_value(uint64_t rec) {
    uint32_t v = (guest::rd<uint16_t>(rec + layout::kContentsRecState) & layout::kContentsRecDoneBit) ? 1u << 16 : 0;
    const uint64_t prog = guest::rd<uint64_t>(rec + layout::kContentsRecProgress);
    if (prog && guest::ok(prog, kProgBytes)) {
        v |= guest::rd<uint8_t>(prog + layout::kContentsProgState);
        v |= static_cast<uint32_t>(guest::rd<uint8_t>(prog + layout::kContentsProgFlags) & (kProgDoneBit | layout::kContentsProgRanBit)) << 8;
    }
    return v;
}

bool content_progress(std::vector<Entry>& out) {
    const uint64_t sc = contentslists::scheduler(base());
    if (!sc || !guest::ok(sc + layout::kContentsActive, 4)) return false;
    const uint32_t active = std::min<uint32_t>(guest::rd<uint32_t>(sc + layout::kContentsActive), layout::kContentsEntryCount);
    const uint64_t first = sc + layout::kContentsEntries;
    for (uint32_t k = 0; k < active; ++k) {
        const uint64_t entry = guest::deref(sc + layout::kContentsActiveList + 8ull * k);
        if (entry < first || (entry - first) % layout::kContentsEntrySize ||
            (entry - first) / layout::kContentsEntrySize >= layout::kContentsEntryCount || !guest::ok(entry, layout::kContentsEntryRecs + 8))
            continue;
        const uint32_t status = guest::rd<uint32_t>(entry + layout::kContentsEntryStatus);
        if (status < layout::kContentsEntryLoaded || status >= layout::kContentsEntryAlive) continue;
        const uint64_t content = guest::rd<uint16_t>(entry + layout::kContentsEntryId);
        const uint32_t n = guest::rd<uint32_t>(entry + layout::kContentsEntryRecCount);
        if (n > kSortedMax || !guest::ok(entry + layout::kContentsEntryRecs, 8ull * n)) continue;
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t rec = guest::rd<uint64_t>(entry + layout::kContentsEntryRecs + 8ull * i);
            if (!guest::ok(rec, layout::kContentsPoolRecSize)) continue;
            if (const uint32_t v = record_value(rec))
                out.push_back({content << 48 | uint64_t{i} << 32 | guest::rd<uint32_t>(rec + layout::kContentsRecId), v});
        }
    }
    return true;
}

bool build_slots(::Ctx* c, std::vector<Entry>& out) {
    if (!c) return false;
    const uint64_t data = guest::deref(guest::deref(base() + layout::kCharaStatusRoot));
    if (!data || !guest::ok(data + layout::kBuildRecords, layout::kBuildRecordCount * layout::kBuildRecordSize)) return false;
    for (uint32_t slot = 0; slot < layout::kBuildRecordCount; ++slot) {
        const uint64_t rec = data + layout::kBuildRecords + slot * layout::kBuildRecordSize;
        if (!(guest::rd<uint8_t>(rec + layout::kBuildRecordActive) & 1)) continue;
        const uint64_t obj = guest::call(c, base() + layout::kPlacedObjectByKey, rec);
        const bool placed = guest::ok(obj, layout::kBuildSlot + 1);
        const uint32_t state = placed ? guest::rd<uint8_t>(obj + layout::kBuildState) : kNoObject;
        const uint32_t step = placed ? guest::rd<uint8_t>(obj + layout::kBuildStep) : kNoObject;
        out.push_back({slot, kBuildActive | step << 16 | state << 8 | guest::rd<uint8_t>(rec + layout::kBuildRecordState)});
    }
    return true;
}

constexpr const char* kNames[] = {"quest states", "content progress", "build slots"};
constexpr size_t kCount = sizeof kNames / sizeof kNames[0];
static_assert(static_cast<size_t>(Store::BuildSlot) + 1 == kCount, "kNames lists every Store in its enum order");
static_assert(kFirstCategory + kCount - 1 <= 79, "the flight recorder's store categories are 65..79");

}  // namespace

size_t count() { return kCount; }

const char* name(Store s) {
    const size_t i = static_cast<size_t>(s);
    return i < kCount ? kNames[i] : "none";
}

bool read(::Ctx* c, Store s, std::vector<Entry>& out) {
    out.clear();
    bool ok = false;
    switch (s) {
    case Store::QuestState: ok = quest_states(out); break;
    case Store::ContentProgress: ok = content_progress(out); break;
    case Store::BuildSlot: ok = build_slots(c, out); break;
    }
    if (!ok) {
        out.clear();
        return false;
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });
    return true;
}

}  // namespace nxrt::games::pkp::coop::stores

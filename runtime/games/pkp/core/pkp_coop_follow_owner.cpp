// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's escort owners (pkp_coop_follow_internal.h, follow::owner): the story step that owns an escort, and the
// owners between sessions. RE: modding-docs coop-v2/robustness/RE-Q7-Q9.md Q7, coop-v2/TANGROWTH-FOLLOW-RE.md section 6.
//
// An escort is owned by the story step whose start made it: the content record that ran the start (contents command 0xdac mode 3)
// and that content's quest. A quest row holds its content id (u16 +0x58, read by 0x11a920(quest id)); a quest's completion (state 3)
// arms its content and its close (state 4) cancels it, so no release record of that content can still come once the quest is at 4.
// The map content -> quest is read from the game's own table once per session (every quest id 1..1000 whose stage is not 0: rows
// with stage 0 are never listed); no table of ours. Contents 1..29 have no quest (content 2, #7100, starts and releases the
// professor in several records): their escorts have no quest to ask, so only a release, the leader's word or a session end ends them.
// The check reads the quest's state, never "its content is listed": contents are bound to a stage, so an escort that crossed to
// another area has its quest still at 3 while its content is not in that area's scheduler.
//
// Between sessions the owners live in the group-state file (pkp_coop_groupfile.cpp, its escort part): per creature save index the
// data id, the leader's slot when saved and the owner. A marked creature found with no entry there is a legacy mark (owner none).
// The table survives play outside a session (the file is written at every save point, also alone): a solo story release forgets its
// entry (pkp_coop_follow_leave.cpp on_story_leave).
//   image: u8 count n, then n times u16 save index, u16 data id, u8 leader slot, u16 owner content, u16 owner quest.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_follow_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <array>
#include <map>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::follow::owner {

namespace {

constexpr uint64_t kContentOf = 0x11a920;   // (quest id) -> u16 the quest row's content id (+0x58), 0 out of range
constexpr uint32_t kQuestMax = layout::kQuestWordCount;
constexpr uint16_t kContentMax = 1201;      // the content ids 0x132758 maps to a file (1..1201)
constexpr size_t kSavedMost = 64;           // owners kept between sessions (the record holds 16 at most at a time)

struct Table {
    bool learnt = false;
    std::array<uint16_t, kContentMax + 1> quest_of{};   // content id -> its live quest (0: none)
};
struct Store {
    bool loaded = false;   // the group-state file's part was read (once per run)
    std::map<uint16_t, Saved> by_index;
};
Table& table() {
    static Table t;
    return t;
}
Store& store() {
    static Store s;
    return s;
}

void load() {
    Store& s = store();
    if (s.loaded) return;
    s.loaded = true;
    std::vector<uint8_t> image;
    if (!groupfile::escorts(&image)) return;
    wire::Reader r(image.data(), image.size());
    const uint8_t n = r.u8();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        const uint16_t index = r.u16();
        Saved v;
        v.data = r.u16();
        v.slot = r.u8();
        v.owner.content = r.u16();
        v.owner.quest = r.u16();
        if (r.ok() && index) s.by_index[index] = v;
    }
    if (!r.ok()) {
        s.by_index.clear();
        NXLOG_W(kTag, "Co-op follow: the group-state file's escort part is cut short; no owner is taken from it");
        return;
    }
    std::string line;
    for (const auto& [index, v] : s.by_index)
        line += journal::fmt(" [save index %u: character %u, player %u, owner %s]", index, v.data, v.slot, text(v.owner).c_str());
    NXLOG_I(kTag, "Co-op follow: escort owners from the group-state file (%zu):%s", s.by_index.size(), line.empty() ? " none" : line.c_str());
}

}  // namespace

void learn(::Ctx* c) {
    Table& t = table();
    if (t.learnt || !c) return;
    std::array<uint16_t, kContentMax + 1> map{};
    size_t quests = 0, shared = 0;
    for (uint32_t id = 1; id <= kQuestMax; ++id) {
        const uint16_t content = static_cast<uint16_t>(guest::call(c, base() + kContentOf, id));
        if (!content || content > kContentMax) continue;
        if (!(guest::call(c, base() + layout::kQuestStage, id) & 0xff)) continue;   // a zone row that is never listed
        ++quests;
        if (map[content]) {   // RE-Q7-Q9 7.1 found none; the first quest is kept, the line says which
            ++shared;
            NXLOG_W(kTag, "Co-op follow: content %u is the content of quest %u and of quest %u; an escort it starts is owned by quest %u",
                    content, map[content], id, map[content]);
            continue;
        }
        map[content] = static_cast<uint16_t>(id);
    }
    if (!quests) return;   // the quest table is not there yet: asked again at the next start or look
    t.quest_of = map;
    t.learnt = true;
    NXLOG_I(kTag, "Co-op follow: the escort owners' map: %zu quests name their content (%zu shared)", quests, shared);
}

Owner of_content(uint16_t content) {
    Owner o;
    o.content = content;
    o.quest = content <= kContentMax ? table().quest_of[content] : 0;
    return o;
}

Owner running() {
    actor::Record run;
    if (!actor::running(&run) || !run.content) return Owner{};
    return of_content(run.content);
}

lease::Live live(const Owner& o, int* state) {
    if (state) *state = -1;
    if (!o.quest) return lease::Live::Unknown;
    const int q = story::quest_state(o.quest);
    if (state) *state = q;
    if (q == 3) return lease::Live::Yes;
    // 4: the close cancelled the content (0x11c3a0 -> 0x11ca60), none of its records runs again. 1 / 2 (a quest reset, an older
    // save, or a member's start the authority's story has not caught up with): not proof either way, so Unknown.
    if (q >= 4) return lease::Live::No;
    return lease::Live::Unknown;
}

std::string text(const Owner& o) {
    if (!o.content) return "none (a save mark only)";
    if (!o.quest) return journal::fmt("content %u (no quest)", o.content);
    int state = -1;
    live(o, &state);
    return journal::fmt("content %u (quest %u, state %d)", o.content, o.quest, state);
}

void put(uint16_t index, const Saved& v) {
    if (!index) return;
    load();
    Store& s = store();
    auto it = s.by_index.find(index);
    if (it != s.by_index.end()) {
        it->second = v;
        return;
    }
    if (s.by_index.size() >= kSavedMost) {
        NXLOG_W(kTag, "Co-op follow: %zu escort owners are kept already; save index %u (character %u) is not kept for the next session",
                s.by_index.size(), index, v.data);
        return;
    }
    s.by_index[index] = v;
}

bool saved(uint16_t index, Saved* out) {
    load();
    const Store& s = store();
    const auto it = s.by_index.find(index);
    if (!index || it == s.by_index.end()) return false;
    *out = it->second;
    return true;
}

void forget(uint16_t index) {
    load();
    store().by_index.erase(index);
}

}  // namespace nxrt::games::pkp::coop::follow::owner

namespace nxrt::games::pkp::coop::follow {

bool owners_image(std::vector<uint8_t>* out) {
    owner::load();
    const auto& by_index = owner::store().by_index;
    wire::Writer w(0);
    w.u8(static_cast<uint8_t>(by_index.size()));
    for (const auto& [index, v] : by_index) w.u16(index).u16(v.data).u8(v.slot).u16(v.owner.content).u16(v.owner.quest);
    *out = w.take();
    out->erase(out->begin(), out->begin() + wire::kHeader);   // the file holds the body alone
    return true;
}

}  // namespace nxrt::games::pkp::coop::follow

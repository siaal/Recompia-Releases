// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's building completion, made the host's "building completed" notice on the authority
// (pkp_coop_internal.h; RE: modding-docs coop-v2/sync-overhaul/RE-Q3-Q4-Q6-scenes.md Q3 and its verification, PLAN.md section 4).
//
// The game, 2.0.1a. A building's completion is state 0xc of its build state +0x51. On a non-visitor the two completers, building
// vt+0x6b8 = 0x863d48 (a script's command 0x4e, all three building classes) and vt+0x4b8 = 0x85ec8c (class 0x327d8d8 only), write
// it (SetBuildState vt+0x778(obj, 0xc, 0xff, 0)) and then raise the contents notice kind 23, 0x136308(SC, s8 type): kind 0x17 at
// SC+0x11aae0, the type at SC+0x11ab10, 0x1353a0(SC, SC+0xdb778, 0, 0), cleared. Its only two callers are those two; it has no
// visitor test, its callers do. The type is building vt+0x5a8 (class 0x327e248: +0x5a, 0x327d8d8: +0x5b, 0x327cf68: vt+0x260 then
// 0x788340), a building id 1..0x7f. On a member (a visitor) 0x863d48 writes state 0xb and sends SyncGimmickParam with 0xc, and
// 0x85ec8c writes 0xb and tail-calls vt+0x4f8 = 0x85d708 with 0xc. The host's handler 0x54d7e4 finds the object (0x766780) and calls
// vt+0x428 = 0x862ee0(obj, 0xc, force 0, the member's index): there, on the host (IsHost 0xa40bc), state 0xc and a sender other than
// this process's index (0x25a480) reach 0x863148 (the type vt+0x5a8, sign-extended into x28; its building row's byte +0x40 == 7:
// vt+0x6c0) and then, as 0xc >= any +0x51, the commit SetBuildState(obj, 0xc, sender, 0) at 0x86322c. Nothing there raises kind
// 23, so a content record waiting on "building n completed" never ran for a member's completion: the story stopped at a building
// the member finished (content 1021 record 3: `AND{ record 4 ran, 0x5eb(78) } -> 2000 scene 2230`, the scene quest 821 closes on).
//   0x86322c (midhook, buildstart's commit site too; pkp_coop.cpp dispatches here first): on the authority in a session, every
//   commit with a sender (w2 != 0xff) is journalled; one of state 0xc over a build not yet at 0xc is queued with the type x28
//   holds there (no guest call at the hook, no object read later). The frame tick drops one this process sent itself (x28 is the
//   type only on the other-sender path) and posts the game's own 0x136308(SC, type) at the feed's safe moment (no talk of this
//   player, can walk, no stage change): 0x1353a0 drops a notice silently when its own gate is closed. A wait ends at the stage
//   change, with a refusal line. List SC+0xdb778's record count (+0x24) is read before and after the post (a one-shot record that
//   ran is unlinked); most completions have no record waiting, so the counts are shown, not judged.
// Saves where the notice was lost already (the stuck chain): on the authority, once per area entry (the edge of
// session::area_settled), in the quest's own stage (0x11ac38): the quest at 3, its scene not played, the building's history bit set
// (unlocks::building_built; a filter only, as the unlocks share copies members' bits) and this world's building looked up the way
// condition 0xb81 = 0x129b40 does: each active build record (layout::kBuildRecords, +6 bit 0) finds its object with 0x7716c0 (the
// record's first 6 bytes are the key; 0x750860 only repacks them), the object's type vt+0x5a8 and its state +0x51. 0x129b40 itself
// is not called: a condition evaluator writes back into its tree (RE-Q5 14.1). A building of that type in states 7..0xb (0xb81's
// 7..9, and the two before 0xc): it stands unfinished here, nothing (what a finished building's record holds later is not read,
// so the states past 0xc do not block). Then the kind 23 list SC+0xdb778 is walked for the waiting record of its content, and the polled
// list SC+0x786b8 (script ids < 6000) for the record before it (layout's contents lists; an entry is alive while its u32 +8 < 3):
//   not armed here: a line, and the next entry checks again;
//   armed, the record before it spent (a spent one-shot record is unlinked; that record is 0xb81 itself, so the building reached
//   7..9 in this world): the notice is posted;
//   armed, the record before it still listed (it cannot run any more) and a building of that type at 0xc stands here: the scene
//   is asked for with the contents' own scene retry (pkp_coop_contents.cpp, the record's own command 2000);
//   armed, still listed and no finished building here: a waiting line.
// Nothing is persisted: the row stops holding once the scene played or the quest moved on.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::builddone {

namespace {

constexpr uint32_t kWalkMax = 4096;
constexpr uint8_t kDone = 0xc, kNoSender = 0xff, kTypeMax = 0x7f;
constexpr int kInWorkFirst = 7;   // build states kInWorkFirst..kDone - 1: under construction (0xb81 tests 7..9)
constexpr int kNone = -1;   // building_state: no active build record holds a building of that type
constexpr size_t kQueue = 16;

// A stuck chain: the quest at 3 waits on its scene, which the record wait_record of content plays on "building completed", after
// before_record ran.
struct Stuck {
    uint32_t quest;
    uint16_t scene;
    uint8_t building;
    uint16_t content;
    uint32_t wait_record, before_record;
};
constexpr Stuck kStuck[] = {
    // Content 1021 (#7734), quest 821: record 3 `AND{ 1(record 4), 0x5eb(78) } -> 2000 scene 2230`; record 4 is script id 2000.
    {821, 2230, 78, 1021, 3, 4},
};

struct Done {
    int8_t type;
    uint8_t from, stage;
    double at;
};
struct State {
    std::vector<Done> commits;     // seen at the commit site, the sender not checked yet
    std::vector<Done> waiting;     // a member's, waiting for a safe moment
    bool settled = false;          // session::area_settled at the last frame
    bool due = false;              // this area entry's stuck-chain check has not run yet
    uint8_t due_stage = 0;
};
State& st() {
    static State s;
    return s;
}

bool authority() { return link::in_session() && link::is_authority(); }

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

uint64_t scheduler() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm + layout::kContentsScheduler, 8) ? guest::rd<uint64_t>(gm + layout::kContentsScheduler) : 0;
}

uint32_t record_count(uint64_t sc) {
    const uint64_t at = sc + layout::kBuildListDone + layout::kContentsListCount;
    return guest::ok(at, 4) ? guest::rd<uint32_t>(at) : 0;
}

// Why this is not the moment to post a notice (the feed's safe moment), or nullptr when it is.
const char* busy(bool in_game) {
    if (talk::talking()) return "this player's own talk";
    if (travel::moving()) return "a stage change";
    return session::walk_block(in_game);
}

// The game's own "building completed" notice; the kind 23 list's record count before (a) and after (b).
void notify(::Ctx* c, uint64_t sc, int8_t type, uint32_t& a, uint32_t& b) {
    a = record_count(sc);
    guest::call(c, base() + layout::kBuildDoneNotice, sc, static_cast<uint64_t>(static_cast<uint8_t>(type)));
    b = record_count(sc);
}

// The record id of content in list sc + list, among the alive entries.
bool listed(uint64_t sc, uint64_t list, uint16_t content, uint32_t record) {
    const uint64_t l = sc + list;
    if (!guest::ok(l, layout::kContentsListCount + 4)) return false;
    const uint32_t n = guest::rd<uint32_t>(l + layout::kContentsListCount);
    uint64_t node = guest::rd<uint64_t>(l + layout::kContentsListFirst);
    for (uint32_t i = 0; i < n && i < kWalkMax && node && node != l; ++i) {
        if (!guest::ok(node, layout::kContentsNodeNext + 8)) return false;
        const uint64_t rec = guest::rd<uint64_t>(node);
        node = guest::rd<uint64_t>(node + layout::kContentsNodeNext);
        if (!guest::ok(rec, layout::kContentsRecId + 4)) continue;
        const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
        if (index >= layout::kContentsEntryCount) continue;
        const uint64_t entry = sc + layout::kContentsEntries + index * layout::kContentsEntrySize;
        if (!guest::ok(entry, layout::kContentsEntryStatus + 4) ||
            guest::rd<uint32_t>(entry + layout::kContentsEntryStatus) >= layout::kContentsEntryAlive)
            continue;
        if (guest::rd<uint16_t>(entry + layout::kContentsEntryId) == content &&
            guest::rd<uint32_t>(rec + layout::kContentsRecId) == record)
            return true;
    }
    return false;
}

bool scene_played(uint64_t root, uint16_t scene) {
    const uint64_t at = root + layout::kPlayedScenes + (scene >> 3);
    return !guest::ok(at, 1) || (guest::rd<uint8_t>(at) & (1u << (scene & 7)));
}

uint8_t quest_state(uint64_t root, uint32_t quest) {
    const uint64_t at = root + layout::quest_word(quest);
    return guest::ok(at, 2) ? static_cast<uint8_t>(guest::rd<uint16_t>(at)) : 0;
}

// The build state +0x51 of this world's building of that type, found as 0x129b40 finds it: kDone when one is finished, else an
// unfinished one's (kInWorkFirst..kDone - 1), else any one's, else kNone.
int building_state(::Ctx* c, uint8_t building) {
    const uint64_t data = guest::deref(guest::deref(base() + layout::kCharaStatusRoot));
    if (!data || !guest::ok(data + layout::kBuildRecords, layout::kBuildRecordCount * layout::kBuildRecordSize)) return kNone;
    int found = kNone;
    for (uint32_t slot = 0; slot < layout::kBuildRecordCount; ++slot) {
        const uint64_t rec = data + layout::kBuildRecords + slot * layout::kBuildRecordSize;
        if (!(guest::rd<uint8_t>(rec + layout::kBuildRecordActive) & 1)) continue;
        const uint64_t obj = guest::call(c, base() + layout::kPlacedObjectByKey, rec);
        if (!guest::ok(obj, layout::kBuildSlot + 1)) continue;
        const uint64_t vt = guest::rd<uint64_t>(obj);
        if (!guest::ok(vt + layout::kBuildTypeSlot, 8)) continue;
        const uint64_t fn = guest::rd<uint64_t>(vt + layout::kBuildTypeSlot);
        if (!fn || static_cast<uint8_t>(guest::call(c, fn, obj)) != building) continue;
        const int state = guest::rd<int8_t>(obj + layout::kBuildState);
        if (state == kDone) return state;
        if (found == kNone || (state >= kInWorkFirst && state < kDone)) found = state;
    }
    return found;
}

// The commits of the last frame: a member's are queued for the notice.
void resolve(::Ctx* c) {
    State& s = st();
    if (s.commits.empty()) return;
    const uint8_t own = static_cast<uint8_t>(guest::call(c, base() + layout::kOwnIndexOf, 0));
    for (const Done& d : s.commits) {
        if (d.from == own) continue;   // this process's own: the game's own completer raises the notice
        journal::Rec r(journal::Area::Sync, "build done");
        r.in("m%u type %d", static_cast<unsigned>(d.from), d.type);
        if (d.type < 1 || d.type > kTypeMax) {
            r.refused("not a building id: no notice");
            continue;
        }
        if (s.waiting.size() >= kQueue) {
            r.refused("the queue of completed notices is full (%zu)", kQueue);
            continue;
        }
        s.waiting.push_back(d);
        r.out("queued the completed notice");
    }
    s.commits.clear();
}

// The queued notices: dropped at a stage change, posted one a frame at a safe moment (a move under way only holds them).
void post(::Ctx* c, bool in_game, uint8_t here) {
    State& s = st();
    for (size_t i = 0; i < s.waiting.size();) {
        const Done& d = s.waiting[i];
        if (d.stage == here) {
            ++i;
            continue;
        }
        journal::Rec(journal::Area::Sync, "build notice")
            .refused("type %d: the stage changed before a safe moment", d.type);
        s.waiting.erase(s.waiting.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (s.waiting.empty() || busy(in_game)) return;
    const uint64_t sc = scheduler();
    if (!sc) return;
    const Done d = s.waiting.front();
    s.waiting.erase(s.waiting.begin());
    uint32_t a = 0, b = 0;
    notify(c, sc, d.type, a, b);
    journal::Rec r(journal::Area::Sync, "build notice");
    r.in("type %d from m%u waited %.1f s", d.type, static_cast<unsigned>(d.from), qpc::seconds() - d.at);
    r.out("posted 0x136308; kind 23 list: %u -> %u records", a, b);
}

// The stuck chains, once per area entry at a safe moment.
void repair(::Ctx* c, bool in_game, uint8_t here) {
    State& s = st();
    const bool settled = session::area_settled(in_game);
    if (settled && !s.settled) {
        s.due = true;
        s.due_stage = here;
    }
    s.settled = settled;
    if (s.due && (!settled || here != s.due_stage)) s.due = false;   // the next entry checks again
    if (!s.due || !s.waiting.empty() || busy(in_game)) return;
    const uint64_t root = save_root(), sc = scheduler();
    if (!root || !sc) return;
    s.due = false;
    for (const Stuck& k : kStuck) {
        if ((guest::call(c, base() + layout::kQuestStage, k.quest) & 0xff) != here) continue;
        if (quest_state(root, k.quest) != 3 || scene_played(root, k.scene) || !unlocks::building_built(k.building)) continue;
        const int built = building_state(c, k.building);
        if (built >= kInWorkFirst && built < kDone) continue;   // it stands unfinished in this world
        const bool armed = listed(sc, layout::kBuildListDone, k.content, k.wait_record);
        const bool spent = armed && !listed(sc, layout::kContentsPolled, k.content, k.before_record);
        journal::Rec r(journal::Area::Sync, "stuck build");
        r.in("quest %u=3 scene %u unplayed building %u built (state %d here, -1 none); record %u armed=%d record %u spent=%d",
             k.quest, static_cast<unsigned>(k.scene), static_cast<unsigned>(k.building), built, k.wait_record, armed ? 1 : 0,
             k.before_record, spent ? 1 : 0);
        if (!armed) {
            r.out("waiting: content %u not armed here", static_cast<unsigned>(k.content));
        } else if (spent) {
            uint32_t a = 0, b = 0;
            notify(c, sc, static_cast<int8_t>(k.building), a, b);
            r.out("posted");
            r.note("kind 23 list: %u -> %u records", a, b);
            if (a > 0) r.expect("a record ran").ok(b < a);
        } else if (built == kDone) {
            contents::ask_scene(c, k.scene, "was lost in this save (its record waits on a record that can no longer run)");
            r.out("queued the scene");
        } else {
            r.out("waiting: record %u never ran here and no finished building %u stands here", k.before_record,
                  static_cast<unsigned>(k.building));
        }
    }
}

}  // namespace

int on_commit(::Ctx* c) {
    if (!authority()) return 0;
    const uint8_t from = static_cast<uint8_t>(c->x[2]);
    const uint64_t obj = c->x[0];
    if (from == kNoSender || !guest::ok(obj, layout::kBuildSlot + 1)) return 0;
    const uint8_t state = static_cast<uint8_t>(c->x[1]);
    const int8_t before = guest::rd<int8_t>(obj + layout::kBuildState);
    journal::Rec(journal::Area::Sync, "build commit")
        .in("m%u slot %u state %d -> %u", static_cast<unsigned>(from),
            static_cast<unsigned>(guest::rd<uint8_t>(obj + layout::kBuildSlot)), before, static_cast<unsigned>(state));
    State& s = st();
    if (state == kDone && before != static_cast<int8_t>(kDone) && s.commits.size() < kQueue)
        s.commits.push_back(Done{static_cast<int8_t>(c->x[28]), from, session::area_stage(), qpc::seconds()});
    return 0;   // the game's own commit runs
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c) return;
    if (!authority()) {
        s = State{};
        return;
    }
    const uint8_t here = session::area_stage();
    resolve(c);
    post(c, in_game, here);
    repair(c, in_game, here);
}

void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::builddone

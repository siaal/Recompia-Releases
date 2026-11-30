// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's creature events (pkp_coop_internal.h): what a member's player did to a creature, made again on the
// authority, so the group's world and story react to it once, on the authority. RE: modding-docs coop-v2/quests/QUEST-START-RE.md
// (sections 2, 4, 5a), coop-v2/P0-RE.md (talk start), coop-v2/role-census/verify/v0.md, coop-v2/role-census/build/talk-events.md.
//
// The contents scheduler SC = GM+0xd8 runs the contents scripts (the story's per-character behaviour). A notifier writes the event
// into SC's notification block (u32 kind at SC+0x11aae0, its payload SC+0x11aaa0..), calls 0x1353a0(SC, the kind's list, p3, p4),
// which evaluates that list's records now (an event condition is true only inside that call), and clears the block. A quest whose
// condition is the contents (type 0x15) is stepped by the authority's own pump (pkp_coop_quests.cpp), so the authority's SC is the
// one whose records count for the group; what they do reaches every member through the story's sharing.
//
// Kind 1, "talked to": 0x1355ec(SC, &u16 actor id). Its only caller is the A press 0x31347c, right after the talk start 0x3180e0
// claimed the talk (0x314058 `tbz w0` skips it otherwise). It posts only when 0x286de4(&id) (a resident whose idx +0x39f2 is not in
// the special range 0x400..0x415), not GM+0x90 bit 2 (a Link Play visitor: every co-op member), not on Cloud Island (0x77ecb0:
// GM+0x18 == 0x11), and the data id 0x27d848(&id) is 1..0x3ff; it then writes the data id at SC+0x11aaa0, the kind at +0x11aae0
// and calls 0x1353a0(SC, SC+0x88ed8, 1, 0). So a member's talk never reached any scheduler: content records waiting on "talked to
// X" (quest starts and steps) never ran for it. Nothing else forwards the event (the talk-end record carries the item and request steps of
// 0x46e308, not kind 1), so it reaches the authority once, from here.
//   0x1355ec (entry hook), on a member in the session (quests::member_rules()): when the game's own tests other than the visitor bit
//   pass (0x286de4 called, the stage compared, 0x27d848 called), the event (this stage, the data id) becomes an intent for the
//   authority (pkp_coop_intents.cpp: sent once this player's talk has ended, so a scene the record queues on the authority is not
//   refused for the creature; it waits for its area and for the authority's scheduler to take a notice, and is retired by its rules). The game's own code runs on
//   and returns at its visitor test, as before. On the authority the game's own 0x1355ec runs with its copy of that character:
//   0x28cc60(player manager, data id), the first live resident of that data id
//   outside the special idx range (the same rule 0x286de4 applies), and its u16 actor id at actor +0x27fe (0x597820 passes that
//   address to the triad notifier 0x136548 as &actor id). The scheduler keys on the data id alone, so which of two residents of one
//   data id is found does not change the event. No such character here: the intent's NoTarget. The records the post queues are
//   the member's (behalf::begin), so a scene one of them asks for can go to that member (pkp_coop_scenes_route.cpp).
//
// Kind 29, "fed": a field feed, the player holding food and using it on a creature. That is held-item command kind 9 (vtable
// 0x325a5f8, bound by the command constructor 0x588d20), whose execute slot 3 0x597820(cmd, action component, &start params) the
// action step 0x584ae0 calls at 0x5853cc. It acts only for a local player (player vt+0x1e0 at 0x597854), so the authority never
// runs it for a member's player. Its params: [0] the creature's data id, [count > 1 ? 1 : 0] the bag slot, [count > 2 ? 2 : 0] held
// in w24 (callee-saved) as the flag 0x333be0 gets (w2 = w24 > 0). It walks the player manager's PM+0x4550 list of that data id with
// 0x28cc60's rules, looks the slot's item up in the item table (manager +0x638, or +0 below 200 tables; record [row + 8], or the
// default record [GOT 0x3483c58]), and when the record's byte +0x3a is 7 (food) calls 0x333be0(0x276540(creature), item, flag, 0, 0):
// the creature eats. 0x333be0 drives the creature's world state: the AI state's handler (table [GOT 0x3484ee8][AIState byte +8],
// AIState R+0x7b26e8 + chara*0x1e0) vt+0x78(creature +0x2e0, item), the friend record's fed byte +0x176 and meter (0x3bc034), and
// the eating reaction 0x333fa0, whose 0x33503c reports request progress (unique 0x61c9f4 at 0x3353f8, general type 0x2d 0x62be5c
// at 0x335410, which returns on a visitor). On a member each of these lands in its own copy or own save (0x376c4 selects the host's
// records' copy R+0x14c2d28; 0x3bc034 returns before its store on a visitor; CharacterHostReplication does not carry AIState back;
// the unique record is the member's own CMNDAT), so the host's creature never ate: the player report "only the host can feed them;
// a teammate's creature eats, the story does not move on".
// Then 0x597820 takes the item out of the bag (0x2e8220) and calls 0x136548(SC, creature +0x27fe, item) (its only caller), the
// kind 29 notice, which returns on a visitor or on Cloud Island (0x136548..0x136598) and writes the data id at SC+0x11aad2, the item
// at +0x11aad0. No contents record ever waits on it (0x130cc4, the record's trigger mask, never sets bit 29: list SC+0xfc7b8 stays
// empty), so it is the feed's marker here, not the step itself.
//   0x136548 (entry hook), on a member in the session, called from 0x597820 (x30 = its return 0x597a6c): with the game's own tests
//   but the visitor bit (0x286de4, not Cloud Island, item 1..0x11f7, data id 1..0x3ff), the intent (stage, data id, the item with
//   the flag in bit 15) is made as kind 1's. The member's own feed has run already (its creature eats there).
//   On the authority: its creature of that data id (0x28cc60); the same item table test; for food the
//   game's own 0x333be0(0x276540(creature), item, flag, 0, 0), as 0x597820 makes it; then 0x136548 as 0x597820 calls it. Never
//   0x597820 itself: it would take the item out of the host's bag. The host's apply of a member's talk give (0x2197a0 at 0x21c440)
//   makes the same 0x333be0 call on the host, so a fed creature on the authority is the game's own design for a visitor's give.
// Kind 2, "event ended" (RE: modding-docs coop-v2/STORY-SKITS-RE.md section 4): an event's end posts kind 2 to list SC+0x8d0e0
// through three notifiers, each writing one payload field of the block at SC+0x11aae0 before 0x1353a0 and clearing it after:
// 0x1356b8(SC, scene 1..0xbb7) +0x12 (return 0x135700), 0x135720(SC, id 1..0x3e7) +0x14 (return 0x135768), 0x135788(SC, n 1..5)
// +0x16 (return 0x1357d0). They have no visitor test, but they run only on the process whose player played the event (the
// talker's runner 0x47e140), so a member's talk scene ended in its own scheduler alone: records waiting on "scene N ended"
// (condition 0x3fc: a story talk's follow-up, the professor's next talk, the habitat confirm's step) never ran on the authority, and
// the story talks they set (pkp_coop_skits.cpp) stayed the old ones for the whole group.
//   0x1353a0 (entry hook, the journal's site too), called from one of the three: on a member the intent (stage, the value, the field)
//   is made as kind 1's. The authority remembers each kind 2 posted in its scheduler (kRecent), and posts a member's with the game's
//   own notifier, unless at its first post the same one was posted there in the last kRecent seconds (an event every process played:
//   the authority's own end came first; the intent is then done).
// Kind 14, "object used" (RE: modding-docs coop-v2/TANGROWTH-SOFTLOCK-RE.md section A): a player's use of a gimmick or object posts
// it through two notifiers, each writing u16 b (the object kind) at SC+0x11aad4 and u16 a (its use category) at +0x11aad6 before
// 0x1353a0 and clearing the block after: 0x135d80(SC, a 1..0x1ff, b 1..0xfff) to list SC+0xb6530 (condition 0x51e, return 0x135ddc),
// and 0x135cf4(SC, a, b, mode 1..3) to list SC+0xb2328 with the mode at +0x11aad8 (condition 0x514, return 0x135d64). The use's
// poster 0x765b54 calls both (its answer is 0x135d80's); 0x74b3d0 calls 0x135cf4 alone with mode 3. Neither has a visitor test,
// but they run only on the presser's process, so a member's PC press reached its own idle scheduler alone: the story's records that
// wait on "the PC was used" (content 131 record 5, content 125 record 5: the professor's walk to the PC) never ran for it.
//   0x1353a0 (entry hook, as for kind 2), called from one of the two: on a member the intent (stage, b, a | mode << 12, mode 0
//   for 0x135d80) is made as kind 1's. On the authority it is posted with the same notifier. The authority's own notices are
//   never sent, so nothing comes back to it. Every 0x135d80 notice on the authority (its player's, or a member's posted there) is
//   also handed to the contents scenes (pkp_coop_contents.cpp), whose lost-scene rows include a press a lost record waited on.
// Kinds 2 and 14 are posted on the member's own process too, but no record of the member's takes them there: its content matcher
// 0x133020 is held (pkp_coop_memberhold.cpp), so the authority's copy is the only one that runs. What that record does to the
// acting player is the member's, not the host's: its scenes are routed (pkp_coop_scenes_route.cpp), its warps and push are left
// out on the authority (pkp_coop_behalf.cpp).
//   0x1350c0 (entry hook), on the authority, while one of its posts below runs, each record the notifier queues (from 0x13552c /
//   0x13559c) is counted: the intent's "a record ran" (the three "event ended" notifiers return their range test, not 0x1353a0's
//   result, so the return is not that signal). A post that queued none leaves the intent to its retire rules (pkp_coop_intents.cpp),
//   and it is posted again (again: the notice only, never a feed's eat, never the kRecent test).
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::feed {

namespace {

constexpr uint64_t kTalkedTo = 0x1355ec;    // (SC, &u16 actor id) -> 1 when a record was queued
constexpr uint64_t kFedNotice = 0x136548;   // (SC, &u16 actor id, u16 item) -> 1 when a record was queued
constexpr uint64_t kFedReturn = 0x597a6c;   // 0x136548's only call returns here (0x597820, held-item command kind 9's execute)
constexpr uint64_t kEat = 0x333be0;         // (creature object, item, w2 flag, w3, w4): the creature eats the item
constexpr uint64_t kCreatureObj = 0x276540; // (resident) -> its creature object (+0x3a50, or the GM+0xa0 list's entry), or 0
constexpr uint64_t kResident = 0x286de4;    // (&u16 actor id) -> a resident whose idx is outside 0x400..0x415
constexpr uint64_t kDataIdOf = 0x27d848;    // (&u16 actor id) -> u16 the character's data id
constexpr uint64_t kFirstOf = 0x28cc60;     // (player manager, data id) -> the first live resident of that data id, or 0
constexpr uint64_t kActorId = 0x27fe;       // resident actor + : u16 its actor id
constexpr uint64_t kItemDefault = 0x3483c58;   // GOT: the item table's default record (a row with no record of its own)
constexpr uint64_t kItemKind = 0x3a;        // item record + : u8 its kind; 7 = food (0x597988)
constexpr uint8_t kFood = 7;
constexpr uint16_t kDataIdMax = 0x3ff;      // the notifiers' own bound: 1..0x3ff
constexpr uint16_t kItemMax = 0x11f7;       // 0x136548's bound: 1..0x11f7
constexpr uint16_t kItemMask = 0x1fff;      // 0x597820's item: the bag entry +8 & 0x1fff
constexpr uint16_t kFedFlag = 0x8000;       // a feed intent's b: 0x333be0's w2 (the item takes the low 13 bits)
constexpr uint8_t kEndedKind = 2;           // the scheduler's kind for "event ended" (0x1356b8 / 0x135720 / 0x135788)
constexpr uint64_t kNotice = 0x11aae0;      // SC + : u32 the notice kind, then its payload fields
// The three "event ended" notifiers, by the field they write (an ended intent's b): their entry, the return of their 0x1353a0
// call, the payload field's offset in the notice block and its size, and the bound on the value (1..max).
struct Ender {
    uint64_t entry, ret, field;
    uint8_t size;
    uint16_t max;
    const char* name;
};
constexpr Ender kEnders[] = {
    {0x1356b8, 0x135700, 0x12, 2, 0xbb7, "scene"},
    {0x135720, 0x135768, 0x14, 2, 0x3e7, "id"},
    {0x135788, 0x1357d0, 0x16, 1, 5, "n"},
};
constexpr size_t kEnderCount = sizeof kEnders / sizeof kEnders[0];
// The two "object used" notifiers (kind 14): their entry, the return of their 0x1353a0 call, the list they pass to it.
constexpr uint8_t kUsedKind = 14;
constexpr uint64_t kUsedNotice = 0x135d80, kUsedNoticeRet = 0x135ddc;   // (SC, a, b), list layout::kContentsUsedList
constexpr uint64_t kUsedMode = 0x135cf4, kUsedModeRet = 0x135d64;         // (SC, a, b, mode), list layout::kContentsUsedModeList
constexpr uint64_t kUsedObject = 0x11aad4;   // SC + : u16 b, the object kind (1..0xfff)
constexpr uint64_t kUsedUse = 0x11aad6;      // SC + : u16 a, its use category (1..0x1ff)
constexpr uint64_t kUsedHow = 0x11aad8;      // SC + : u32 the mode (1..3; 0x135cf4 only)
constexpr uint16_t kObjectMax = 0xfff, kUseMax = 0x1ff;
constexpr uint8_t kModeMax = 3;
constexpr unsigned kModeShift = 12;          // a used intent's b: a | mode << 12 (mode 0: 0x135d80's notice)
constexpr double kRecent = 30.0;            // the authority: the same kind 2 posted there this recently makes a member's a repeat
constexpr size_t kPostedMax = 32;
constexpr uint64_t kQueuedFromA = 0x13552c, kQueuedFromB = 0x13559c;   // the notifier 0x1353a0's two returns from 0x1350c0

uint32_t use_of(uint32_t b) { return b & ((1u << kModeShift) - 1); }
uint32_t mode_of(uint32_t b) { return b >> kModeShift; }

// The authority: a kind 2 posted in its scheduler (its own or a member's), for the repeat test.
struct Posted {
    uint16_t arg, value;
    double at;
};

struct State {
    std::vector<Posted> posted;   // the authority's kind 2 posts of the last kRecent seconds
    bool posting = false;         // the authority, inside one of its posts: the records the notifier queues are counted
    uint32_t queued = 0;
};
State& st() {
    static State s;
    return s;
}

uint64_t game_state() { return guest::rd<uint64_t>(base() + layout::kGameState); }

// The notifiers' own tests but the visitor bit, on a member: 0x286de4, Cloud Island (0x77ecb0 only compares the stage), then the data
// id's range. The data id, or 0 when one fails.
uint16_t member_data_id(::Ctx* c, uint64_t id) {
    if (!guest::ok(id, 2)) return 0;
    if (!(guest::call(c, base() + kResident, id) & 1) || stage_here() == layout::kStageCloudIsland) return 0;
    const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, id));
    return static_cast<uint16_t>(data - 1) < kDataIdMax ? data : 0;
}

// The item's record is food (0x597820's test: record [row + 8], or the table's default record; byte +0x3a == 7).
bool is_food(::Ctx* c, uint16_t item) {
    const uint64_t row = tables::row_or_first(c, base(), layout::kItemTable, item);
    if (!row || !guest::ok(row + 8, 8)) return false;   // 0x597820 returns before the feed without a row
    uint64_t rec = guest::rd<uint64_t>(row + 8);
    if (!rec) rec = guest::rd<uint64_t>(base() + kItemDefault);
    return guest::ok(rec + kItemKind, 1) && guest::rd<uint8_t>(rec + kItemKind) == kFood;
}

// The authority: the same kind 2 was posted in its scheduler in the last kRecent seconds.
bool posted_recently(uint16_t arg, uint16_t value) {
    const double now = qpc::seconds();
    for (const Posted& p : st().posted)
        if (p.arg == arg && p.value == value && now - p.at < kRecent) return true;
    return false;
}

// One of the authority's notices, with the records it queues counted (on_record_queued); how many.
template <class F>
uint32_t counted(F&& post) {
    State& s = st();
    s.posting = true;
    s.queued = 0;
    post();
    s.posting = false;
    return s.queued;
}

// Kind 14 at 0x1353a0's entry, from one of its two notifiers: a member makes it an intent.
void on_used(uint64_t sc, uint64_t list, uint64_t ret) {
    uint32_t mode = 0;
    if (ret == base() + kUsedModeRet && list == sc + layout::kContentsUsedModeList) {
        if (!guest::read(sc + kUsedHow, mode) || mode - 1 >= kModeMax) return;
    } else if (ret != base() + kUsedNoticeRet || list != sc + layout::kContentsUsedList) {
        return;
    }
    uint16_t object = 0, use = 0;
    if (!guest::read(sc + kUsedObject, object) || !guest::read(sc + kUsedUse, use)) return;
    if (static_cast<uint16_t>(object - 1) >= kObjectMax || static_cast<uint16_t>(use - 1) >= kUseMax) return;   // the notifiers' bounds
    if (link::is_authority()) {
        if (!mode) contents::on_object_used(object, use);   // its own press or a member's posted here: a lost scene may wait on it
    } else if (quests::member_rules()) {
        intents::add(intents::Kind::Used, stage_here(), object, use | mode << kModeShift);
    }
}

}  // namespace

int on_talked_to(::Ctx* c) {
    if (!quests::member_rules()) return 0;
    const uint16_t data = member_data_id(c, c->x[1]);
    if (data) intents::add(intents::Kind::Talked, stage_here(), data, 0);
    return 0;   // the game's own code runs on and returns at its visitor test
}

int on_fed(::Ctx* c) {
    if (!quests::member_rules() || c->x[30] != base() + kFedReturn) return 0;
    const uint16_t item = static_cast<uint16_t>(c->x[2]);
    if (static_cast<uint16_t>(item - 1) >= kItemMax) return 0;
    const uint16_t data = member_data_id(c, c->x[1]);
    // x24: 0x597820's w24 (its params' [2], or [0] with fewer; 0x333be0 got w2 = (w24 > 0), which 0x333fa0 clears from the
    // eat record's item, 0x3341ac). Loaded at 0x597898; the lift writes it to the context at the next call (0x2e7efc at 0x5978a0)
    // and the callees after it keep it (callee-saved), so the context holds it here although the call to 0x136548 spills only x0..x2.
    if (data) intents::add(intents::Kind::Fed, stage_here(), data, item | (static_cast<int32_t>(c->x[24]) > 0 ? kFedFlag : 0u));
    return 0;   // the game's own code runs on and returns at its visitor test
}

int on_record_queued(::Ctx* c) {
    State& s = st();
    const uint64_t from = c->x[30] - base();
    if (from != kQueuedFromA && from != kQueuedFromB) return 0;
    if (s.posting) ++s.queued;
    return 0;
}

int on_notice(::Ctx* c) {
    State& s = st();
    if (!link::in_session()) return 0;
    const uint64_t sc = c->x[0];
    uint32_t kind = 0;
    if (!guest::read(sc + kNotice, kind)) return 0;
    if (kind == kUsedKind) {
        on_used(sc, c->x[1], c->x[30]);
        return 0;   // the game's own notice runs here as well
    }
    if (c->x[1] != sc + layout::kContentsEndedList || kind != kEndedKind) return 0;
    for (size_t i = 0; i < kEnderCount; ++i) {
        const Ender& n = kEnders[i];
        if (c->x[30] != base() + n.ret || !guest::ok(sc + kNotice + n.field, n.size)) continue;
        const uint16_t value = n.size == 1 ? guest::rd<uint8_t>(sc + kNotice + n.field) : guest::rd<uint16_t>(sc + kNotice + n.field);
        if (static_cast<uint16_t>(value - 1) >= n.max) return 0;
        if (link::is_authority()) {
            const double now = qpc::seconds();
            std::vector<Posted>& p = s.posted;
            p.erase(std::remove_if(p.begin(), p.end(), [now](const Posted& q) { return now - q.at >= kRecent; }), p.end());
            if (p.size() >= kPostedMax) p.erase(p.begin());
            p.push_back(Posted{static_cast<uint16_t>(i), value, now});
        } else if (quests::member_rules()) {
            intents::add(intents::Kind::Ended, stage_here(), value, static_cast<uint32_t>(i));
        }
        return 0;   // the game's own notice runs here as well
    }
    return 0;
}

bool valid_intent(const intents::Intent& it) {
    switch (it.kind) {
    case intents::Kind::Talked: return it.a - 1 < kDataIdMax && it.b == 0;
    case intents::Kind::Fed:
        return it.a - 1 < kDataIdMax && (it.b & ~uint32_t{kItemMask | kFedFlag}) == 0 && (it.b & kItemMask) - 1 < kItemMax;
    case intents::Kind::Ended: return it.b < kEnderCount && it.a - 1 < kEnders[it.b].max;
    case intents::Kind::Used:
        return it.a - 1 < kObjectMax && (it.b & ~(uint32_t{kUseMax} | 3u << kModeShift)) == 0 && use_of(it.b) - 1 < kUseMax;
    default: return false;
    }
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again) {
    using intents::Verdict;
    const uint64_t gm = game_state();
    const uint64_t sched = guest::ok(gm, layout::kContentsScheduler + 8) ? guest::rd<uint64_t>(gm + layout::kContentsScheduler) : 0;
    if (!sched) return {Verdict::Wait, 0, "no contents scheduler here"};
    if (it.kind == intents::Kind::Ended) {   // no character: the event's own notifier (on_notice remembers the post)
        const Ender& n = kEnders[it.b];
        if (!again && posted_recently(static_cast<uint16_t>(it.b), static_cast<uint16_t>(it.a)))
            return {Verdict::Done, 0, "the same end was posted here in the last 30 s"};
        behalf::begin(it.origin);
        const uint32_t ran = counted([&] { guest::call(c, base() + n.entry, sched, it.a); });
        behalf::end();
        return {Verdict::Posted, ran, n.name};
    }
    if (it.kind == intents::Kind::Used) {   // no character either: the notifier the member's process called
        const uint32_t mode = mode_of(it.b);
        behalf::begin(it.origin);
        const uint32_t ran = counted([&] {
            if (mode) guest::call(c, base() + kUsedMode, sched, use_of(it.b), it.a, mode);
            else guest::call(c, base() + kUsedNotice, sched, use_of(it.b), it.a);
        });
        behalf::end();
        return {Verdict::Posted, ran, mode ? "0x135cf4" : "0x135d80"};
    }
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!pm) return {Verdict::Wait, 0, "no player manager here"};
    const uint64_t actor = guest::call(c, base() + kFirstOf, pm, it.a);
    if (!actor || !guest::ok(actor + kActorId, 2)) return {Verdict::NoTarget, 0, "no such character here"};
    if (it.kind == intents::Kind::Fed) {   // the eat, as 0x597820 makes it, then its notice; never 0x597820 (the host's bag)
        const uint16_t item = static_cast<uint16_t>(it.b & kItemMask);
        const bool food = is_food(c, item);
        const uint64_t obj = food ? guest::call(c, base() + kCreatureObj, actor) : 0;
        if (obj) guest::call(c, base() + kEat, obj, item, (it.b & kFedFlag) ? 1 : 0, 0, 0);
        guest::call(c, base() + kFedNotice, sched, actor + kActorId, item);
        return {Verdict::Applied, 0, obj ? "it ate here" : food ? "no creature object here: the notice only" : "not food: the notice only"};
    }
    behalf::begin(it.origin);
    const uint32_t ran = counted([&] { guest::call(c, base() + kTalkedTo, sched, actor + kActorId); });
    behalf::end();
    return {Verdict::Posted, ran, "0x1355ec"};
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::feed

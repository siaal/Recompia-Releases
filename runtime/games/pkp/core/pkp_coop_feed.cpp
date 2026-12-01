// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's creature events and the contents notices (pkp_coop_internal.h). RE: modding-docs
// coop-v2/quests/QUEST-START-RE.md (sections 2, 4, 5a), coop-v2/role-census/verify/v0.md, coop-v2/role-census/build/talk-events.md,
// coop-v2/robustness/RE-Q2-Q4.md Q2.
//
// The contents scheduler SC = GM+0xd8 runs the contents scripts (the story's per-character behaviour). A notifier writes the event
// into SC's notification block (u32 kind at SC+0x11aae0, its payload SC+0x11aaa0..), calls 0x1353a0(SC, the kind's list, p3, p4),
// which evaluates that list's records now (an event condition is true only inside that call), and clears the block. Since slice
// R14 every process takes its own player's notices in its own scheduler, and the records they queue run on one process, the one
// the record claims say (pkp_coop_claims.h): a member's talk, its scene's end, its object use queue that member's own records.
// The three posters that skip a visitor before they write the block (0x1355ec talked to, 0x135ed8 a move hits a creature, 0x1363dc
// kind 26) answer as the host on a member at their visitor tests (pkp_coop_role_table.inc).
//
// The notices (the table is pkp_coop_posters.inc, pkp_coop_posters.h): every contents notice is posted by one of 39 call sites of
// the notifier 0x1353a0 (SC, list, p3, p4), each a row. The notifier's entry hook finds the row by the poster's return address x30.
// A return address in no row is a refusal ("notice.unknown_poster", once per address), never silence; a row whose known list
// differs from the notifier's x1 too ("notice.list_mismatch"). A press a spent record waited on is the reconcile's
// (pkp_coop_reconcile.cpp).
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
//   the flag in bit 15) is made (pkp_coop_intents.cpp). The member's own feed has run already (its creature eats there).
//   On the authority: its creature of that data id (0x28cc60: the first live resident of that data id outside the special idx range
//   0x400..0x415); the same item table test; for food the game's own 0x333be0(0x276540(creature), item, flag, 0, 0), as 0x597820
//   makes it; then 0x136548 as 0x597820 calls it. Never 0x597820 itself: it would take the item out of the host's bag. The host's
//   apply of a member's talk give (0x2197a0 at 0x21c440) makes the same 0x333be0 call on the host, so a fed creature on the
//   authority is the game's own design for a visitor's give.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_posters.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

#include <algorithm>
#include <vector>

namespace nxrt::games::pkp::coop::feed {

namespace {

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
constexpr uint64_t kNotice = 0x11aae0;      // SC + : u32 the notice kind, then its payload fields
constexpr refuse::Reason kUnknownPoster{"notice.unknown_poster", journal::Area::Sync, 0.0};
constexpr refuse::Reason kListMismatch{"notice.list_mismatch", journal::Area::Sync, 30.0};

struct State {
    std::vector<uint64_t> unknown;   // posters seen that are in no row (said once each)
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

// A return address in no row: said once per address.
void unknown_poster(uint64_t ret) {
    State& s = st();
    if (std::find(s.unknown.begin(), s.unknown.end(), ret) != s.unknown.end()) return;
    s.unknown.push_back(ret);
    refuse::say(kUnknownPoster, -1, "the notifier 0x1353a0 was called from main+0x%llx, a poster in no row of pkp_coop_posters.inc: "
                "its records are claimed as any other's", static_cast<unsigned long long>(ret));
}

}  // namespace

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

int on_notice(::Ctx* c) {
    if (!link::in_session()) return 0;
    const uint64_t sc = c->x[0];
    const uint64_t ret = c->x[30] - base();
    const int i = posters::by_ret(ret);
    if (i < 0) {
        unknown_poster(ret);
        return 0;
    }
    const posters::Row& r = posters::row(i);
    if (!r.list) return 0;   // a row whose list is not checked
    uint32_t kind = 0;
    if (!guest::read(sc + kNotice, kind) || kind != r.kind || c->x[1] != sc + posters::list_offset(r)) {
        refuse::say(kListMismatch, -1, "poster %s (main+0x%llx): kind %u, list 0x%llx, expected kind %u, list 0x%llx", r.name,
                    static_cast<unsigned long long>(ret), kind, static_cast<unsigned long long>(c->x[1] - sc), r.kind,
                    static_cast<unsigned long long>(posters::list_offset(r)));
        return 0;
    }
    return 0;   // the game's own notice runs here
}

bool valid_intent(const intents::Intent& it) {
    return it.kind == intents::Kind::Fed && it.a - 1 < kDataIdMax && (it.b & ~uint32_t{kItemMask | kFedFlag}) == 0 &&
           (it.b & kItemMask) - 1 < kItemMax;
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    using intents::Verdict;
    const uint64_t gm = game_state();
    const uint64_t sched = guest::ok(gm, layout::kContentsScheduler + 8) ? guest::rd<uint64_t>(gm + layout::kContentsScheduler) : 0;
    if (!sched) return {Verdict::Wait, 0, "no contents scheduler here"};
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!pm) return {Verdict::Wait, 0, "no player manager here"};
    const uint64_t actor = guest::call(c, base() + kFirstOf, pm, it.a);
    if (!actor || !guest::ok(actor + kActorId, 2)) return {Verdict::NoTarget, 0, "no such character here"};
    // the eat, as 0x597820 makes it, then its notice; never 0x597820 (the host's bag)
    const uint16_t item = static_cast<uint16_t>(it.b & kItemMask);
    const bool food = is_food(c, item);
    const uint64_t obj = food ? guest::call(c, base() + kCreatureObj, actor) : 0;
    if (obj) guest::call(c, base() + kEat, obj, item, (it.b & kFedFlag) ? 1 : 0, 0, 0);
    guest::call(c, base() + kFedNotice, sched, actor + kActorId, item);
    return {Verdict::Applied, 0, obj ? "it ate here" : food ? "no creature object here: the notice only" : "not food: the notice only"};
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::feed

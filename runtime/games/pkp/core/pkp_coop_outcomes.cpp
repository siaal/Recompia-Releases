// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's one-off request outcomes (pkp_coop_internal.h). A shared unique request is handed in once for the
// group (the repo owner's call, 2026-11-20): the first hand-in closes it for every member (pkp_coop_requests.cpp), and what the
// hand-in adds to the world is applied once per request for the whole group, in the authority's world.
//
// The game, 2.0.1: the completion step 0x618304(MU, slot, w2) of unique request id (slot = MU + id * 16, +2 u8 the id, +0 u16 the
// bound creature's actor handle h) runs, after the record write (5) and its re-sort:
//   #6  0x618b00(CM)            CM = *(main + 0x3565170): +1 on every active "complete requests" town goal of the current area (it
//                               never reads the id: any completion counts). Accumulates: one +1 per run. On a member the +1
//                               lands in its own CM and the game sends it to the authority the next frame (CM frame 0x631020 ->
//                               0x633150 on a visitor: RequestChallengeProgress {goal id, amount}; the authority's handler
//                               0x54fbc0 adds it with 0x54fd60, no area test there).
//   #8  0x617d98(&h, 7)         row +0x5d == 7: ends the escort (a member's run sends RequestPartyNPC; the authority's own run is
//                               the owner). Not replayed: the member's run moves the party when the creature follows that member;
//                               one that follows another player stays with it (the authority refuses that leave, pkp_coop_follow.cpp).
//   #9  0x6191e8(&h, +0x40, f)  row +0x5d == 0x14: the creature moves in (guarded by 0x616dbc: a no-op once it lives in a matching
//                               house). On a member: its mirror only.
//   #10 0x11752c(+0x2a)         row +0x2a in 1..0x1f4: clears the pop flags of the placed objects tied to +0x2a, unless 0x117320
//                               finds a creature whose request component holds an id in state 3/4 with the same +0x2a. Idempotent.
//   #11 0x619410(&h)            always: friendship (friend points, friend level u16 +0x2e of the per-chara 0x180 record in CMNDAT).
//                               Accumulates. On a member the level store returns early and the points land in its mirror.
//   #12 0x13a9b0(&h)            id 73 only: a hint bit and one effect-command slot. Idempotent.
//   #13 the general entry       row +0x5d == 1 or 0x39: chara = request component +0xc; +0x22 = row +0x40, +0x24 = 0, +0x26 = the
//                               date, in the entry the 3-way select picks (0x77ecb0: R + 0xc81488, else 0x376c4: R + 0x16f2af8, else
//                               R + 0x22fef0; + chara * 0x30 while chara < 0x41a). Idempotent but the date.
//
// The authority's world part for a member's hand-in is the game's own step, run in an Outcome scope (co-op robustness plan R12, B-L14;
// RE-Q7-Q9.md Q8): 0x618304(MU, slot, w2 = -1) with the three pieces that read the local player or the local screen steered off
// while it runs (#6 the town goal: the member's own run counted it; #14 the UI trigger, midhook 0x618884 `cbz w8`, w8 = 0; #15 the
// follow-up offer, midhook 0x619590 `cmp w9, #1`, w9 = 2); #7 (the reward) is not reached (w2 = -1 returns before it for id 11, and no
// other row pays). Pieces #8 (the escort's end) to #13 are the game's own, so a row type with another world piece is covered too.
// Accepted side effects on the authority (RE Q8): the record write #4 (it is 5 already, by the close) and #5's play report.
//
// The two accumulating ones (#6, #11) are what the rules below steer: #11 once for the group, #6 on the authority once for the
// group and on each member's own hand-in (the game forwards it). Two hook sites (pkp_coop.cpp) steer them in the game's own step,
// one decision per run:
//   midhook 0x61858c  `cbz x0, 0x618594` right before `bl 0x618b00`: x0 = CM, x19 = the slot. x0 = 0 skips #6 (x0 is not read after
//                     0x618594: 0x618dd0 loads its own). Every run that reaches #11 passes here first (0x618520..0x61858c is straight
//                     line), so the decision for the run is made here and kept for #11.
//   entry 0x619410    only when x30 is main + 0x618710 or + 0x618758 (its two calls in 0x618304; 0x118bc4 and 0x621e54 also call
//                     it and are left alone): x19 is still the caller's slot at entry. Returning 1 returns at once (void; nothing
//                     else to restore). A midhook cannot skip one call (nonzero returns the whole function, nxrt/hooks.h), hence the
//                     entry hook.
// Rules:
//   - a member (visit role, in the group's world) runs #6 itself: the game's own forward (above) counts it on the authority at
//     once, for the goal of the area the member is in. It skips #11 on every run (on a visitor the level store returns early and
//     the points land in its mirror) and reports the id to the authority (an intent, pkp_coop_intents.cpp, with the stage the
//     member is in: the creature is there);
//   - the authority's own run applies #6 and #11 the first time for the group (the ledger bit is clear) and sets the bit; a later
//     run (any player) skips them. Its idempotent pieces run every time, as the game does;
//   - a member's report on the authority, at receipt: the request is closed here (requests::close: the record 5, the creature's
//     component let go, its bubble off, written at requests' next safe moment), which every member then closes too. The bit clear:
//     the intent waits for that close (the record 5 here), then at a safe moment (pkp_coop_intents.cpp) the authority replays the
//     world part in its own world once, when the creature is bound and loaded here; when it is not, the intent is retired all the
//     same (the member's queue does not wait on a creature for the session) and the world part waits in requests::await_creature
//     (per id, memory only, for the session: the request is closed already, so nothing else could make the world part later),
//     which calls world_part() once the creature is loaded. A request with no row here has none to make: done. The step runs as the
//     game has it (not #6: the member's run counted it, nor #14 / #15), then sets the bit;
//   - a report of an id whose bit is set adds nothing (done), one whose replay already waits takes its place; a non-story id whose
//     record is 5 on the authority when no replay waits (its own hand-in, maybe from before this ledger) only sets the bit. Once a
//     replay waits (in the intent queue or in requests::await_creature), the record's 5 is the close's own, so it proves nothing
//     then (nor a story id's 5 ever: a member closes story ids with a raw 5);
//   - the authority's own run while a replay waits does the world part itself: the waiting intent is retired as done and the
//     waiting world part finds the bit set (its #6 then counts once more than the member's: each hand-in counts);
//   - a waiting replay lives in our memory for the session, not in the save;
//   - ids the game binds to one player (requests::own_request) are not touched: the game's own step runs as it does.
// The ledger lives in the authority's save, so a later session does not apply the world part again: the unused elements of the
// record array (256 of 4 bytes, ids 1..200 used; every reader checks id - 1 <= 0xc7, and the file is the flat CMNDAT image,
// elements 201..255 seen at their default 01 01 00 00 in a real save): element 201 holds kLedgerMagic, 202..208 hold one bit per
// id (bit (id - 1) & 7 of byte (id - 1) / 8; 209..212 are pkp_coop_purchases.cpp's). Members never write it.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstring>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::outcomes {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kBadSlot{"outcomes.bad_slot", journal::Area::Service, 30.0};
constexpr refuse::Reason kNoRole{"outcomes.no_role", journal::Area::Service, 30.0};

constexpr uint32_t kIdMax = layout::kUniqueRequestCount;     // ids 1..200
constexpr uint8_t kDone = 5;
constexpr uint32_t kRecordCount = 256;                        // elements of the record array (4 bytes each)
constexpr uint32_t kLedgerMagicAt = 201, kLedgerBitsAt = 202;   // elements: the ledger's mark, then its bits (25 bytes)
constexpr uint32_t kLedgerMagic = 0x706f6f63;                 // "coop"; the default element is 01 01 00 00
constexpr size_t kLedgerBytes = 7 * 4;                         // elements 202..208: ids 1..200, one bit each

// The completion step's two calls of 0x619410 return here (main +).
constexpr uint64_t kFriendshipFrom[] = {0x618710, 0x618758};
constexpr uint64_t kSlotId = 2;   // slot + : u8 the id

// The completion step itself (main +): (MU, slot, w2: mov w21, w2, passed on to 0x618dd0); w2 = -1 keeps #7 from paying anyone.
constexpr uint64_t kCompletion = 0x618304;
constexpr uint64_t kNoReward = 0xffffffff;
// The request row (#1557, requests::request_row): u8 type, logged only.
constexpr uint64_t kRowType = 0x5d;
constexpr uint32_t kCharaMax = 0x41a;
constexpr uint64_t kCompChara = 0xc;    // request component + : u32 the creature's chara
// Logged only: the friend level (per-chara 0x180 record, CMNDAT).
constexpr uint64_t kFriendRecords = 0x120, kFriendSize = 0x180, kFriendLevel = 0x2e;   // save root +

// One completion step's decision (true: skipped).
struct Decision {
    bool goal = false;         // #6
    bool friendship = false;   // #11
};

struct State {
    uint32_t run_id = 0;               // the completion step that passed the midhook last (0: none) and its decision
    Decision run;
    bool replaying = false;            // our own run of the step for a member: #6, #14 and #15 are steered off, #11 applies
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

uint64_t records() {
    const uint64_t r = save_root();
    return r && guest::ok(r + layout::kSaveUniqueRequests, kRecordCount * 4) ? r + layout::kSaveUniqueRequests : 0;
}

// A member in the group's world, joined or still joining (link::visiting): the same test intents::add makes, so an outcome made
// before the channel is up is queued there, never dropped between the two (B-R06, B-S01).
bool member_in_world() { return link::visiting(); }

// A bit set in the save's record array: its mark at element `mark` (magic), its bits from element mark + 1.
bool save_bit(uint32_t mark, uint32_t magic, uint32_t id) {
    const uint64_t recs = records();
    if (!recs || guest::rd<uint32_t>(recs + mark * 4) != magic) return false;
    return guest::rd<uint8_t>(recs + (mark + 1) * 4 + (id - 1) / 8) >> ((id - 1) & 7) & 1;
}

void set_save_bit(uint32_t mark, uint32_t magic, uint32_t id) {
    const uint64_t recs = records();
    if (!recs) return;
    if (guest::rd<uint32_t>(recs + mark * 4) != magic) {   // first use in this save: an empty set
        std::memset(reinterpret_cast<void*>(recs + (mark + 1) * 4), 0, kLedgerBytes);
        guest::wr<uint32_t>(recs + mark * 4, magic);
    }
    const uint64_t at = recs + (mark + 1) * 4 + (id - 1) / 8;
    guest::wr<uint8_t>(at, static_cast<uint8_t>(guest::rd<uint8_t>(at) | 1u << ((id - 1) & 7)));
}

static_assert(kLedgerBitsAt == kLedgerMagicAt + 1, "the ledger's bits follow its mark");
bool done(uint32_t id) { return save_bit(kLedgerMagicAt, kLedgerMagic, id); }
void set_done(uint32_t id) { set_save_bit(kLedgerMagicAt, kLedgerMagic, id); }

// The id of the slot in x19 (both sites), or 0 when it is not a shared unique request.
uint32_t slot_id(::Ctx* c) {
    const uint64_t slot = c->x[19];
    if (!guest::ok(slot, kSlotId + 1)) {
        refuse::say(kBadSlot, -1, "a completion step's request slot 0x%llx is not readable: not shared", static_cast<unsigned long long>(slot));
        return 0;
    }
    const uint32_t id = guest::rd<uint8_t>(slot + kSlotId);
    return id >= 1 && id <= kIdMax && !requests::own_request(id) ? id : 0;
}

// Decides one completion step's #6 and #11 and does the bookkeeping that goes with the decision.
Decision decide(uint32_t id) {
    if (member_in_world()) {
        intents::add(intents::Kind::Outcome, stage_here(), id, 0);
        NXLOG_I(kTag, "Co-op outcomes: request %u finished here; its town goal is left to the game (it forwards it to the authority), "
                "its friendship is the authority's, reported", id);
        return {false, true};
    }
    if (!link::acting_authority()) {
        if (link::in_session()) refuse::say(kNoRole, -1, "request %u finished here: this process is neither the authority nor a member in the group's world, the game's own run applies", id);
        return {};
    }
    if (done(id)) {
        NXLOG_I(kTag, "Co-op outcomes: request %u finished here; the group's town goal and friendship were applied before, skipped", id);
        return {true, true};
    }
    set_done(id);
    intents::retire_matching(intents::Kind::Outcome, id, "this player's own hand-in made the world part here");
    NXLOG_I(kTag, "Co-op outcomes: request %u finished here; town goal and friendship applied for the group", id);
    return {};
}

uint16_t friend_level(uint64_t comp) {
    const uint64_t r = save_root();
    const uint32_t chara = comp ? guest::rd<uint32_t>(comp + kCompChara) : 0;
    const uint64_t at = r + kFriendRecords + chara * kFriendSize + kFriendLevel;
    return chara && chara < kCharaMax && guest::ok(at, 2) ? guest::rd<uint16_t>(at) : 0;
}

// The world part of request id's completion on the authority: the game's own step for the member's hand-in (the rules above).
enum class Replay : uint8_t { Ran, NotLoaded, NoRow };
Replay replay(::Ctx* c, uint32_t id, uint8_t origin) {
    State& s = st();
    const uint64_t slot = requests::request_slot(id);
    const uint64_t comp = slot ? requests::request_component(c, slot) : 0;
    if (!comp) return Replay::NotLoaded;   // the creature is not bound and loaded here (yet): the step needs its actor (0x3bb7a4)
    const uint64_t row = requests::request_row(c, id);   // none: the step itself returns before its world part (0x6184e4)
    if (!row || !guest::ok(row, kRowType + 1)) return Replay::NoRow;
    const uint8_t type = guest::rd<uint8_t>(row + kRowType);
    const uint16_t level = friend_level(comp);
    NXLOG_I(kTag, "Co-op outcomes: request %u (type 0x%x) finished first on node %u: running the game's completion step here "
            "(town goal, UI trigger and follow-up offer steered off)", id, type, origin);
    s.replaying = true;
    guest::call(c, base() + kCompletion, requests::request_manager(), slot, kNoReward);
    s.replaying = false;
    set_done(id);
    NXLOG_I(kTag, "Co-op outcomes: request %u's completion step ran here for node %u; friend level %u -> %u", id, origin, level,
            friend_level(comp));
    return Replay::Ran;
}

}  // namespace

int on_goal_count(::Ctx* c) {
    State& s = st();
    s.run_id = 0;
    if (s.replaying) {   // the member's own run counted the town goal; the friendship below applies once for the group
        c->x[0] = 0;
        return 0;
    }
    const uint32_t id = slot_id(c);
    if (!id) return 0;
    s.run_id = id;
    s.run = decide(id);
    if (s.run.goal) c->x[0] = 0;
    return 0;
}

int on_friendship(::Ctx* c) {
    State& s = st();
    if (s.replaying) return 0;
    const uint64_t from = c->x[30] - base();
    if (from != kFriendshipFrom[0] && from != kFriendshipFrom[1]) return 0;
    const uint32_t id = slot_id(c);
    const bool skip = id && id == s.run_id && s.run.friendship;
    s.run_id = 0;
    return skip ? 1 : 0;
}

int on_completion_ui(::Ctx* c) {
    if (st().replaying) c->x[8] = 0;   // GM+0x12 == 0 skips the UI trigger (#14)
    return 0;
}

int on_completion_offer(::Ctx* c) {
    if (st().replaying) c->x[9] = 2;   // `b.hi` returns before the follow-up offer's talk (#15)
    return 0;
}

bool valid_intent(const intents::Intent& it) { return it.a >= 1 && it.a <= kIdMax && it.b == 0; }

intents::Result receive_intent(const intents::Intent& it, bool waiting) {
    using intents::Verdict;
    const uint32_t id = it.a;
    if (!link::acting_authority() || requests::own_request(id)) {
        refuse::say(kNoRole, it.origin, "request %u reported by node %u: refused, %s", id, it.origin, !link::acting_authority() ? "this process is not the authority" : "it is this host's own request");
        return {Verdict::Refused, 0, "not a shared request of this host"};
    }
    const uint64_t recs = records();
    if (!recs) return {Verdict::Wait, 0, ""};   // the save is not there: the apply looks again
    requests::close(id, it.origin);   // the group's hand-in: closed for every member
    if (done(id)) return {Verdict::Done, 0, "the group's world part was applied before"};
    waiting = waiting || requests::world_waits(id);   // a world part waits: the record's 5 is the close's own
    if (!waiting && !requests::story_request(id) && guest::rd<uint8_t>(recs + id * 4) == kDone) {
        set_done(id);
        return {Verdict::Done, 0, "this player finished it before, nothing to apply"};
    }
    return {Verdict::Wait, 0, ""};
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    using intents::Verdict;
    const uint64_t recs = records();
    if (!recs) return {Verdict::Wait, 0, "the save is not there this frame"};
    if (done(it.a) || requests::own_request(it.a)) return {Verdict::Done, 0, "applied meanwhile, or no longer shared"};
    if (guest::rd<uint8_t>(recs + it.a * 4) != kDone)
        return {Verdict::Wait, 0, "its close waits for the authority's safe moment (the record here is not 5 yet)"};
    switch (replay(c, it.a, static_cast<uint8_t>(it.origin))) {
    case Replay::NotLoaded:
        requests::await_creature(it.a, static_cast<uint8_t>(it.origin));
        return {Verdict::Done, 0, "closed here; its creature is not loaded here, so its world part waits for it on the authority"};
    case Replay::NoRow: return {Verdict::Done, 0, "the request has no row here: the step has no world part to make"};
    case Replay::Ran: break;
    }
    return {Verdict::Applied, 0, "closed here and its world part ran here"};
}

const char* world_part(::Ctx* c, uint32_t id, uint8_t origin) {
    if (done(id) || requests::own_request(id)) return "applied meanwhile (the group's ledger has it): nothing to run";
    switch (replay(c, id, origin)) {
    case Replay::NotLoaded: return nullptr;   // still waits
    case Replay::NoRow: return "the request has no row here: no world part to make";
    case Replay::Ran: break;
    }
    return "its world part ran here";
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::outcomes

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's quest authority (pkp_coop_internal.h). In a session the authority alone moves the group's quests on;
// a member asks it to, for the steps only the member's own player can make.
//
// Why. Every process runs the quest pump's condition passes on its own player, bag and copy of the world, and every state a process
// reached was shared and taken on by all (pkp_coop_story.cpp). So a member whose own save was further on (its world copy, its own
// records) closed the group's quest, and two processes stepping one quest raced. Now, in a session only, a member never moves a
// quest by itself: it takes the authority's states (the share and the digest, as before) and asks for the steps its player made.
//
// The flag setter 0x5d8774(S, id, value) is the only way a quest moves on: the pump steps a quest on its flag alone. Its direct
// callers (REA xrefs, the lift's argument setup), by return address:
//   0x119c0c  0x119920's C pass (state 1): the start condition (0x11e1bc(id, 0, 1, cond)) holds, or the quest has none     sets
//   0x119d94  0x119920's A pass (state 2): the list A timer passed its start kind's seconds                               sets
//   0x119f38  0x119920's B pass (state 3): the close condition (0x11e1bc(id, 0, 0, cond)) holds, or the quest has none     sets
//   0x11d644, 0x11d744  0x11d4a0: an event record (talk or scene end, types 2 / 0xd / 0x12 / 0x1c) matches a C / B quest   sets
//   0x115ae0  0x11598c: the list A quests tied to a request                                                               sets
//   0x1fbad8  0x1fb880: the new day (it skips a visitor)                                                                  sets
//   0x11bcd4, 0x11bdbc, 0x11c024  the pump's own steps 0x11bc60 / 0x11bd3c / 0x11bf9c                                     clear
// No quest effect sets one: 0x04 (0x11b270) and 0x14 (0x11b330) write their own bytes, 0x15 (0x1226c0) closes through 0x11bf9c,
// which clears. 0x5d8774 returns nothing and 0x11d4a0's result does not depend on it, so a set skipped at its entry changes
// nothing else in the caller.
//
// On a member in the session every set is skipped: its quests move only to the authority's states (pkp_coop_story_steps.cpp), and
// its pump is held as well (pkp_coop_memberhold.cpp), so a flag its save still holds steps nothing. Its own records run (the
// record claims), and their quest flag sets come here as asks. This gate stays: it is what
// turns the member's own player's steps into asks, and the ask path walks the member's lists C and B (RE-Q9-Q10-pump.md section 4).
// A set that stands for the member's own player is asked of the authority instead (an intent, pkp_coop_intents.cpp: the quest and
// the member's state of it):
// - the C and B passes when the condition is one that reads the member's own player or records (F4): 1 / 0x13 the unique request
//   records, 5 the player stands in a box (0x117838: the player manager's +0x30 actor's position in 100-unit blocks, so not a clock;
//   tested a0..a2 <= pos < a3..a5), 9 (save root +0x73b264), 0xe (save root +0x7416dc), 0x1a (a bit at save root +0x98), 0x11 the
//   bag holds an item. Any other type and a quest with no condition are the authority's own pass's to decide: 6 / 8 / 0x10 test a
//   character's position in a box (0x121690 on 0x28cc60's character, 0x12159c), 3 / 4 / 7 / 0xa / 0xb / 0xc / 0x14 / 0x1b read
//   characters and the world, 0x15 the contents scheduler;
// - the event matches and 0x11598c (the event, the request, happened to this player);
// - not the A timer (the authority's own timer runs) and not the new day (the authority's own).
// The C and B passes call the setter each frame while the condition holds, so a quest is asked again every kAskEvery seconds at most.
// On the authority, an ask is applied when its own state of the quest is the member's (a flag means "the next step of this state")
// and the quest is in that state's list (QL = GM+0x3b9328, as 0x119920 reads it: C ids +4, A {id, timer} +0x64, B ids +0x1bc, 40 at
// most): its flag is set and its own pump makes the step, whose new state reaches every member through the share and the digest.
// An ask the authority cannot apply yet (it is not at that state yet, or its state is the member's but the quest is not listed) waits
// in the intent queue for the session, tried once a second (kRetry there), until it is applied or the authority's state of the quest
// moves past it (another way made that step: then it is refused): a talk or a scene asks once and cannot be made again. A member
// ahead of the authority does not move the group's quest: its ask waits until the authority's own quests bring it there. An ask equal to one the member has not seen retired is not made
// again (the C and B passes ask again while they hold); a newer state of the same quest replaces the older on the authority. Single
// player, and a process outside a session, run every set as the game does.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstring>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::quests {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kStory = 0x4a26a0;                         // save root + : m_story
constexpr uint64_t kStateOf = 0x5d85c0, kFlagOf = 0x5d86e4, kSetFlag = 0x5d8774;   // (S, id[, value])
constexpr uint64_t kConditionOf = 0x11e1bc;                   // (id, 0, set: 1 start / 0 close, out[16]): out +0 the type
constexpr uint64_t kGameMgr = 0x3561710, kGmQuestLists = 0x3b9328;
constexpr uint64_t kListC = 0x0, kListCIds = 0x4, kListA = 0x60, kListAEntries = 0x64, kListB = 0x1b8, kListBIds = 0x1bc;
constexpr uint64_t kListsEnd = 0x258;
constexpr uint32_t kListCap = 0x28;
constexpr uint32_t kQuestMax = layout::kQuestWordCount;
constexpr uint8_t kListed = 1, kStarted = 2, kComplete = 3;

// The setter's return addresses (main +), by what the set stands for.
constexpr uint64_t kStartPass = 0x119c0c, kTimerPass = 0x119d94, kClosePass = 0x119f38;
constexpr uint64_t kNewDay = 0x1fbad8;   // the event matches and 0x11598c are asked, as any other caller

// The condition types (0x11ccb8, types 1..0x1e; 0 = the quest has no condition) by the subject their handler reads: Table A1 of
// modding-docs/coop-v2/party-checks/quest-types.md, the three U rows (0xb, 0x14, 0x1a) read in RE-Q5-Q6-Q26.md section 6. A member
// asks the authority for a step when the subject is the member's own (Local: this process's player object; Save: its own CMNDAT
// bytes); every other subject is the authority's own pass to decide:
//   Local  PM+0x30, the local player: its position (5), its bag (0x11)
//   Save   this process's own save block: the request records (1, 0x13), bytes at save root +0x73b264 (9) / +0x7416dc (0xe), and
//          the per-process bit array at save root +0x98 (0x1a: not serialized, nobody found that writes it)
//   World  creature records, the stage, the building manager, this process's actors and scheduler: the authority's copy is the group's
//   Arg    a creature's actor, found by data id (never a player)
//   Event  fed by an event match (0x11d4a0), which a member asks for as an event
//   Never  the evaluator returns false
//   None   type 0: no condition (the authority's own pass decides)
enum class Subject : uint8_t { None, Local, Save, World, Arg, Event, Never };
struct TypeRow {
    uint8_t type;
    Subject subject;
    const char* note;   // what the member's ask line says about the type, or null
};
constexpr TypeRow kTypes[] = {
    {0x00, Subject::None, nullptr},
    {0x01, Subject::Save, nullptr},   // byte R+0x6fabd9 + id*4 == 5, a unique request done
    {0x02, Subject::Event, nullptr},
    {0x03, Subject::World, nullptr},  // a creature has a home / parents
    {0x04, Subject::World, nullptr},  // creatures with parents counted
    {0x05, Subject::Local, nullptr},  // the local player's cell in a box (0x117838)
    {0x06, Subject::Arg, nullptr},
    {0x07, Subject::World, nullptr},  // stage level
    {0x08, Subject::Arg, nullptr},
    {0x09, Subject::Save, nullptr},   // byte R+0x73b264
    {0x0a, Subject::World, nullptr},  // a creature actor is loaded
    {0x0b, Subject::World, nullptr},  // the stage-2 save block (R+0xa50700), a filling percentage
    {0x0c, Subject::World, nullptr},  // the stage save
    {0x0d, Subject::Event, nullptr},
    {0x0e, Subject::Save, nullptr},   // byte R+0x7416dc
    {0x0f, Subject::World, nullptr},  // a building manager slot
    {0x10, Subject::Arg, nullptr},
    {0x11, Subject::Local, nullptr},  // the local player's bag holds >= n of an item
    {0x12, Subject::Event, nullptr},
    {0x13, Subject::Save, nullptr},   // byte R+0x6fabd9 + id*4 in 3..5
    {0x14, Subject::World, nullptr},  // the stage save block R+0xa5138c
    {0x15, Subject::World, nullptr},  // this process's contents scheduler and actors
    {0x16, Subject::Never, nullptr},
    {0x17, Subject::Never, nullptr},
    {0x18, Subject::Never, nullptr},
    {0x19, Subject::Never, nullptr},
    {0x1a, Subject::Save, "type 0x1a reads R+0x98, per-process bits"},
    {0x1b, Subject::World, nullptr},  // a creature AI record
    {0x1c, Subject::Event, nullptr},
    {0x1d, Subject::Never, nullptr},
    {0x1e, Subject::Never, nullptr},
};
constexpr uint8_t kTypeMax = 0x1e;
constexpr bool types_ok() {
    for (size_t i = 0; i < sizeof kTypes / sizeof kTypes[0]; ++i)
        if (kTypes[i].type != i) return false;
    return sizeof kTypes / sizeof kTypes[0] == kTypeMax + 1u;
}
static_assert(types_ok(), "pkp_coop_quests.cpp: kTypes lists the condition types 0..0x1e in order");
constexpr bool asks(Subject s) { return s == Subject::Local || s == Subject::Save; }
// The types the member asks for: 1, 5, 9, 0xe, 0x11, 0x13, 0x1a (the hand list this table replaces).
constexpr bool asks_the_old_list() {
    constexpr uint8_t old[] = {0x01, 0x05, 0x09, 0x0e, 0x11, 0x13, 0x1a};
    size_t n = 0;
    for (const TypeRow& t : kTypes) n += asks(t.subject);
    for (const uint8_t o : old)
        if (!asks(kTypes[o].subject)) return false;
    return n == sizeof old;
}
static_assert(asks_the_old_list(), "pkp_coop_quests.cpp: Table A1's Local / Save types are the seven the member asks for");

constexpr refuse::Reason kUnknownType{"quest.type", journal::Area::Quest, 0.0};

constexpr double kAskEvery = 2.0;      // a polled condition that still holds: asked again at most this often

struct State {
    double asked_at[kQuestMax] = {};      // per quest (id - 1): when it was last asked, and for which state
    uint8_t asked_state[kQuestMax] = {};
    uint8_t logged_state[kQuestMax] = {}; // per quest: the state a skipped set was last logged for
    bool type_refused[256] = {};          // per condition type outside the table: its refuse line written this session
    alignas(8) uint8_t cond[0x20] = {};   // 0x11e1bc's out, guest-readable
};
State& st() {
    static State s;
    return s;
}

uint64_t story() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return guest::ok(r, kStory + 8) ? r + kStory : 0;
}

uint64_t quest_lists() {
    const uint64_t gm = guest::rd<uint64_t>(base() + kGameMgr);
    return guest::ok(gm, kGmQuestLists + kListsEnd) ? gm + kGmQuestLists : 0;
}

bool quest_id(uint32_t id) { return id - 1u < kQuestMax; }

uint8_t state_of(::Ctx* c, uint64_t s, uint32_t id) { return static_cast<uint8_t>(guest::call(c, base() + kStateOf, s, id)); }

// Quest id is in the list for its state (C for 1, A for 2, B for 3).
bool listed(uint64_t ql, uint32_t id, uint8_t state) {
    if (state == kListed) {
        const uint32_t n = guest::rd<uint32_t>(ql + kListC);
        for (uint32_t k = 0; k < n && k < kListCap; ++k)
            if (guest::rd<uint16_t>(ql + kListCIds + k * 2) == id) return true;
    } else if (state == kStarted) {
        const uint32_t n = guest::rd<uint32_t>(ql + kListA);
        for (uint32_t k = 0; k < n && k < kListCap; ++k)
            if ((guest::rd<uint32_t>(ql + kListAEntries + k * 8) & 0xffff) == id) return true;
    } else if (state == kComplete) {
        const uint32_t n = guest::rd<uint32_t>(ql + kListB);
        for (uint32_t k = 0; k < n && k < kListCap; ++k)
            if (guest::rd<uint16_t>(ql + kListBIds + k * 2) == id) return true;
    }
    return false;
}

// The condition type of quest id's start (set 1) or close (set 0) condition; 0 for none.
uint8_t condition_type(::Ctx* c, uint32_t id, uint32_t set) {
    State& s = st();
    std::memset(s.cond, 0, sizeof s.cond);
    guest::call(c, base() + kConditionOf, id, 0, set, reinterpret_cast<uint64_t>(s.cond));
    return s.cond[0];
}

// A condition type's answer on a member: the authority is asked when the type's subject is the member's own. A type the table does not
// name asks too (the safe side) and writes one refuse line per type and session.
bool player_type(uint8_t type, uint32_t id) {
    if (type <= kTypeMax) return asks(kTypes[type].subject);
    State& s = st();
    if (!s.type_refused[type]) {
        s.type_refused[type] = true;
        refuse::say(kUnknownType, -1, "quest %u: condition type 0x%02x is not in the type table: asked of the authority", id, type);
    }
    return true;
}

const char* type_note(uint8_t type) { return type <= kTypeMax && kTypes[type].note ? kTypes[type].note : ""; }

enum class Kind : uint8_t { Ask, Skip };

// What a set from this return address (main +) stands for on a member.
Kind kind_of(::Ctx* c, uint64_t from, uint32_t id, uint8_t* type) {
    *type = 0;
    if (from == kStartPass || from == kClosePass) {
        *type = condition_type(c, id, from == kStartPass ? 1 : 0);
        return player_type(*type, id) ? Kind::Ask : Kind::Skip;
    }
    if (from == kTimerPass || from == kNewDay) return Kind::Skip;
    return Kind::Ask;   // 0x11d4a0, 0x11598c, or a caller not known: the authority checks its state and lists
}

}  // namespace

bool member_rules() { return link::standing() == link::Standing::Member; }

void set_flag(::Ctx* c, uint64_t s, uint32_t id) { guest::call(c, base() + kSetFlag, s, id, 1); }

void clear_flag(::Ctx* c, uint64_t s, uint32_t id) { guest::call(c, base() + kSetFlag, s, id, 0); }

int on_quest_flag(::Ctx* c) {
    State& s = st();
    if (!(c->x[2] & 1) || !member_rules()) return 0;
    const uint64_t story_obj = story();
    const uint32_t id = static_cast<uint32_t>(c->x[1]) & 0xffff;
    if (!story_obj || c->x[0] != story_obj || !quest_id(id)) return 0;
    const uint64_t from = c->x[30] - base();
    const uint8_t state = state_of(c, story_obj, id);
    uint8_t type = 0;
    const Kind kind = kind_of(c, from, id, &type);
    const uint32_t i = id - 1;
    if (kind == Kind::Skip) {
        if (s.logged_state[i] != state) {
            s.logged_state[i] = state;
            NXLOG_I(kTag, "Co-op quests: quest %u's step at state %u (from main+0x%llx, condition type %u) left to the authority", id, state,
                    static_cast<unsigned long long>(from), type);
            journal::Rec(journal::Area::Quest, "flag-decision")
                .in("id=%u state=%u by=main+0x%llx condition type=0x%02x", id, state, static_cast<unsigned long long>(from), type)
                .out("skipped: %s", from == kTimerPass ? "the list A timer is the authority's"
                                    : from == kNewDay  ? "the new day is the authority's"
                                                       : "the condition reads the shared world (or there is none): the authority's pass decides")
                .note("logged once per state");
        }
        return 1;   // the set does not run: the pump steps this quest only on the authority's states
    }
    const double now = qpc::seconds();
    const bool again = s.asked_state[i] == state && now - s.asked_at[i] < kAskEvery;
    if (!again) {
        if (s.asked_state[i] != state) {
            NXLOG_I(kTag, "Co-op quests: quest %u's step at state %u made here (from main+0x%llx, condition type %u%s%s), asked of the authority",
                    id, state, static_cast<unsigned long long>(from), type, type_note(type)[0] ? ": " : "", type_note(type));
            journal::Rec(journal::Area::Quest, "flag-decision")
                .in("id=%u state=%u by=main+0x%llx condition type=0x%02x", id, state, static_cast<unsigned long long>(from), type)
                .out("asked of the authority (an intent), the set itself skipped here")
                .note("logged once per state; asked again every %.0f s while it holds", kAskEvery);
        }
        s.asked_at[i] = now;
        s.asked_state[i] = state;
        intents::add(intents::Kind::QuestAsk, 0, id, state);
    }
    return 1;
}

bool valid_intent(const intents::Intent& it) { return quest_id(it.a) && it.b >= kListed && it.b <= kComplete; }

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    using intents::Verdict;
    const uint64_t story_obj = story(), ql = quest_lists();
    if (!story_obj || !ql) return {Verdict::Wait, 0, "the save is not there this frame"};
    const uint8_t here = state_of(c, story_obj, it.a);
    if (here > it.b) return {Verdict::Refused, 0, "the authority is past that state of the quest"};
    if (here < it.b) return {Verdict::Wait, 0, "the authority is not yet at that state of the quest"};
    if (!listed(ql, it.a, here)) return {Verdict::Wait, 0, "the quest is not in its state's list here yet"};
    if (guest::call(c, base() + kFlagOf, story_obj, it.a) & 1) return {Verdict::Done, 0, "its flag is set here already: the pump steps it"};
    set_flag(c, story_obj, it.a);
    NXLOG_I(kTag, "Co-op quests: quest %u at state %u moved on here for node %u (its ask)", it.a, here, it.origin);
    journal::Rec(journal::Area::Quest, "ask-answer").in("node=%u id=%u state=%u", it.origin, it.a, here).out("flag set here, the pump steps it");
    return {Verdict::Applied, 0, "flag set here, the pump steps it"};
}

void on_session_change() {
    State& s = st();
    std::memset(s.asked_state, 0, sizeof s.asked_state);
    std::memset(s.logged_state, 0, sizeof s.logged_state);
    std::memset(s.type_refused, 0, sizeof s.type_refused);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::quests

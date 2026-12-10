// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's shared creature requests (pkp_coop_internal.h). A creature's unique request (the requests
// app) is kept in each player's own save and the game never tells the others: only the player who talked to the creature saw it. Each
// process shares the requests its player has taken on or finished (ReqUnique), and every other member's app then lists them too.
//
// The game, 2.0.1 (unique requests; general, per-day requests are the game's own kind 6 replication and are not touched here):
//   save root + 0x6fabd9 + id * 4    the record of unique request id 1..200 (m_uniqueQuestHistoryVer2, saved): +0 state, +1 the
//                                    app's "new" badge, +2 progress, +3 flags. States: 1 waiting (the default), 2 offered, 3 taken
//                                    on, 4 fulfilled (waiting for the report talk), 5 done. The app lists a row by state 3 or 4 alone
//                                    (seen: a 3 written into a record listed it at once, with the creature and its text).
//   *(main + 0x3565160) = MU         the unique request manager: per id a 16-byte slot at MU + id * 16 (+0 u16 the bound
//                                    creature's actor handle, +2 u8 id) and one list per state; the frame update checks the
//                                    slots in the state 3 list (3 -> 4) and the report talk needs the creature's request
//                                    component to hold the id. A raw write moves no slot: kQueue(MU + 0x2c70, &slot) asks the
//                                    game to re-sort it by its record.
//   kTakeOn(MU, slot, 0)             the step "taken on" as the game re-applies it when the creature loads with a saved 3: writes
//                                    3, queues the slot, sets the component's id, checks the condition once. Returns at once
//                                    when the slot has no creature bound (handle bit 11 set or kind not 1..4).
//   the request component            a creature's actor (0x281360(*(*(main + 0x3483bd0)), &handle), its vt+0x1d8() true) has it
//                                    at vt+0x408() + 0x29a8; +0xc u32 its chara, +0x10 u8 the id the creature offers or holds (0:
//                                    none). The offer needs it free, the take-on step writes it whatever it held (0x61491c), the
//                                    report talk needs it to hold the id at 4, and the completion 0x618304 clears it (0x6183b0).
//                                    The request bubble is the kind 1 balloon of the creature's talk component, owner + 0x29c0
//                                    (0x618420); the completion takes it off with 0x3b1800(talk, 1) (0x618490).
//   the checker 0x613c9c (3 -> 4)    for the event types (+0x5d 7, 8, 9, 0x10, 0x1b, 0x26, 0x29, 0x2a: the event ids) it tests record
//                                    byte +3 bit 0 alone (0x613df4..0x613e14; type 0x25 after two actor checks), a bit an event
//                                    sets on the player's own record; a one-time scene a teammate already played may never set it
//                                    here.
//   general entries                  the creature's general (daily) request, 0x30 bytes per chara (< 0x41a, else entry 0), +8 its
//                                    state: save root + 0xc81488 on Cloud Island (stage 0x11), + 0x16f2af8 (the host's, mirrored)
//                                    on a visitor, + 0x22fef0 otherwise. The offer 0x6132b8 offers no unique id while it is 1..5.
//   data table slot 0x129 (#1081)    a row per character 1..0x1ff, read as the creature's load 0x61ccc0 reads it: *(row + 8) + 2
//                                    .. + 0x15 are the unique ids that creatures offers in that order, one at a time (its one
//                                    component; the load re-applies every saved 2, 3 or 4 of the list, the last one winning).
//   the bind gate 0x11435c(&handle)  the load 0x61ccc0, the unbind 0x61d1ac and the creature's own "have I a request" 0x3b5624 get
//                                    its chara from 0x61d068, whose first test (its only caller) is this: the handle is a resident
//                                    creature (0x286de4), the player is no visitor (game state +0x90 bit 2) and the stage is not
//                                    Cloud Island (0x77ecb0). So on a member no slot ever binds: no offer, no take-on (kTakeOn
//                                    returns at once) and no report talk. The hook answers on a member as the game does at home
//                                    (mapped first by a community contributor's link_story_coop gifts work).
// Rules on a receiver (the repo owner's call, 2026-11-20: requests are shared, one completion closes a request for the whole group
// and every member gets its reward once), so nothing is undone and no history is invented:
//   - another member's 3 or 4, and on the host also another member's 5 (that member's own history): a record here below 3 becomes
//     3 through the game's own take-on step (or 3 + the queue when the creature is not loaded here; it binds and re-applies when it
//     loads); the game's checker and the report talk do the rest;
//   - a close (the group's completion): on a member, the authority's 5 (its world is the group's: the host's own hand-in, or a
//     member's that the host closed); on the host, a member's hand-in (requests::close from pkp_coop_outcomes.cpp, which also
//     applies the world part once). The record here goes from any state 1..4 to 5 (+ the queue), and what the completion 0x618304
//     does for the creature is done too: its component let go (0x6183b0) and its request bubble taken off (0x618490), so no member
//     keeps the bubble or can hand the request in again. The reward is the completer's own run, shared: the items its report talk
//     gives (catch-up's Items) and the world part (pkp_coop_outcomes.cpp). A 5 from another member alone does not close it on a
//     member (it may be that member's own history; the authority's word follows a real hand-in). The host's close is sent at once.
//     The host credits each close it writes for a member's hand-in to that member (actor::credit, request): the content records
//     the 5 lets run (a polled record reading the request, the reward's follow-up scene) run for that member, and the world part
//     runs inside that member's actor scope (pkp_coop_actor.h). The hand-in's world part
//     (pkp_coop_outcomes.cpp) that waits for its creature waits here (await_creature), per id, and runs at this tick's safe moment
//     once the creature is bound and loaded here; it lives in memory for the session;
//   - an event id (derived, see derive()) is taken on only from another member's 4 or 5, and then with its event bit (+3 bit 0) set, so the
//     checker makes it 4 at once: its event may be a one-time scene of the shared world that this player never sees, and a 3
//     taken on from another member's 3 could stay 3 forever and keep the creature's other requests waiting here (the rule below).
//     A 3 here (taken on by this player, or by an older build) gets the bit from another member's 4 the same way (on the host
//     also from a 5; on a member a 5 alone changes nothing, so the bubble never comes back after the group's hand-in);
//   - a request that is also a story step (a story id, derived: the story is shared, so its effects run once): on a member, any other member's
//     5 closes it here too. On the host another member's 5 takes it on (as any request); the member's hand-in closes it;
//   - one request per creature at a time, as the game offers them: an id waits while another id of its creature (by the table, or
//     the same bound actor) is at 2..4 here, or while the creature has a general request (the offer's own rule), so the take-on step
//     never takes the component from a request in progress. Only a take-on waits: a request the player already holds is never
//     held back (its event bit and a story close go at once);
//   - own ids (requests the game binds to one player: the checker's owner gate 0x613d5c..0x613d9c needs the row's owner character's
//     friend record (save root + owner * 0x180 + 0x728) to hold this player's id) follow the rules above like every id: in a
//     session the gate reads the group's record and passes for any session player (the party identity row 0x613d94,
//     pkp_coop_party_self_table.inc), so every member can take one on and finish it, and its hand-in reaches the authority as any
//     other. They are still derived and logged by owner character, so a tester log names them. An older member still cannot
//     finish one (its gate is the game's); an older authority ignores a member's own id and refuses its report (logged there).
// A received state is kept (per id, the highest within a wait wins: a member that is behind never lowers it) and applied from the
// frame tick only while this player is in the group's world (the host, or a member with the visitor bit), can walk (no event,
// menu, autosave or load) and talks to no one, once the character table is read, at most kApplyPerTick ids a frame (a member's
// whole list comes at a join), a creature's ids in the order of its #1081 row.
// Each process reads its records every frame and sends a change when it sees one (one that could not be sent goes at the next
// frame), and its whole list of taken-on and finished requests every kAllEvery seconds and when it joins and at a member's pull,
// through the authority to every member.
// General requests are the game's own (one entry on the host, kind 6 replays its steps on every member, the bubble included), with
// two exceptions. The reward of the completion 0x6218e0(.., w2 rewards, w3 replay): 0x3bcdc0(0, &h, entry +0x14 item, +0x16 count)
// behind `tbz w20, #0` at 0x621c94, and item 0x1b1 x1 when entry +0x19 is set (0x621e3c), go to the talker alone (the replays pass
// w2 = 0); the talker's run shares them (catch-up's Items), read at the goal's site below (w20 = w2, x26 = the request component:
// +0xc chara, x24 the save root's pointer; straight line from there to 0x621c94). And the completion counts the town goal ("hand in
// requests", 0x618b00(CM) at 0x621bec, behind `cbz x0` at 0x621be8; w21 = w3 there) with no test of its own, so a replay counted it
// again on every process: the kind 6 reader's replay of the host's step on each member (0x620ba8, w3 = 1) and the host's apply of a member's
// step (0x62e0fc, w3 = 1). The talks pass w3 = 0 (0x62a404, 0x62ab90). The talker's own count is the group's: on the host it is
// the host's goal, on a member the game sends it to the host (CM frame 0x631020 -> 0x633150, RequestChallengeProgress; host
// handler 0x54fbc0 -> 0x54fd60). So in a session a replay skips the goal (x0 = 0 at 0x621be8) and each hand-in counts once.
// The cleaning count (save root + 0x4a4401, u8; unique request type 0x2c, branch 0x6142d0 of the checker: count >= the row's target,
// Lapras's request 128 asks for 80). Its two writers, 0x6520e0 (from the world's block set 0x137e20 and 0x651400) and 0x652880
// (from 0x9ca380), count a cleaning only offline: after IsOnline 0x207b0, `tbz w0, #0` (0x6522ec / 0x652940) goes to the count,
// and online it needs game state +0x11 bit 0 (layout::kStateOwnBag, clear in a session), so no cleaning in a session counted and
// the request waited forever. Past the gate: the stage (game state +0x18) must be 2, a skip counter (u32 main + 0x35659f4) is spent first,
// then count = min(count, 98) + 1. In a session the authority counts (w0 = 0 at the gate: the offline path), as the world the
// cleaning happened in is the authority's; a member keeps the game's skip (a second count of the same cleaning) and takes the
// authority's count as story record 8 (pkp_coop_records.cpp). A member's cleaning reaches the host as a world change, which the host
// applies through 0x137e20 (0x54a2a4 in the ChangeBlock apply 0x549d8c); whether that apply passes the old cell's sludge to the
// writer is not settled, so a member logs each cleaning its gate skipped (throttled) to show it against the host's count. A save
// that cleaned everything while nothing counted is repaired by pkp_coop_mud.cpp.
#include "core/pkp_coop_acting.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_linkhealth.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_strings.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

#include <algorithm>
#include <iterator>
#include <string>

#include <cstring>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::requests {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kStateKept{"requests.state_kept", journal::Area::Service, 30.0};

constexpr uint64_t kUnique = layout::kSaveUniqueRequests;   // save root + : the unique request records, 4 bytes each, by id
constexpr uint64_t kManager = 0x3565160; // main + : the unique request manager MU
constexpr uint64_t kSlotSize = 16;       // MU + id * : the id's slot
constexpr uint64_t kQueueList = 0x2c70;  // MU + : the re-sort queue
constexpr uint64_t kQueue = 0x6154c0;    // (list, &slot): queue a slot for the re-sort by its record
constexpr uint64_t kTakeOn = 0x614860;   // (MU, slot, talked): the step "taken on"
constexpr uint64_t kActors = 0x3483bd0;  // main + : -> the actor manager pointer
constexpr uint64_t kActorOf = 0x281360;  // (actors, &u16 handle): the actor, or 0
constexpr uint64_t kActorAlive = 0x1d8, kActorRequest = 0x408;   // actor vtable + : bool (), the request owner ()
constexpr uint64_t kRequestComp = 0x29a8, kTalkComp = 0x29c0;    // owner + : the request component, the talk component
constexpr uint64_t kBubbleOff = 0x3b1800;                        // (talk, kind): takes the creature's balloons of that kind off
constexpr uint32_t kRequestBubble = 1;
constexpr uint64_t kCompChara = 0xc, kCompId = 0x10;             // component + : its u32 chara, its u8 id
constexpr uint64_t kCharaTable = 0x129 * 8;              // data-table manager + 0x10 + : the table of slot 0x129, a row per character
constexpr uint32_t kCharaMax = 0x1ff;                    // characters 1..0x1ff
constexpr uint64_t kCharaIds = 2, kCharaIdsEnd = 0x16;   // *(row + 8) + : the ids the character offers, in its order
constexpr uint64_t kGeneralOwn = 0x22fef0, kGeneralMirror = 0x16f2af8, kGeneralCloud = 0xc81488;   // save root + : general entries
constexpr uint64_t kGeneralSize = 0x30, kGeneralState = 8;   // per chara; entry + : u8 state (0 none, 1..5 a request today)
constexpr uint64_t kGeneralReward = 0x14, kGeneralRewardCount = 0x16, kGeneralJuly = 0x19;   // entry + : u16 item, u8 count, u8 flag
constexpr uint16_t kJulyItem = 0x1b1;                        // the completion's second give while the July flag is set (0x621e28)
constexpr uint64_t kGoalChara = 0xc;                         // x26 at the goal's site (the request component) + : u32 chara
constexpr uint32_t kGeneralCount = 0x41a;                    // charas with an entry (another reads entry 0, as the game does)
constexpr uint8_t kCloudStage = 0x11;                        // game state stage: Cloud Island (0x77ecb0)
constexpr uint64_t kIsResident = 0x286de4;                   // (&u16 handle): bit 0, the handle is a resident creature's
constexpr uint64_t kRecFlags = 3;                            // record + : u8 flags
constexpr uint8_t kEventBit = 0x01;                          // flags: the event of an event-type request ran
// The three request id sets are read from the game's own tables at runtime (derive(), once, when the tables are loaded), not listed here.
//   story: the request is also a story step, one completion closes it for the group. The union of three sources: the mission table #1209
//   (slot 0x1a9, rows 1..200) rows whose u16 +2 (the story quest it closes) is not 0; the request ids the quest rows name (0x11e1bc over
//   quests 1..1000: close condition type 1, ready condition types 1 and 0x13, a0 & 0xff; WATERFALL-MOVE-RE.md); and 73 by the repo owner's
//   rule, not a table's: its state byte is read as story state (0x34b20, 0x4147c, 0x13aa20, 0x13aaf4 test 2..4 for the creature that offers
//   it), so a member must not stay at 4 after the group's 5 (STORY-RECORDS.md section 3). About 150 ids (owner, 2026-11-30).
//   own: the request row (#1557) +0x2c != 0 (u16 there: the owner character), the game binds it to one player; in a session the
//   party identity's owner gate row lets every player finish it, so it is shared as any id (the rules above). Kept for the log.
//   event: the request row +0x5d (the type) is 7, 8, 9, 0x10, 0x1b, 0x26, 0x29, 0x2a (the checker meets it by the record's event bit
//   alone) or 0x25 (id 171: two actor checks at 0x613f64, then the same bit test).
constexpr uint32_t kStoryExtra = 73;
constexpr uint64_t kMissionTable = 0x1a9 * 8;              // #1209: mission rows 1..200
constexpr uint64_t kMissionQuest = 2;                      // row + : u16 the story quest the request closes (0: none)
constexpr uint32_t kQuestMax = layout::kQuestWordCount;   // story quest ids 1..1000
constexpr uint8_t kCondRequestDone = 1, kCondRequestState = 0x13;   // condition types that name a unique request in a0
constexpr uint64_t kConditionOf = 0x11e1bc;                // (id, 0, set: 1 ready / 0 close, out[16]): out +0 the type, +2 the first arg
constexpr uint64_t kRowOwner = 0x2c, kRowType = 0x5d;      // request row + : u8 owner slot, u8 type
constexpr uint32_t kIdMax = layout::kUniqueRequestCount;   // ids 1..200
// The request row (#1557): the data-table manager's table at 0x1160 (slot 0x22c, the table at +0 while the manager holds fewer),
// row object +8 -> the row, or the default row *(main + 0x34845e8) when that is 0 (the checker 0x613ce4..0x613d58 and the completion
// 0x6184e8..0x618500 read it so).
constexpr uint64_t kRowTable = 0x1160;
constexpr uint64_t kDefaultRow = 0x34845e8;
constexpr int kCleanOnlineReg = 0;                         // the cleaning count's gate: w0, IsOnline's answer
constexpr double kCleanLogGap = 10.0;                      // a member's skipped-cleaning line, at most once per this many seconds
constexpr uint8_t kWaiting = 1, kOffered = 2, kTaken = 3, kFulfilled = 4, kDone = 5;
constexpr double kOfferHold = 30.0;   // a local offer (2) of the same creature holds a teammate's take-on this long at most
constexpr double kAllEvery = 10.0;       // the whole list again (a member that missed a change)
constexpr double kNoticeGap = 4.0;       // at most one line per this many seconds
constexpr unsigned kApplyPerTick = 4;    // received ids applied in one frame, at most

// A received state that waits for a safe moment.
struct Pending {
    uint8_t there = 0;    // the other member's state (0: nothing waits)
    uint8_t origin = 0;   // that member's node
    bool close = false;   // the group's completion: closed here (the rules above)
    bool logged = false;  // its wait for the creature was logged
    bool long_told = false;   // its kBusyLog line (naming what holds the creature) was written
    double busy_at = 0;   // its take-on waits for the creature since then (0: not)
};
constexpr double kBusyLog = 120.0;    // a take-on waiting this long for its creature gets a line naming what holds it (census B-W13)
constexpr double kWorldLog = 300.0;   // a world part waiting for its creature is logged this often (census B-W02)
constexpr uint32_t kGeneral = 0xffff; // busy_with: the creature's general request

// The authority: a member's finished request whose world part (pkp_coop_outcomes.cpp) waits for its creature to be bound and
// loaded here; the intent was retired at the close.
struct World {
    bool waits = false;
    uint8_t origin = 0;
    double since = 0;
    double told = 0;   // its last waits line (0: none yet)
};

struct State {
    uint8_t seen[kIdMax + 1] = {};   // per id: the state last read here (0: not read yet in this session)
    bool have_seen = false;          // the first read of a session only takes the baseline
    bool baseline_sent = false;      // the session's first list went out (until then a send is the baseline: no change lines)
    bool send_all = true;            // the whole list at the next read
    bool logged_giver = false;       // the bind gate's first member answer was logged
    double all_at = 0.0, line_at = -1e9;
    alignas(8) uint64_t slot_arg = 0;     // the queue's argument, holding the slot (guest-readable, outlives the call's frame)
    alignas(8) uint16_t handle_arg = 0;   // the actor lookup's argument: a handle
    Pending pending[kIdMax + 1] = {};   // per id: the highest received state not applied yet
    uint16_t chara[kIdMax + 1] = {};    // per id: the character that offers it (0: none known)
    uint8_t pos[kIdMax + 1] = {};       // per id: its place in that character's row
    uint8_t order[kIdMax] = {};         // the ids by (character, place): the order apply takes them in
    bool have_chara = false;            // the character table was read (game data: once)
    double clean_line_at = -1e9;        // a member: the last skipped-cleaning line
    unsigned clean_unlogged = 0;        // a member: cleanings skipped since that line
    World world[kIdMax + 1] = {};       // the authority, per id: the group's world part waits for the creature
    unsigned worlds = 0;                // ids whose world part waits
    std::string own_sent;               // the own ids at 3..5 this process's last send listed (logged when it changes)
    uint8_t own_told[kIdMax + 1] = {};  // per own id: 1 + the state here its last applied line named (0: none yet)
};
State& st() {
    static State s;
    return s;
}

// The id sets read from the game's tables (game data: read once, kept over reset()).
struct Derived {
    bool done = false;     // the sets below are read
    bool waited = false;   // the wait for the tables was logged
    bool story[kIdMax + 1] = {};
    bool own[kIdMax + 1] = {};
    uint16_t owner[kIdMax + 1] = {};   // per own id: the row's owner character (logged)
    bool event[kIdMax + 1] = {};
    alignas(8) uint8_t cond[0x20] = {};   // 0x11e1bc's out, guest-readable
};
Derived& ds() {
    static Derived d;
    return d;
}
bool is_story(uint32_t id) { return id >= 1 && id <= kIdMax && ds().story[id]; }
bool is_own(uint32_t id) { return id >= 1 && id <= kIdMax && ds().own[id]; }
bool is_event(uint32_t id) { return id >= 1 && id <= kIdMax && ds().event[id]; }

uint64_t records() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return r && guest::ok(r + kUnique, (kIdMax + 1) * 4) ? r + kUnique : 0;
}
uint8_t state_of(uint64_t recs, uint32_t id) { return guest::rd<uint8_t>(recs + id * 4); }
unsigned clean_count() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return r && guest::ok(r + layout::kSaveCleanCount, 1) ? guest::rd<uint8_t>(r + layout::kSaveCleanCount) : 0;
}

uint64_t manager() {
    const uint64_t mu = guest::rd<uint64_t>(base() + kManager);
    return mu && guest::ok(mu, kQueueList + 8) ? mu : 0;
}

// The game's re-sort of the slot by its record (x1: the address of a variable that holds the slot).
void queue(::Ctx* c, uint64_t mu, uint64_t slot) {
    State& s = st();
    s.slot_arg = slot;
    guest::call(c, base() + kQueue, mu + kQueueList, reinterpret_cast<uint64_t>(&s.slot_arg));
}

bool bound(uint64_t slot) {
    const uint16_t handle = guest::rd<uint16_t>(slot);
    const unsigned kind = handle >> 12;
    return !(handle & 0x800) && kind >= 1 && kind <= 4;
}

// The request owner of the creature bound to the slot (its components at kRequestComp and kTalkComp), found as the take-on step and
// the completion find it; 0 if none.
uint64_t owner_of(::Ctx* c, uint64_t slot) {
    State& s = st();
    if (!bound(slot)) return 0;
    const uint64_t got = guest::rd<uint64_t>(base() + kActors);
    const uint64_t actors = got && guest::ok(got, 8) ? guest::rd<uint64_t>(got) : 0;
    if (!actors) return 0;
    s.handle_arg = guest::rd<uint16_t>(slot);
    const uint64_t actor = guest::call(c, base() + kActorOf, actors, reinterpret_cast<uint64_t>(&s.handle_arg));
    if (!actor || !guest::ok(actor, 8)) return 0;
    const uint64_t vt = guest::rd<uint64_t>(actor);
    if (!(guest::call(c, guest::rd<uint64_t>(vt + kActorAlive), actor) & 1)) return 0;
    const uint64_t owner = guest::call(c, guest::rd<uint64_t>(vt + kActorRequest), actor);
    return owner && guest::ok(owner + kTalkComp, 0x20) && guest::ok(owner + kRequestComp + kCompId, 1) ? owner : 0;
}

uint64_t component(::Ctx* c, uint64_t slot) {
    const uint64_t owner = owner_of(c, slot);
    return owner ? owner + kRequestComp : 0;
}

// Takes request id on here as the game does when its creature loads with a saved 3.
void take_on(::Ctx* c, uint64_t recs, uint64_t mu, uint32_t id) {
    const uint64_t slot = mu + id * kSlotSize;
    guest::wr<uint8_t>(recs + id * 4, kTaken);   // first: the step then skips its first-offer branch (old state above 1)
    if (bound(slot)) guest::call(c, base() + kTakeOn, mu, slot, 0);
    else queue(c, mu, slot);
}

// Which character offers each id, from the character table once it is loaded (an id two characters list keeps the first).
void read_charas(::Ctx* c) {
    State& s = st();
    if (s.have_chara) return;
    const uint64_t mgr = tables::manager(base());
    if (!mgr || !tables::holds(mgr, kCharaTable)) return;
    s.have_chara = true;
    unsigned n = 0;
    for (uint32_t chara = 1; chara <= kCharaMax; ++chara) {
        const uint64_t row = tables::row(c, base(), kCharaTable, chara);
        const uint64_t ids = row && guest::ok(row + 8, 8) ? guest::rd<uint64_t>(row + 8) : 0;
        if (!ids || !guest::ok(ids, kCharaIdsEnd)) continue;
        for (uint64_t at = kCharaIds; at < kCharaIdsEnd; ++at) {
            const uint8_t id = guest::rd<uint8_t>(ids + at);
            if (id < 1 || id > kIdMax || s.chara[id]) continue;
            s.chara[id] = static_cast<uint16_t>(chara);
            s.pos[id] = static_cast<uint8_t>(at - kCharaIds);
            ++n;
        }
    }
    for (uint32_t id = 1; id <= kIdMax; ++id) s.order[id - 1] = static_cast<uint8_t>(id);
    std::stable_sort(std::begin(s.order), std::end(s.order), [&s](uint8_t a, uint8_t b) {
        return s.chara[a] != s.chara[b] ? s.chara[a] < s.chara[b] : s.pos[a] < s.pos[b];
    });
    NXLOG_I(kTag, "Co-op requests: %u requests have a known creature", n);
}

// The request row's record (#1557), as the checker reads it: row holder +8, or the default row; 0 if the tables are not there.
uint64_t row_record(::Ctx* c, uint32_t id) {
    const uint64_t holder = tables::row_or_first(c, base(), kRowTable, id);
    if (!holder || !guest::ok(holder + 8, 8)) return 0;
    const uint64_t rec = guest::rd<uint64_t>(holder + 8);
    return rec ? rec : guest::rd<uint64_t>(base() + kDefaultRow);
}

// The request id a quest condition names (types 1 and 0x13 over a0 & 0xff), 0 for any other condition.
uint32_t condition_request(::Ctx* c, uint32_t quest, uint32_t set) {
    Derived& d = ds();
    std::memset(d.cond, 0, sizeof d.cond);
    guest::call(c, base() + kConditionOf, quest, 0, set, reinterpret_cast<uint64_t>(d.cond));
    if (d.cond[0] != kCondRequestDone && d.cond[0] != kCondRequestState) return 0;
    const uint32_t id = static_cast<uint32_t>(d.cond[2] | (d.cond[3] << 8)) & 0xff;
    return id >= 1 && id <= kIdMax ? id : 0;
}

std::string id_list(const bool (&set)[kIdMax + 1]) {
    std::string out;
    for (uint32_t id = 1; id <= kIdMax; ++id)
        if (set[id]) out += (out.empty() ? "" : " ") + std::to_string(id);
    return out;
}

// Reads the story, own and event id sets from the game's tables, once they are loaded (the request rows #1557 and the mission rows
// #1209 sit in the data-table manager before the quest tables: the manager holds slot 0x22c when all of them are there). Called from
// the tick with a context; until it is done, nothing is shared or applied (the sets decide what is shared).
void derive(::Ctx* c) {
    Derived& d = ds();
    if (d.done || !c) return;
    const uint64_t mgr = tables::manager(base());
    if (!mgr || !tables::holds(mgr, kRowTable) || !row_record(c, 1)) {
        if (!d.waited) NXLOG_I(kTag, "Co-op requests: the id sets wait for the game's tables (manager %s)", mgr ? "there, tables short" : "not there");
        d.waited = true;
        return;
    }
    unsigned from_table = 0, from_quests = 0, rule = 0, own = 0, event = 0;
    for (uint32_t id = 1; id <= kIdMax; ++id) {
        const uint64_t rec = row_record(c, id);
        const uint64_t fallback = guest::rd<uint64_t>(base() + kDefaultRow);
        if (rec && rec != fallback && guest::ok(rec, kRowType + 1)) {   // an id with no row of its own reads the default row: skipped
            if (guest::rd<uint8_t>(rec + kRowOwner)) {
                d.own[id] = true;
                d.owner[id] = guest::rd<uint16_t>(rec + kRowOwner);
                ++own;
            }
            switch (guest::rd<uint8_t>(rec + kRowType)) {
                case 7: case 8: case 9: case 0x10: case 0x1b: case 0x25: case 0x26: case 0x29: case 0x2a:
                    d.event[id] = true;
                    ++event;
                    break;
                default: break;
            }
        }
        const uint64_t holder = tables::row(c, base(), kMissionTable, id);
        const uint64_t mission = holder && guest::ok(holder + 8, 8) ? guest::rd<uint64_t>(holder + 8) : 0;
        if (mission && guest::ok(mission + kMissionQuest, 2) && guest::rd<uint16_t>(mission + kMissionQuest)) {
            d.story[id] = true;
            ++from_table;
        }
    }
    for (uint32_t quest = 1; quest <= kQuestMax; ++quest) {
        for (uint32_t set = 0; set < 2; ++set) {
            const uint32_t id = condition_request(c, quest, set);
            if (!id || d.story[id]) continue;
            d.story[id] = true;
            ++from_quests;
        }
    }
    if (!d.story[kStoryExtra]) {
        d.story[kStoryExtra] = true;
        rule = 1;
    }
    d.done = true;
    unsigned story = 0;
    for (uint32_t id = 1; id <= kIdMax; ++id) story += d.story[id];
    NXLOG_I(kTag, "Co-op requests: story ids %u (table %u, quests %u, rule %u), own %u, event %u", story, from_table, from_quests, rule, own,
            event);
    NXLOG_I(kTag, "Co-op requests: story [%s]", id_list(d.story).c_str());
    NXLOG_I(kTag, "Co-op requests: own [%s]", id_list(d.own).c_str());
    for (uint32_t id = 1; id <= kIdMax; ++id)
        if (d.own[id])
            NXLOG_I(kTag, "Co-op requests: own request %u: owner character %u, state here %u (shared as any request: the owner gate "
                    "main+0x613d94 answers for the party)", id,
                    d.owner[id], records() ? state_of(records(), id) : 0);
    NXLOG_I(kTag, "Co-op requests: event [%s]", id_list(d.event).c_str());
}

// The character's general (daily) request entry as the game's 3-way select picks it here (0: no save or game state).
uint64_t general_entry(uint32_t chara) {
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!root || !guest::ok(game, layout::kStateStage + 1)) return 0;
    const bool cloud = guest::rd<uint8_t>(game + layout::kStateStage) == kCloudStage;
    const uint64_t entries = root + (cloud ? kGeneralCloud : (session_bits() & layout::kSessionVisitor) ? kGeneralMirror : kGeneralOwn);
    const uint64_t entry = entries + (chara < kGeneralCount ? chara * kGeneralSize : 0);
    return guest::ok(entry, kGeneralSize) ? entry : 0;
}

// The character has a general (daily) request here (state 1..5), read as the offer 0x6132b8 reads it before it offers a unique id.
bool general_busy(uint32_t chara) {
    const uint64_t entry = general_entry(chara);
    if (!entry) return false;
    const uint8_t state = guest::rd<uint8_t>(entry + kGeneralState);
    return state >= 1 && state <= 5;
}

// The creature that offers id is busy here: another of its ids (by the table, or the same bound actor) is offered, taken on or
// fulfilled (its component holds that one), or its loaded actor (the one the take-on step writes to) has a general request. An
// unbound slot is only queued, so the general check needs the actor's own chara; the #1081 key is another lookup (0x61d068).
// What holds it: the other id, kGeneral for its general request, 0 for nothing.
uint32_t busy_with(::Ctx* c, uint64_t recs, uint64_t mu, uint32_t id) {
    const State& s = st();
    const uint64_t slot = mu + id * kSlotSize;
    const bool is_bound = bound(slot);
    const uint16_t handle = guest::rd<uint16_t>(slot);
    for (uint32_t other = 1; other <= kIdMax; ++other) {
        if (other == id) continue;
        const bool same = (s.chara[id] && s.chara[other] == s.chara[id]) ||
                          (is_bound && guest::rd<uint16_t>(mu + other * kSlotSize) == handle);
        const uint8_t state = same ? state_of(recs, other) : 0;
        if (state >= kOffered && state <= kFulfilled) return other;
    }
    const uint64_t comp = component(c, slot);
    return comp && general_busy(guest::rd<uint32_t>(comp + kCompChara)) ? kGeneral : 0;
}

bool shared_here() { return (session_bits() & layout::kSessionOnline) && link::in_session(); }

// This player is in the group's world (the host, or a member once the visitor bit is set), can walk and talks to no one.
bool safe_now(bool in_game) {
    return link::in_group_world() && session::can_walk(in_game) && !talk::talking();
}

// Sends (u8 id, u8 state) for every id whose state rose to 3..5 since the last read, or (all) every id at 3..5. An id is marked
// seen once its change is sent (or is none to send); false: the send failed, and the same changes go at the next read.
bool share(uint64_t recs, bool all) {
    State& s = st();
    std::vector<uint8_t> pairs;
    uint8_t n = 0;
    std::string own_sent;
    for (uint32_t id = 1; id <= kIdMax; ++id) {
        const uint8_t state = state_of(recs, id);
        const bool rose = s.have_seen && state != s.seen[id];
        if (state < kTaken || state > kDone || !(all || rose)) {
            s.seen[id] = state;
            continue;
        }
        pairs.push_back(static_cast<uint8_t>(id));
        pairs.push_back(state);
        ++n;
        if (is_own(id))
            own_sent += (own_sent.empty() ? "" : ", ") + std::to_string(id) + " at " + std::to_string(state) + " (owner " +
                        std::to_string(ds().owner[id]) + ")";
    }
    s.have_seen = true;
    if (n && !link::share(wire::Type::ReqUnique, wire::Writer(link::self()).u8(n).bytes(pairs.data(), pairs.size()).take()))
        return false;
    for (uint8_t k = 0; k < n; ++k) {
        const uint8_t id = pairs[k * 2], state = pairs[k * 2 + 1];
        if (s.baseline_sent && s.seen[id] != state) NXLOG_I(kTag, "Co-op requests: request %u reached state %u here, shared", id, state);
        s.seen[id] = state;
    }
    if (!own_sent.empty() && own_sent != s.own_sent)
        NXLOG_I(kTag, "Co-op requests: own requests [%s] sent (%s list, node %u, %s)", own_sent.c_str(), all ? "whole" : "change",
                link::self(), link::acting_authority() ? "authority" : "member");
    if (all || !own_sent.empty()) s.own_sent = own_sent;   // a change send lists only what rose: it keeps the whole list's set
    s.baseline_sent = true;
    return true;
}

void line(const std::string& text) {
    State& s = st();
    const double now = qpc::seconds();
    if (now - s.line_at < kNoticeGap) return;
    s.line_at = now;
    notice::post(text);
}

// The state another member's state (or a close) gives a record at `here` (the rules above).
uint8_t target(uint32_t id, const Pending& p, uint8_t here) {
    const bool member = !link::acting_authority();
    if (p.close || (p.there == kDone && member && is_story(id))) return here >= kWaiting && here < kDone ? kDone : here;
    if (p.there == kDone && member) return here;   // another member's 5 alone: the authority's word closes it
    if (is_event(id) && p.there < kFulfilled) return here;
    return here >= kWaiting && here < kTaken ? kTaken : here;
}

// The record needs its event bit for the checker: an event id another member met, being taken on here or held at 3.
bool needs_event_bit(uint64_t recs, uint32_t id, uint8_t there, uint8_t here, uint8_t to, bool take) {
    const bool met = there == kFulfilled || (there == kDone && link::acting_authority());
    return is_event(id) && met && (take || (here == kTaken && to == here)) &&
           !(guest::rd<uint8_t>(recs + id * 4 + kRecFlags) & kEventBit);
}

// Applies up to kApplyPerTick of the waiting states, a creature's ids in its row's order; one notice line for them.
void apply(::Ctx* c, uint64_t recs) {
    State& s = st();
    const uint64_t mu = manager();
    if (!mu) return;
    read_charas(c);
    if (!s.have_chara) return;   // chara_busy needs it: without it a take-on could take a component in use
    unsigned applied = 0;
    int taken = -1, finished = -1, closed = -1;   // per kind of change: the node of its first (-1: none)
    for (uint32_t k = 0; k < kIdMax && applied < kApplyPerTick; ++k) {
        const uint32_t id = s.order[k];
        Pending& waiting = s.pending[id];
        if (!waiting.there) continue;
        const uint8_t here = state_of(recs, id);
        const uint8_t to = target(id, waiting, here);
        const bool take = here < kTaken && to == kTaken;   // only a take-on waits; a request held here is never held back
        uint32_t other = take ? busy_with(c, recs, mu, id) : 0;
        if (other && other != kGeneral && state_of(recs, other) == kOffered && waiting.busy_at != 0 &&
            qpc::seconds() - waiting.busy_at >= kOfferHold) {
            // Only offered here (2: never taken on): a lingering offer would hold the teammate's request for the session. Passed over;
            // the take-on writes the creature's component itself.
            NXLOG_W(kTag, "Co-op requests: request %u from node %u waited %.0f s on request %u, only offered here (state 2): taken on "
                    "over it", id, waiting.origin, qpc::seconds() - waiting.busy_at, other);
            other = 0;
        }
        if (other) {   // kept: taken on once the other is done here
            const double now = qpc::seconds();
            if (!waiting.logged)
                NXLOG_I(kTag, "Co-op requests: request %u at state %u on node %u waits, its creature has another one here", id,
                        waiting.there, waiting.origin);
            waiting.logged = true;
            if (waiting.busy_at == 0) waiting.busy_at = now;
            if (!waiting.long_told && now - waiting.busy_at >= kBusyLog) {
                waiting.long_told = true;
                if (other == kGeneral)
                    NXLOG_W(kTag, "Co-op requests: request %u from node %u still waits after %.0f s: its creature has a general request "
                            "here (kept)", id, waiting.origin, now - waiting.busy_at);
                else
                    NXLOG_W(kTag, "Co-op requests: request %u from node %u still waits after %.0f s: its creature holds request %u at "
                            "state %u here (kept)", id, waiting.origin, now - waiting.busy_at, other, state_of(recs, other));
            }
            continue;
        }
        if (is_own(id) && s.own_told[id] != here + 1) {   // once per state here: the whole list repeats every kAllEvery
            s.own_told[id] = static_cast<uint8_t>(here + 1);
            NXLOG_I(kTag, "Co-op requests: own request %u (owner character %u): node %u's state %u (%s) on node %u (%s), slot handle "
                    "0x%04x, state here %u -> %u%s", id, ds().owner[id], waiting.origin, waiting.there, waiting.close ? "close" : "no close",
                    link::self(), link::acting_authority() ? "authority" : "member", guest::rd<uint16_t>(mu + id * kSlotSize), here,
                    to, take ? ", taken on" : "");
        }
        if (to == here && waiting.there != here && !needs_event_bit(recs, id, waiting.there, here, to, take))
            refuse::say(kStateKept, waiting.origin, "request %u: node %u's state %u is not applied here (here %u, held for the rules: another member's 5 on a member, or an event below 4)",
                        id, waiting.origin, waiting.there, here);
        const Pending p = waiting;
        waiting = Pending{};
        const bool event_bit = needs_event_bit(recs, id, p.there, here, to, take);
        if (to == here && !event_bit) continue;
        ++applied;
        if (event_bit)   // before the take-on, whose condition check then makes it 4 at once; a 3 held here: the frame check does
            guest::wr<uint8_t>(recs + id * 4 + kRecFlags, guest::rd<uint8_t>(recs + id * 4 + kRecFlags) | kEventBit);
        if (take) {
            take_on(c, recs, mu, id);
        } else if (to != here) {
            const uint64_t slot = mu + id * kSlotSize;
            // The completion lets the component go and takes the bubble off (0x6183b0, 0x618490); a close does too.
            const uint64_t owner = owner_of(c, slot);
            if (owner && guest::rd<uint8_t>(owner + kRequestComp + kCompId) == id) {
                guest::wr<uint8_t>(owner + kRequestComp + kCompId, 0);
                guest::call(c, base() + kBubbleOff, owner + kTalkComp, kRequestBubble);
            }
            guest::wr<uint8_t>(recs + id * 4, to);
            queue(c, mu, slot);
            if (to == kDone && p.close && role() == CoopRole::Host && p.origin != link::self()) {
                actor::credit(actor::Domain::Request, id, actor::Cause{p.origin, actor::Why::Outcome, id, 0});
                NXLOG_I(kTag, "Co-op requests: request %u closed here for node %u's hand-in; the content records that read it now "
                        "run for that member", id, p.origin);
            }
        }
        // Ours now: not sent back as a change. The host's close is the group's word, sent at the next read.
        if (s.have_seen && !(p.close && link::acting_authority())) s.seen[id] = state_of(recs, id);
        NXLOG_I(kTag, "Co-op requests: request %u at state %u on node %u, %u here -> %u%s", id, p.there, p.origin, here, to,
                event_bit ? ", its event bit set" : "");
        int& first = to == kDone ? closed : take && p.there != kDone ? taken : finished;   // only the bit: it was listed already
        if (first < 0) first = p.origin;
    }
    if (taken >= 0) line(strings::fmt(base(), strings::Str::CoopRequestTaken, notice::name_of(static_cast<uint8_t>(taken))));
    else if (finished >= 0) line(strings::fmt(base(), strings::Str::CoopRequestFinished, notice::name_of(static_cast<uint8_t>(finished))));
    else if (closed >= 0) line(strings::get(base(), strings::Str::CoopRequestClosed));
}

// The authority: each member's finished request whose world part waits runs it once its creature is bound and loaded here.
void run_worlds(::Ctx* c) {
    State& s = st();
    if (!s.worlds || role() != CoopRole::Host) return;
    const uint64_t mu = manager();
    if (!mu) return;
    const double now = qpc::seconds();
    for (uint32_t id = 1; id <= kIdMax && s.worlds; ++id) {
        World& w = s.world[id];
        if (!w.waits) continue;
        if (now - (w.told ? w.told : w.since) >= kWorldLog) {
            w.told = now;
            NXLOG_W(kTag, "Co-op requests: request %u's world part for node %u still waits for its creature after %.0f s (kept until "
                    "the session ends)", id, w.origin, now - w.since);
        }
        if (!component(c, mu + id * kSlotSize)) continue;
        const char* how = nullptr;
        {
            const actor::Scope as(actor::Cause{w.origin, actor::Why::Outcome, id, 0});   // what its pieces queue is that member's
            const acting::ActingAs acts(acting::player_index(w.origin), "request world part", w.origin);
            how = outcomes::world_part(c, id, w.origin);
        }
        if (!how) continue;   // not loaded after all: still waits
        NXLOG_I(kTag, "Co-op requests: request %u's creature is loaded here %.0f s after node %u's hand-in: %s", id,
                qpc::seconds() - w.since, w.origin, how);
        w = World{};
        --s.worlds;
    }
}

// The session ends: the world parts that still wait are lost (memory only, as the intents were).
void drop_worlds(const char* why) {
    State& s = st();
    for (uint32_t id = 1; id <= kIdMax && s.worlds; ++id) {
        if (!s.world[id].waits) continue;
        NXLOG_W(kTag, "Co-op requests: request %u's world part for node %u never ran (its creature was not loaded here): %s", id,
                s.world[id].origin, why);
        s.world[id] = World{};
        --s.worlds;
    }
}

}  // namespace

int on_general_goal(::Ctx* c) {
    // w21 bit 0: the game's own replay of a step (the talks pass 0). Replays only run online; offline nothing changes.
    if (!(c->x[21] & 1)) {
        // The talker's own step: w20 bit 0, its reward is given here next (0x621c94), to this player alone. Shared in a session.
        if ((c->x[20] & 1) && link::in_session()) linkhealth::note(linkhealth::Note::GeneralStep);
        if (!(c->x[20] & 1) || !link::in_session() || !guest::ok(c->x[26] + kGoalChara, 4)) return 0;
        const uint64_t entry = general_entry(guest::rd<uint32_t>(c->x[26] + kGoalChara));
        if (!entry) return 0;
        catchup::share_give(guest::rd<uint16_t>(entry + kGeneralReward), guest::rd<uint8_t>(entry + kGeneralRewardCount));
        if (guest::rd<uint8_t>(entry + kGeneralJuly)) catchup::share_give(kJulyItem, 1);
        return 0;
    }
    if (!(session_bits() & layout::kSessionOnline) || !c->x[0]) return 0;
    c->x[0] = 0;
    linkhealth::note(linkhealth::Note::GeneralReplay);
    NXLOG_I(kTag, "Co-op requests: a general request's hand-in replayed here; its town goal counted on the process of the player who "
            "handed it in, skipped here");
    return 0;
}

int on_clean_count(::Ctx* c) {
    if (!(c->x[kCleanOnlineReg] & 1) || !link::in_session()) return 0;   // offline, or online outside a co-op session: the game's own
    if (link::is_authority()) {
        c->x[kCleanOnlineReg] = 0;   // the offline path: the cleaning is counted in the group's world
        NXLOG_I(kTag, "Co-op requests: a cleaning counted here for the group (count %u before it)", clean_count());
        return 0;
    }
    // A member: the game's skip stands (the authority's count is the group's, copied as story record 8).
    State& s = st();
    ++s.clean_unlogged;
    const double now = qpc::seconds();
    if (now - s.clean_line_at < kCleanLogGap) return 0;
    NXLOG_I(kTag, "Co-op requests: %u cleanings here not counted on this member (the authority counts the group's; count here %u)",
            s.clean_unlogged, clean_count());
    s.clean_line_at = now;
    s.clean_unlogged = 0;
    return 0;
}

int on_giver_check(::Ctx* c) {
    // The game's own session bits, as the world effects' skip: a member in the host's world, even before its channel is up.
    if (!link::visiting()) return 0;
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!guest::ok(game, layout::kStateStage + 1)) return 0;
    const bool resident = guest::call(c, base() + kIsResident, c->x[0]) & 1;
    c->x[0] = resident && guest::rd<uint8_t>(game + layout::kStateStage) != kCloudStage ? 1 : 0;
    State& s = st();
    if (c->x[0] && !s.logged_giver) {
        s.logged_giver = true;
        NXLOG_I(kTag, "Co-op requests: the creatures of the group's world bind this member's own requests");
    }
    return 1;   // the function returns x0
}

void on_unique_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    State& s = st();
    const uint8_t n = r.u8();
    if (!r.ok() || !shared_here()) return;
    for (uint8_t k = 0; k < n; ++k) {
        const uint8_t id = r.u8(), there = r.u8();
        if (!r.ok()) return;
        if (id < 1 || id > kIdMax || there < kTaken || there > kDone) continue;
        const bool group_close = there == kDone && !link::acting_authority() && origin == link::authority();
        Pending& p = s.pending[id];
        if (group_close) {   // the group's completion
            p.close = true;
            p.origin = origin;
        }
        if (there <= p.there) continue;   // the highest wins: a member that is behind never lowers it
        p.there = there;                  // a logged wait stays logged (the whole list comes every kAllEvery)
        p.origin = origin;
    }
}

void close(uint32_t id, uint8_t origin) {
    if (id < 1 || id > kIdMax || !link::acting_authority() || !shared_here()) return;
    Pending& p = st().pending[id];
    p.close = true;
    p.there = kDone;
    p.origin = origin;
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    const uint64_t recs = records();
    if (!recs || !shared_here()) return;
    derive(c);
    if (!ds().done) return;   // the id sets decide what is shared: nothing goes or applies before they are read
    if (c && safe_now(in_game)) {
        apply(c, recs);
        run_worlds(c);
    }
    const double now = qpc::seconds();
    const bool all = s.send_all || now - s.all_at >= kAllEvery;
    if (!share(recs, all) || !all) return;
    s.send_all = false;
    s.all_at = now;
}

void on_session_change() {
    State& s = st();
    std::memset(s.seen, 0, sizeof s.seen);
    std::memset(s.own_told, 0, sizeof s.own_told);
    s.own_sent.clear();
    std::fill(std::begin(s.pending), std::end(s.pending), Pending{});
    drop_worlds("the session changed");
    s.have_seen = false;
    s.baseline_sent = false;
    s.send_all = true;
}

void send_whole() { st().send_all = true; }

bool whole_due() { return st().send_all; }

void reset() { st() = State{}; }

uint64_t request_manager() { return manager(); }
uint64_t request_slot(uint32_t id) {
    const uint64_t mu = manager();
    return mu && id >= 1 && id <= kIdMax ? mu + id * kSlotSize : 0;
}
uint64_t request_component(::Ctx* c, uint64_t slot) { return component(c, slot); }
uint8_t request_state(uint32_t id) {
    const uint64_t recs = records();
    return recs && id >= 1 && id <= kIdMax ? state_of(recs, id) : 0;
}
uint64_t request_row(::Ctx* c, uint32_t id) { return row_record(c, id); }
bool story_request(uint32_t id) { return is_story(id); }

void await_creature(uint32_t id, uint8_t origin) {
    State& s = st();
    if (id < 1 || id > kIdMax || role() != CoopRole::Host) return;
    World& w = s.world[id];
    if (!w.waits) ++s.worlds;
    w = World{true, origin, qpc::seconds(), 0};
    NXLOG_I(kTag, "Co-op requests: request %u's world part for node %u waits for its creature to be bound and loaded here (%u wait)",
            id, origin, s.worlds);
}

bool world_waits(uint32_t id) { return id >= 1 && id <= kIdMax && st().world[id].waits; }

}  // namespace nxrt::games::pkp::coop::requests

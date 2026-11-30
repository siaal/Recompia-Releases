// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's contents scenes (pkp_coop_internal.h; RE: modding-docs coop-v2/KYOGRE-BEACH-RE.md).
// A content record's "play scene" command (2000, 0x12b544(cmd): scene u16 at cmd +4) queues the scene's event with 0x2e6ce0, and the
// event queue 0x45d5a0 drops it when it cannot take it now (the same event queued or running, a stage-change request below phase 5
// (0x92210 on GM+0x3bb600), the bit-13 player test, no free queue slot). The command does not look: the record counts as run, and a
// record of mode 0 runs once (0x134b80 takes it out of its list, its saved progress says done). So a refused scene is lost for good,
// saved with it. Kyogre's arc: content 151 (quest 122) queues the beach scene 150 once, when the player stands at
// the beach (its NPCs give their talks right there); without scene 150 quest 122 (close: scene 150 ended) stays 3 and quest 60
// (Kyogre's talk) never comes.
//   0x12b544 (entry hook): a scene not played yet in this save is remembered. Every kEvery seconds at a safe moment (in the group's
//   world, can walk, no talk, slot 0's runner idle, no stage-change request) the game's own 0x12b544 is called again for it, until
//   the scene is played (its played bit, 0x117650) or its event is seen past its start (slot 0's runner in states 1..5); the queue
//   drops a second copy while one is queued or running. Dropped on a stage change or after kGiveUp seconds. A scene routed to this
//   member (pkp_coop_scenes_route.cpp) has its first try at once and is given up after kRoutedTries starts (the authority plays it).
//   A lost-scene row asked with Polled (below) gets kPolledTries starts, where a start that waited for a busy holder does not count
//   (the kForceAfter last resort and kGiveUp bound it instead). Such a row's scene let go of unplayed after at least one counted
//   start (its starts or kGiveUp spent, not a stage change) is given up: its row does not ask for it again until the row's
//   condition stops holding (the box left, the quest's area left, the quest moved on). Any other ask let go of (Retry, Routed, or
//   a Polled one that never made a counted start) is only logged.
//   A queued scene's start can abort too: the runner's setup 0x476100 and its start state 0x47bf80 end the event (+0xc = 6) when one
//   of its characters is held by another player (Link Play's event ownership: a teammate's talk with the professor, or a teammate's
//   own scene with him). Its record is gone all the same, so a scene seen running only at its start is not done. The hold is fair
//   only while the holder is busy with that character: a talk (the talk lock's table, pkp_coop_talk.cpp) or a running event of its
//   own (SceneHolds, pkp_coop_scenes.cpp). So at each retry's start, for the characters it does not hold:
//     none busy elsewhere, never seen busy   from the kQuickTries-th retry (~9 s) its start takes them ("not busy");
//     one busy elsewhere                     it waits until none is, then kGrace more ("ended"), then takes them;
//     asked for again kForceAfter seconds    it takes them whatever the holder does ("last resort").
//   Taken as the authority takes a free one:
//   0x4774e8 (midhook, in 0x476100)   `tbz w28, #0`: w28 = every character of the event is ready, x19 = the runner. Taken only when
//                                     every actor is in the world, none it does not hold is a player and requests are under 4
//   0x47bfe4 (midhook, in 0x47bf80)   `and w24, w24, w0`: w0 = the IsMine answer (vt+0x478) of the character whose u16 id is at x20
//                                     (0 when it is not in the world), x19 = the runner. Only a character in the world is taken.
//   Saves where it was lost already: a quest at 3 whose scene was lost is given it again when the record's own condition from its
//   content's data holds (kLost: any session player where the record asked, the press it waited for, or the scene before it
//   played), in the quest's own area. Run on the authority only, like a quest step. A box or after row is asked with Polled, and
//   once its scene was given up it is not asked again while its condition keeps holding: a start that aborts for a character not
//   in the authority's world (Held::Other, no take) would otherwise repeat every kEvery for kGiveUp, then again kSettle after each
//   give-up. Once the condition breaks the row is released and may ask again (one bounded try per stay in the box or the area).
//   A press row is asked once per press (the press is its bound). Members run no content record (pkp_coop_memberhold.cpp), so
//   a polled record the authority's save spent long ago is asked by nobody: content 467 record 1 (mode 0, polled, condition
//   AND{AND{}}: scene 1335, event 1714, quest 358 at 3 in stage 3; sync-overhaul IMPL-4d-polled.md deviation 5,
//   IMPL-4e-lostrow.md) is such an after row. Why a save keeps it lost: 0x134b80 takes a finished record out of its list through
//   0x132f00, which keeps only a mode-1 record (rec +0x10 == 1), whatever its 2000 command's queue did (0x12b544 is void), and
//   its saved progress says done; the retry above lives in memory only (dropped at a stage change, after kGiveUp, at a
//   quit, and missing on builds before it), so a refusal it did not outlast stays in the save.
//   A lost "scene ended" notice (When::Ended; modding-docs coop-v2/wave-1127/RIDGES-RE.md sections 6 and 8, sync-overhaul
//   RE-6c-repairs.md case 3 mode A): condition 0x3fc is true only inside the kind-2 notifier's call, so a record waiting on it
//   whose scene ended while its content was not armed (its quest not at 3 yet) or on a member before the notice relay never runs.
//   The three town chains of the walking character: content 125 (quest 96, scene 2651), 345 (276, 2652), 515 (406, 2653), each
//   record 4 the only listener of its scene. While that record is still listed in the ended list (SC + 0x8d0e0), its scene played
//   and the quest's close scene did not, the game's own notifier 0x1356b8(SC, scene) is posted once more (the authority, its
//   gate open: intents::post_block). A record that ran is unlinked, so a healthy save never matches.
// An area gate refused by a content (modding-docs coop-v2/sync-overhaul/RE-NS-moretodo.md): a record that waits for a gate's press
// (its kind-14 notice, a = 461, b = the gate object) takes the press and plays a one-line scene, so the gate's go-through 0x7b0690
// returns after 0x7659c8 and the gate entry 0x7b0d80, where co-op asks the group, never runs. The records test the presser's own
// save: content 349 (quest 280, gate object 1015) record 6 `trainer level >= 4, story flag 8 clear` -> scene 1333 ("more to do in
// <stage 3>"), record 2 -> 191 ("more things to do in this town"), records 1 / 5 `trainer level <= 3` -> 2033, 405; content 522
// (quest 413, gate object 1014) record 3 `trainer level >= 4, story flag 7 clear` -> 888 ("more to do in <stage 2>"), records
// 1 / 2 -> 2033, 405. The records are mode 1 (kept): they run on every press. A failed prerequisite never blocks the group, and the
// group travels together: each of these scenes is told to travel (kGateRefusals), which lets it play and then asks the group about
// the gate the player pressed that frame.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::contents {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kCurrentEvent = 0x2946d0;  // (slot) -> u16 the event slot's runner plays now (1..0x18ff), else none
constexpr uint64_t kSceneTable = 0x300;       // the data-table manager: the scene table (row u16 +0x1a its event)
constexpr uint64_t kSceneEvent = 0x1a;
constexpr uint64_t kPlayedFlags = 0x4a2cec;   // save root +: the played-scene bits (m_playedContentsSkitFlag)
constexpr uint64_t kStageRequest = 0x3bb600;  // game state: the stage-change request (u32 +0 phase, +4 kind); 0x92210 refuses events
                                              // without flag bit 4 while the phase is below 5 (slot 0 kind 0xf excepted)
constexpr uint32_t kEventMax = 0x18ff;
constexpr double kFirst = 3.0;                // the first retry after the refusal
constexpr double kEvery = 3.0;
constexpr double kGiveUp = 600.0;
constexpr uint32_t kQuickTries = 3;           // retries before a start takes characters nobody is busy with (~9 s)
constexpr uint32_t kRoutedTries = kQuickTries + 2;   // a routed scene's starts before it goes back to the authority (~15 s)
constexpr uint32_t kPolledTries = kQuickTries + 3;   // a box or after lost-scene row: six starts, the 3rd..6th take (~18 s)
constexpr uint32_t kNoLimit = 0xffffffffu;           // given up after kGiveUp only
constexpr double kGrace = 2.0;                // after the holder's talk or scene ended (seen free this long)
constexpr double kForceAfter = 180.0;         // the last resort: asked for again this long, its start takes its characters
constexpr uint64_t kRunners = 0x35650f8;      // main + : -> the event runners, one per slot (0x2010 each); slot 0 first
constexpr uint64_t kRunNow = 8;               // u32: the runner's state (0 start, 1 wait, 2 setup, 3 script, 4 end, 5 callback, 6..8 end)
constexpr uint64_t kRunEvent = 0x10;          // u16: the runner's event
constexpr uint64_t kActors = 0x3483bd0;       // main + : -> the actor manager
constexpr uint64_t kActorOf = 0x281360;       // (actors, &u16 actor id): the actor, or 0
constexpr uint64_t kOwnerOf = 0x468;          // actor vt: the owner's net index (0xff free)
constexpr uint64_t kIsMine = 0x478;           // actor vt: this process holds it (0x27f958)
constexpr uint64_t kRunActors = 0x1a88, kRunActorCount = 0x1a90;   // the event's u16 actor ids (pointer, count)
constexpr uint64_t kRunRequests = 0x1ab0;     // u32: 0x476100 refuses the start at 4 or more
constexpr size_t kMax = 8;
constexpr size_t kGivenUpMax = 64;            // scenes given up this session, kept at most
constexpr uint64_t kSceneEnded = 0x1356b8;    // (SC, scene 1..0xbb7): the "scene ended" notice, kind 2 on SC + 0x8d0e0
constexpr uint32_t kWalkMax = 4096;           // a contents list's records walked at most
constexpr uint16_t kRecQueued = 2;            // record u16 +0x2c bit 1: queued to run

constexpr double kSettle = 5.0;              // a lost scene's condition held this long: the game's own record had its chance
constexpr double kPressWait = 300.0;         // a press is looked at within this long (the first safe moment after kSettle; a
                                             // press no record took opens the PC's menu first)

// A scene a mode-0 record queued once and that was lost in a save already: the quest that waits on it (state 3), the scene, and the
// record's condition besides that: the player in a box (cells, x / z half-open, y any), a use of an object (its 0x51e notice: object
// kind and use category, on the authority), with the area's Environment Level at least level, and the scenes that must or must
// not have played. Ended: the scene's "ended" notice is posted again instead (the header), while record `record` of content
// `content` still waits on it in the ended list.
enum class When : uint8_t { InBox, Press, After, Ended };
struct Lost {
    uint32_t quest, scene;
    When when;
    int16_t x0, z0, x1, z1;    // InBox
    uint16_t object, use;      // Press
    uint8_t level;             // 0: none
    uint16_t after[2];         // After, Ended: one of these played
    uint16_t none[3];          // none of these played (0: unused)
    uint16_t content;          // Ended: the content and its record that listens for the scene's end
    uint32_t record;
};
constexpr Lost kLost[] = {
    // Content 151 (#7249) record 9: `3000 (1000, -1, 1162)..(1035, -1, 1222) -> 2000 scene 150` (quest 122).
    {122, 150, When::InBox, 1000, 1162, 1035, 1222, 0, 0, 0, {0, 0}, {150, 0, 0}, 0, 0},
    // Content 131 (#7229, quest 102) record 5: `!ran 3, 51e (0xaa9 the PC, 0x1e2), 86b >= 3 -> 2000 scene 278`. Record 3 takes the
    // same press for scene 352 (when its parent 2 is live) and blocks record 5 once it ran, lost or not; record 6 follows on either.
    {102, 278, When::Press, 0, 0, 0, 0, 0xaa9, 0x1e2, 3, {0, 0}, {278, 352, 353}, 0, 0},
    // Content 131 record 6: `OR{3fc scene 278 ended, 3fc scene 352 ended} -> 2000 scene 353` (polled). Scene 353 closes quests 102
    // and 15.
    {102, 353, When::After, 0, 0, 0, 0, 0, 0, 0, {278, 352}, {353, 0, 0}, 0, 0},
    // Content 467 record 1: mode 0, polled list, `AND{AND{}} -> 2000 scene 1335` (event 1714, quest 358 in stage 3). No condition but
    // the quest at 3 in its area: on a save whose authority spent the record, nothing else asks for it (members run no records).
    {358, 1335, When::After, 0, 0, 0, 0, 0, 0, 0, {0, 0}, {1335, 0, 0}, 0, 0},
    // The walking character's town chains, record 4 `3fc scene N ended` of each (then record 1 `AND{ran 4, ran 5} -> dc3`): content
    // 125 (#7223, quest 96, closes on 2656), 345 (#7406, quest 276, closes on 2657), 515 (#7499, quest 406, closes on 2658).
    {96, 2651, When::Ended, 0, 0, 0, 0, 0, 0, 0, {2651, 0}, {2656, 0, 0}, 125, 4},
    {276, 2652, When::Ended, 0, 0, 0, 0, 0, 0, 0, {2652, 0}, {2657, 0, 0}, 345, 4},
    {406, 2653, When::Ended, 0, 0, 0, 0, 0, 0, 0, {2653, 0}, {2658, 0, 0}, 515, 4},
};
constexpr size_t kLostCount = sizeof kLost / sizeof kLost[0];

// The refusal and hint scenes of the area gates' content records (the header): content 349 (gate object 1015) records 6 (1333),
// 2 (191), 1 / 5 (2033, 405), content 522 (gate object 1014) records 3 (888), 1 / 2 (2033, 405).
constexpr uint16_t kGateRefusals[] = {1333, 888, 191, 2033, 405};

struct Pending {
    uint32_t scene;
    uint16_t event;
    uint8_t stage;
    double at, next;
    uint32_t tries;
    double busy_at, free_at;   // a held character last seen busy elsewhere / seen free since (0: not yet)
    uint8_t logged;            // the branches logged (Branch bits)
    Ask how;                   // how it was asked for: the starts it gets (most_tries)
    uint32_t waited, waited_try;   // Polled: the starts that waited for a busy holder (not counted), the last one counted
};

// The starts this retry makes for a scene before it is given up, by how it was asked for.
uint32_t most_tries(Ask how) {
    switch (how) {
    case Ask::Routed: return kRoutedTries;
    case Ask::Polled: return kPolledTries;
    case Ask::Retry: break;
    }
    return kNoLimit;
}

enum Branch : uint8_t { kWaits = 1, kNotBusy = 2, kEnded = 4, kLastResort = 8 };

struct State {
    std::vector<Pending> pending;
    bool replaying = false;   // our own call of the command: not remembered again
    double pressed[kLostCount] = {};   // a Press row's object was used here at (0: not since it was looked at)
    double held[kLostCount] = {};      // a row's condition seen holding since (0: not holding)
    double posted[kLostCount] = {};    // an Ended row's notice was posted at (0: not yet)
    std::vector<uint16_t> given_up;    // box / after rows' scenes let go of unplayed: not asked again while the row holds
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

bool played(uint32_t scene) {
    const uint64_t root = save_root();
    const uint64_t at = root + kPlayedFlags + (scene >> 3);
    return !root || !guest::ok(at, 1) || (guest::rd<uint8_t>(at) & (1u << (scene & 7)));
}

uint8_t quest_state(uint32_t id) {
    const uint64_t root = save_root();
    const uint64_t at = root + layout::quest_word(id);
    return root && guest::ok(at, 2) ? static_cast<uint8_t>(guest::rd<uint16_t>(at)) : 0;
}

// The scene's event (scene table row +0x1a), as 0x12b544 reads it; 0 when there is none.
uint16_t scene_event(::Ctx* c, uint32_t scene) {
    const uint64_t mgr = guest::rd<uint64_t>(base() + layout::kTables);
    if (!mgr || !guest::ok(mgr + layout::kTableCount, 4)) return 0;
    const uint64_t off = guest::rd<uint32_t>(mgr + layout::kTableCount) > kSceneTable / 8 ? kSceneTable : 0;
    const uint64_t holder = guest::table_lookup<5>(c, guest::rd<uint64_t>(mgr + 0x10 + off), scene);
    const uint64_t row = holder && guest::ok(holder + 8, 8) ? guest::rd<uint64_t>(holder + 8) : 0;
    if (!row || !guest::ok(row + kSceneEvent, 2)) return 0;
    const uint16_t ev = guest::rd<uint16_t>(row + kSceneEvent);
    return static_cast<uint16_t>(ev - 1) < kEventMax ? ev : 0;
}

}  // namespace

// The stage-change request refuses the scene now (0x92210(GM+0x3bb600, 0), the test 0x45d5a0 makes for these events).
bool stage_request(uint32_t* phase, uint32_t* kind) {
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!game || !guest::ok(game + kStageRequest, 8)) return false;
    *phase = guest::rd<uint32_t>(game + kStageRequest);
    *kind = guest::rd<uint32_t>(game + kStageRequest + 4);
    return *phase < 5 && *kind != 0xf;
}

namespace {

// Slot 0's runner is past its start with this event: the start did not abort (0x47bf80 and 0x476100 end it at +0xc = 6).
bool started(uint16_t event) {
    const uint64_t got = base() + kRunners;
    const uint64_t run = guest::ok(got, 8) ? guest::rd<uint64_t>(got) : 0;
    if (!event || !run || !guest::ok(run + kRunEvent, 2)) return false;
    const uint32_t now = guest::rd<uint32_t>(run + kRunNow);
    return guest::rd<uint16_t>(run + kRunEvent) == event && now >= 1 && now <= 5;
}

// The remembered scene whose event this runner starts, on one of our retries; nullptr otherwise.
Pending* retried(uint64_t runner) {
    if (!link::in_session() || !runner || !guest::ok(runner + kRunEvent, 2)) return nullptr;
    const uint16_t event = guest::rd<uint16_t>(runner + kRunEvent);
    for (Pending& p : st().pending)
        if (p.event && p.event == event && p.tries >= 1) return &p;
    return nullptr;
}

uint64_t actor_of(::Ctx* c, uint64_t id) {
    const uint64_t got = guest::rd<uint64_t>(base() + kActors);
    const uint64_t actors = got && guest::ok(got, 8) ? guest::rd<uint64_t>(got) : 0;
    const uint64_t actor = actors && guest::ok(id, 2) ? guest::call(c, base() + kActorOf, actors, id) : 0;
    return actor && guest::ok(actor, 8) && guest::ok(guest::rd<uint64_t>(actor) + kIsMine, 8) ? actor : 0;
}

// The runner's characters this process does not hold. Other: the refusal has another cause (an actor id it tests, kinds 1..4 as
// 0x476100 skips the others, not in the world; a player held elsewhere; 4 or more requests). Busy: another member is in a talk or
// a scene with one of them. Idle otherwise. *held = the busy one, else the first held id (0: none).
enum class Held { Idle, Busy, Other };
Held characters(::Ctx* c, uint64_t runner, uint64_t* held) {
    *held = 0;
    if (!guest::ok(runner + kRunRequests, 4) || guest::rd<uint32_t>(runner + kRunRequests) >= 4) return Held::Other;
    const uint64_t list = guest::rd<uint64_t>(runner + kRunActors);
    const uint64_t count = guest::rd<uint64_t>(runner + kRunActorCount);
    if (count > 64 || (count && !guest::ok(list, count * 2))) return Held::Other;
    bool busy = false;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t id = list + i * 2;
        const uint32_t v = guest::rd<uint16_t>(id);
        const uint32_t kind = v >> 12;
        if ((v & 0x800) || kind < 1 || kind > 4) continue;
        const uint64_t actor = actor_of(c, id);
        if (!actor) return Held::Other;
        if (guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kIsMine), actor) & 1) continue;
        if (kind == 1) return Held::Other;
        const uint32_t key = talk::character_key(c, id);
        if (!busy && (talk::held_elsewhere(key) || scenes::held_elsewhere(key))) {
            busy = true;
            *held = id;
        }
        if (!*held) *held = id;
    }
    return busy ? Held::Busy : Held::Idle;
}

void log_branch(::Ctx* c, Pending& p, Branch b, uint64_t id) {
    if (p.logged & b) return;
    p.logged |= b;
    uint32_t owner = 0xff;
    const uint64_t actor = id ? actor_of(c, id) : 0;
    if (actor)
        owner = static_cast<uint32_t>(guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kOwnerOf), actor)) & 0xff;
    const char* what = b == kWaits     ? "the holder is in a talk or a scene with it; waits for that to end"
                       : b == kNotBusy ? "the holder is not busy with it; its start takes it"
                       : b == kEnded   ? "the holder's talk or scene with it ended; its start takes it"
                                       : "last resort after the long wait; its start takes it whatever the holder does";
    NXLOG_I(kTag, "Co-op contents: scene %u (event %u), refused %u times in %.0f s: character 0x%04x is held by %u: %s", p.scene,
            p.event, p.tries, qpc::seconds() - p.at, id ? guest::rd<uint16_t>(id) : 0, owner, what);
}

// This retry's start takes the characters another player holds (the header's three branches).
bool take_now(::Ctx* c, Pending& p, uint64_t runner) {
    uint64_t id = 0;
    const Held h = characters(c, runner, &id);
    if (h == Held::Other || !id) return false;   // the game's abort stands (or nothing is held)
    const double now = qpc::seconds();
    if (h == Held::Busy) {
        p.busy_at = now;
        p.free_at = 0.0;
    } else if (p.free_at == 0.0) {
        p.free_at = now;
    }
    Branch b = kWaits;
    if (now - p.at >= kForceAfter) b = kLastResort;
    else if (h == Held::Idle && p.busy_at == 0.0 && p.tries >= kQuickTries) b = kNotBusy;
    else if (h == Held::Idle && p.busy_at != 0.0 && now - p.free_at >= kGrace) b = kEnded;
    if (b == kWaits) {
        if (h == Held::Busy) log_branch(c, p, b, id);
        if (h == Held::Busy && p.how == Ask::Polled && p.waited_try != p.tries) {   // a fair hold: this start does not count
            p.waited_try = p.tries;
            ++p.waited;
        }
        return false;
    }
    log_branch(c, p, b, id);
    return true;
}

void remember(::Ctx* c, uint32_t scene, const char* why, Ask how = Ask::Retry) {
    State& s = st();
    for (const Pending& p : s.pending)
        if (p.scene == scene) return;
    if (s.pending.size() >= kMax) return;
    const double now = qpc::seconds();
    const bool routed = how == Ask::Routed;
    s.pending.push_back(Pending{scene, scene_event(c, scene), stage_here(), now, routed ? now : now + kFirst, 0, 0.0, 0.0, 0, how,
                                0, 0});
    uint32_t phase = 0, kind = 0;
    const bool refused = stage_request(&phase, &kind);
    const uint32_t most = most_tries(how);
    char limit[64] = "until it plays";
    if (most != kNoLimit) std::snprintf(limit, sizeof limit, "at most %u times", most);
    NXLOG_I(kTag,
            "Co-op contents: scene %u (event %u) %s; it is asked for again %s (now: talking %d, slot 0 plays event %u, "
            "stage-change request phase %d kind %u%s)",
            scene, s.pending.back().event, why, limit, talk::talking() ? 1 : 0, current_event(c), static_cast<int>(phase), kind,
            refused ? ", refuses it" : "");
}

// The game's own command, with a command record on the scratch stack (free at the frame tick).
void play(::Ctx* c, uint32_t scene) {
    State& s = st();
    const uint64_t sp = (c->x[31] - 0x100) & ~uint64_t{0xf};
    guest::wr<uint32_t>(sp + 0x10, 2000);
    guest::wr<uint32_t>(sp + 0x10 + layout::kPlaySceneCmdScene, scene);
    s.replaying = true;
    guest::call(c, base() + layout::kPlayScene, sp + 0x10, 0, 0, 0, 0, sp);
    s.replaying = false;
}

// Any session player stands in the row's box (the authority asks for the group, as the condition 0xbb8 itself now does).
bool in_box(const Lost& l) {
    const int16_t box[6] = {l.x0, -1, l.z0, l.x1, -1, l.z1};   // no y test
    return party::anyone_in_box(box);
}

bool asked(uint32_t scene) {
    for (const Pending& p : st().pending)
        if (p.scene == scene) return true;
    return false;
}

bool given_up(uint32_t scene) {
    for (const uint16_t s : st().given_up)
        if (s == scene) return true;
    return false;
}

// A given-up row whose condition stopped holding: its scene may be asked for again the next time it holds.
void release(uint32_t scene) {
    std::vector<uint16_t>& g = st().given_up;
    for (size_t i = 0; i < g.size(); ++i)
        if (g[i] == scene) {
            g.erase(g.begin() + static_cast<std::ptrdiff_t>(i));
            NXLOG_I(kTag, "Co-op contents: scene %u released (its row's condition stopped holding); asked again when it holds",
                    scene);
            return;
        }
}

// The lost-scene row of this scene (not an Ended row: those ask for no scene); nullptr when there is none.
const Lost* lost_row(uint32_t scene) {
    for (const Lost& l : kLost)
        if (l.scene == scene && l.when != When::Ended) return &l;
    return nullptr;
}

// The retry lets go of a remembered scene that did not play (its starts or kGiveUp spent). Only a lost-scene row's own ask
// (Polled, rescue) that made a counted start is given up (its row waits until its condition breaks); any other is only logged.
void give_up(const Pending& p, const char* why) {
    State& s = st();
    NXLOG_I(kTag, "Co-op contents: scene %u %s after %u starts, %u of them waiting for a busy holder", p.scene, why, p.tries,
            p.waited);
    const Lost* l = lost_row(p.scene);
    if (p.how != Ask::Polled || p.tries == p.waited || !l) return;
    if (!given_up(p.scene) && s.given_up.size() < kGivenUpMax) s.given_up.push_back(static_cast<uint16_t>(p.scene));
    journal::Rec(journal::Area::Event, "lost scene")
        .in("quest=%u state=%u scene=%u event=%u starts=%u waited=%u after %.0f s", l->quest, quest_state(l->quest), p.scene,
            p.event, p.tries, p.waited, qpc::seconds() - p.at)
        .refused("%s; not asked for again until its condition stops holding", why);
}

// The row's scene state: one of after played (or no such need), none of none played or asked for already.
bool scenes_say_lost(const Lost& l) {
    bool after = !l.after[0];
    for (const uint16_t s : l.after) after = after || (s && played(s));
    if (!after) return false;
    for (const uint16_t s : l.none)
        if (s && (played(s) || asked(s))) return false;
    return true;
}

// A listed record (0: none) queued to run: +0x2c bit 1, set by the notifier's match 0x133020 and cleared again by the notifier
// when the run queue 0x1350c0 refuses it (it then unlinks a one-shot record through 0x132f00); the scheduler's tick runs it later.
bool queued(uint64_t rec) {
    return rec && guest::ok(rec + layout::kContentsRecState, 2) &&
           (guest::rd<uint16_t>(rec + layout::kContentsRecState) & kRecQueued);
}

// The row's whole condition but the press itself (the authority, in the group's world): the quest waits, in its own area, at the
// level, and the scenes say lost.
bool holds(::Ctx* c, const Lost& l, uint8_t here) {
    if (quest_state(l.quest) != 3 || (guest::call(c, base() + layout::kQuestStage, l.quest) & 0xff) != here) return false;
    if (l.level && (guest::call(c, base() + layout::kLevelOf, here) & 0xff) < l.level) return false;
    if (l.when == When::InBox && !in_box(l)) return false;
    if (l.when == When::Ended) {
        const uint64_t rec = listed(layout::kContentsEndedList, l.content, l.record);
        if (!rec || queued(rec)) return false;   // it ran (unlinked: healthy) or is queued to run
    }
    return scenes_say_lost(l);
}

uint64_t scheduler() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return gm && guest::ok(gm + layout::kContentsScheduler, 8) ? guest::rd<uint64_t>(gm + layout::kContentsScheduler) : 0;
}

// An Ended row held: its scene's "ended" notice once more, at most once per kPressWait (a post the record did not take is not
// repeated every frame), only while the scheduler's gate is open (a closed gate drops the notice silently).
void post_ended(::Ctx* c, size_t i, double now) {
    State& s = st();
    const Lost& l = kLost[i];
    if (s.posted[i] != 0.0 && now - s.posted[i] < kPressWait) return;
    const uint64_t sc = scheduler();
    if (!sc || intents::post_block(c)) return;
    s.posted[i] = now;
    guest::call(c, base() + kSceneEnded, sc, l.scene);
    // The notifier 0x1353a0 runs nothing itself: a matched record stays listed, queued (bit 1) until the scheduler's tick runs it;
    // one the queue refused is unlinked unrun. Taken = listed and queued.
    const uint64_t rec = listed(layout::kContentsEndedList, l.content, l.record);
    const bool taken = queued(rec);
    journal::Rec(journal::Area::Sync, "save repair")
        .in("quest %u=3, scene %u played, close scene %u not; content %u record %u still waits on its end", l.quest, l.scene,
            static_cast<unsigned>(l.none[0]), static_cast<unsigned>(l.content), l.record)
        .out("posted the scene's ended notice (0x1356b8): record %s", taken ? "queued to run" : rec ? "still waiting" : "dropped")
        .expect("the record is queued to run")
        .ok(taken);
}

// Saves where a one-shot record's scene was lost already: one row a frame, at the retry's safe moment.
void rescue(::Ctx* c, uint8_t here, double now) {
    State& s = st();
    for (size_t i = 0; i < kLostCount; ++i) {
        const Lost& l = kLost[i];
        if (l.when == When::Press) {
            if (s.pressed[i] == 0.0 || now - s.pressed[i] < kSettle) continue;
            const bool stale = now - s.pressed[i] >= kPressWait;
            s.pressed[i] = 0.0;   // one look per press
            if (quest_state(l.quest) != 3) continue;   // the usual case: nothing waits on this press
            const bool lost = !stale && holds(c, l, here);
            journal::Rec rec(journal::Area::Event, "lost scene");
            rec.in("quest=%u state=%u object=0x%x use=0x%x scene=%u", l.quest, quest_state(l.quest), l.object, l.use, l.scene);
            if (lost) {
                rec.out("asked for again").expect("the record's scene, which this save lost");
                remember(c, l.scene, "was lost in this save (the quest still waits on it; the record's press came again)");
                return;
            }
            rec.out(stale ? "no safe moment in time" : "not needed: the record ran, or its condition is not met");
            continue;
        }
        const bool holding = holds(c, l, here);
        if (l.when != When::Ended && given_up(l.scene)) {   // given up: not again while its condition keeps holding
            if (!holding) release(l.scene);
            s.held[i] = 0.0;
            continue;
        }
        if (!holding) {
            s.held[i] = 0.0;
            continue;
        }
        if (s.held[i] == 0.0) s.held[i] = now;
        if (now - s.held[i] < kSettle) continue;
        s.held[i] = 0.0;
        if (l.when == When::Ended) {
            post_ended(c, i, now);
            continue;   // nothing asked for: the next row may still run this frame
        }
        journal::Rec(journal::Area::Event, "lost scene")
            .in("quest=%u state=3 scene=%u", l.quest, l.scene)
            .out("asked for again, at most %u starts that did not wait for a busy holder", kPolledTries)
            .expect("the record's scene, which this save lost");
        remember(c, l.scene, "was lost in this save (quest is still waiting on it)", Ask::Polled);
        return;
    }
}

bool gate_refusal(uint32_t scene) {
    for (const uint16_t s : kGateRefusals)
        if (s == scene) return true;
    return false;
}

}  // namespace

uint16_t current_event(::Ctx* c) {
    const uint16_t ev = static_cast<uint16_t>(guest::call(c, base() + kCurrentEvent, 0));
    return static_cast<uint16_t>(ev - 1) < kEventMax ? ev : 0;
}

uint64_t listed(uint64_t list, uint16_t content, uint32_t record) {
    const uint64_t sc = scheduler();
    const uint64_t l = sc + list;
    if (!sc || !guest::ok(l, layout::kContentsListCount + 4)) return 0;
    const uint32_t n = guest::rd<uint32_t>(l + layout::kContentsListCount);
    uint64_t node = guest::rd<uint64_t>(l + layout::kContentsListFirst);
    for (uint32_t i = 0; i < n && i < kWalkMax && node && node != l; ++i) {
        if (!guest::ok(node, layout::kContentsNodeNext + 8)) return 0;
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
            return rec;
    }
    return 0;
}

int on_play_scene(::Ctx* c) {
    State& s = st();
    if (s.replaying || !link::in_session() || !c->x[0] || !guest::ok(c->x[0] + layout::kPlaySceneCmdScene, 4)) return 0;
    const uint32_t scene = guest::rd<uint32_t>(c->x[0] + layout::kPlaySceneCmdScene) & 0xffff;
    if (gate_refusal(scene)) travel::on_gate_refused(c, scene, scene_event(c, scene));   // its records run on every press: played or not
    // The game's own test refuses these; a played scene is a replay.
    if (scene - 1 >= layout::kPlaySceneMax || played(scene)) return 0;
    remember(c, scene, "was queued by a content");
    return 0;   // the game's code runs: most of the time the queue takes it
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c || !link::in_session() || !story::world_started()) {
        s = State{};
        return;
    }
    const double now = qpc::seconds();
    const uint8_t here = stage_here();
    const uint16_t running = current_event(c);
    for (size_t i = 0; i < s.pending.size();) {
        const Pending& p = s.pending[i];
        const bool done = played(p.scene) || started(p.event);
        if (done || p.stage != here) {
            NXLOG_I(kTag, "Co-op contents: scene %u %s after %u retries", p.scene,
                    done ? "is playing or played" : "dropped (the stage changed)", p.tries);
            s.pending.erase(s.pending.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (now - p.at >= kGiveUp) {
            give_up(p, "given up after the long wait");
            s.pending.erase(s.pending.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
    uint32_t phase = 0, kind = 0;
    if (!session::can_walk(in_game) || talk::talking() || running || stage_request(&phase, &kind)) return;   // not now
    for (size_t i = 0; i < s.pending.size(); ++i) {
        Pending& p = s.pending[i];
        if (now < p.next) continue;
        if (p.tries - p.waited >= most_tries(p.how)) {   // its last start is seen not past its start, the runner idle: given back
            if (p.how == Ask::Routed)   // handed back, not given up: the authority plays it
                NXLOG_I(kTag, "Co-op contents: scene %u given back after %u starts (a routed scene: the authority plays it)",
                        p.scene, p.tries);
            else
                give_up(p, "given up (its starts spent)");
            s.pending.erase(s.pending.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
        p.next = now + kEvery;
        ++p.tries;
        play(c, p.scene);
        return;   // one a frame
    }
    // Saves where the scene was lost already (the authority: the group's quest).
    if (link::is_authority()) rescue(c, here, now);
}

void ask_scene(::Ctx* c, uint32_t scene, const char* why, Ask how) {
    if (scene - 1 >= layout::kPlaySceneMax || played(scene)) return;
    remember(c, scene, why, how);
}

bool scene_played(uint32_t scene) { return played(scene); }
uint16_t event_of(::Ctx* c, uint32_t scene) { return scene - 1 < layout::kPlaySceneMax ? scene_event(c, scene) : 0; }
bool asking(uint32_t scene) { return asked(scene); }
bool playing(uint16_t event) { return started(event); }

void on_object_used(uint16_t object, uint16_t use) {
    if (!link::is_authority()) return;
    State& s = st();
    for (size_t i = 0; i < kLostCount; ++i)
        if (kLost[i].when == When::Press && kLost[i].object == object && kLost[i].use == use) s.pressed[i] = qpc::seconds();
}

int on_scene_take(::Ctx* c) {
    if (c->x[28] & 1) return 0;   // every character is ready: the game's own start
    Pending* p = retried(c->x[19]);
    if (!p || !take_now(c, *p, c->x[19])) return 0;
    c->x[28] |= 1;
    return 0;
}

int on_scene_start(::Ctx* c) {
    if (c->x[0] & 1) return 0;    // this character is ours (or the game's own answer)
    Pending* p = retried(c->x[19]);
    const uint64_t id = c->x[20];
    if (!p || !guest::ok(id, 2)) return 0;
    const uint32_t kind = guest::rd<uint16_t>(id) >> 12;
    if (kind < 2 || kind > 4) return 0;   // a player is never taken
    if (!actor_of(c, id) || !take_now(c, *p, c->x[19])) return 0;   // not in the world: the game's abort
    c->x[0] = 1;
    return 0;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::contents

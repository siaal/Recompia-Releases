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
//   drops a second copy while one is queued or running. Dropped on a stage change or after kGiveUp seconds.
//   A lost scene asked with Polled (below) gets kPolledTries starts, where a start that waited for a busy holder does not count
//   (the kForceAfter last resort and kGiveUp bound it instead). Such a scene let go of unplayed after at least one counted start (its
//   starts or kGiveUp spent, not a stage change) is given up with a journal line; the reconcile asks once per area entry. Any other ask let
//   go of (Retry, or a Polled one that never made a counted start) is only logged.
//   A queued scene's start can abort too: the runner's setup 0x476100 ends the event (+0xc = 6) when one of its characters is held
//   by another player (Link Play's event ownership, which a member's setup answers from our claims, pkp_coop_charown.h: a teammate's
//   talk with the professor, or a teammate's own scene with him). Its record is gone all the same, so a scene seen running only at its start is not done. The hold is fair
//   only while the holder is busy with that character: a talk (the talk lock's table, pkp_coop_talk.cpp) or a running event of its
//   own (SceneHolds, pkp_coop_scenes.cpp). So at each retry's start, for the characters it does not hold:
//     none busy elsewhere, never seen busy   from the kQuickTries-th retry (~9 s) its start takes them ("not busy");
//     one busy elsewhere                     it waits until none is, then kGrace more ("ended"), then takes them;
//     asked for again kForceAfter seconds    it takes them whatever the holder does ("last resort").
//   Taken as the authority takes a free one:
//   0x4774e8 (midhook, in 0x476100)   `tbz w28, #0`: w28 = every character of the event is ready, x19 = the runner. Taken only when
//                                     every actor is in the world, none it does not hold is a player and requests are under 4. On
//                                     a member the claims' answer (pkp_coop_charown.cpp) comes first; this take is the last word.
//   Saves where it was lost already (a one-shot record's scene spent without playing, a notice a listed record waited on never
//   posted, a walk lost): pkp_coop_reconcile.cpp reads the game's own records and asks for such a scene with ask_scene (Polled: the
//   retry above, given up after kPolledTries counted starts), once per area entry, on the authority (its save's records). Why a save keeps a scene lost: 0x134b80 takes a finished
//   record out of its list through 0x132f00, which keeps only a mode-1 record (rec +0x10 == 1), whatever its 2000 command's queue did
//   (0x12b544 is void), and its saved progress says done; the retry above lives in memory only (dropped at a stage change, after
//   kGiveUp, at a quit, and missing on builds before it), so a refusal it did not outlast stays in the save.
// A member plays the scenes of its own records (the record claims). The limit (sync-overhaul RE-Q3-Q4-Q6-scenes.md Q6): on a
// member a scene's script runs as a visitor, and a command whose visitor branch leaves out a host-only step loses it there (0x4e:
// a building's completion; pkp_coop_builddone.cpp raises its kind-23 notice on the authority). kVisitorJudged holds the scenes
// judged from their scripts to lose nothing so (IMPL-4c-routed.md: the tool and the rule, once the routed set); any other scene a
// member's record plays gets one warning line per scene and session, and plays all the same.
// An area gate refused by a content (modding-docs coop-v2/sync-overhaul/RE-NS-moretodo.md): a record that waits for a gate's press
// (its kind-14 notice, a = 461, b = the gate object) takes the press and plays a one-line scene, so the gate's go-through 0x7b0690
// returns after 0x7659c8 and the gate entry 0x7b0d80, where co-op asks the group, never runs. The records test the presser's own
// save (content 349, gate object 1015: scenes 1333, 191, 2033, 405; content 522, gate object 1014: 888, 2033, 405) and are mode 1
// (kept): they run on every press. A failed prerequisite never blocks the group, and the group travels together, so every scene a
// record plays within kTakenWindow of a press that a record took (pkp_coop_travel.cpp's gate_press_taken: the midhook at 0x7b06fc
// sees the bit) is told to travel, whatever its id (no scene list): it plays, and then the group is asked about the gate the player
// pressed (RE-Q17-Q22.md Q18).
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <iterator>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::contents {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kFull{"contents.full", journal::Area::Event, 10.0};
constexpr refuse::Reason kAllDropped{"contents.all_dropped", journal::Area::Event, 10.0};
constexpr uint64_t kCurrentEvent = 0x2946d0;  // (slot) -> u16 the event slot's runner plays now (1..0x18ff), else none
constexpr uint64_t kSceneTable = 0x300;       // the data-table manager: the scene table (row u16 +0x1a its event)
constexpr uint64_t kSceneEvent = 0x1a;
constexpr uint64_t kSceneFlag = 0x20;        // the row's byte 0x2e6ce0 tests (!= 1 sets the queue record's bit 20, KYOGRE-BEACH-RE); its meaning for repeats is not known
constexpr uint64_t kPlayedFlags = 0x4a2cec;   // save root +: the played-scene bits (m_playedContentsSkitFlag)
constexpr uint64_t kStageRequest = 0x3bb600;  // game state: the stage-change request (u32 +0 phase, +4 kind); 0x92210 refuses events
                                              // without flag bit 4 while the phase is below 5 (slot 0 kind 0xf excepted)
constexpr uint32_t kEventMax = 0x18ff;
constexpr double kFirst = 3.0;                // the first retry after the refusal
constexpr double kEvery = 3.0;
constexpr double kGiveUp = 600.0;
constexpr uint32_t kQuickTries = 3;           // retries before a start takes characters nobody is busy with (~9 s)
constexpr uint32_t kPolledTries = kQuickTries + 3;   // a lost scene of the reconcile: six starts, the 3rd..6th take (~18 s)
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
    case Ask::Polled: return kPolledTries;
    case Ask::Retry: break;
    }
    return kNoLimit;
}

enum Branch : uint8_t { kWaits = 1, kNotBusy = 2, kEnded = 4, kLastResort = 8, kAborts = 16 };

// The scenes judged safe to play as a visitor (the rule above, applied to every content file by the script in IMPL-4c-routed.md).
constexpr uint16_t kVisitorJudged[] = {
    12, 13, 16, 33, 38, 79, 80, 81, 92, 97, 107, 108, 110, 123, 124, 126, 132, 149, 155, 162, 163, 165, 168, 241, 242, 246, 247,
    272, 500, 503, 522, 603, 608, 613, 614, 684, 743, 772, 834, 840, 846, 869, 911, 918, 1148, 1149, 1163, 1168, 1184, 1194, 1328,
    1329, 1759, 1760, 1763, 1765, 1766, 1767, 1769, 1771, 1773, 1780, 1794, 1809, 1826, 1827, 1867, 1868, 1875, 1893, 1895, 1972,
    2095, 2218, 2227, 2255, 2256, 2304, 2321, 2365,
};
static_assert(std::is_sorted(std::begin(kVisitorJudged), std::end(kVisitorJudged)), "kVisitorJudged is searched by halves");
constexpr size_t kWarnedMax = 256;

struct State {
    std::vector<Pending> pending;
    std::vector<uint16_t> warned;      // a member: scenes off kVisitorJudged said this session
    bool replaying = false;   // our own call of the command: not remembered again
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

// The scene's row in the scene table, or 0.
uint64_t scene_row(::Ctx* c, uint32_t scene) {
    const uint64_t mgr = guest::rd<uint64_t>(base() + layout::kTables);
    if (!mgr || !guest::ok(mgr + layout::kTableCount, 4)) return 0;
    const uint64_t off = guest::rd<uint32_t>(mgr + layout::kTableCount) > kSceneTable / 8 ? kSceneTable : 0;
    const uint64_t holder = guest::table_lookup<5>(c, guest::rd<uint64_t>(mgr + 0x10 + off), scene);
    return holder && guest::ok(holder + 8, 8) ? guest::rd<uint64_t>(holder + 8) : 0;
}

// The scene's event (scene table row +0x1a), as 0x12b544 reads it; 0 when there is none.
uint16_t scene_event(::Ctx* c, uint32_t scene) {
    const uint64_t row = scene_row(c, scene);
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
// 0x476100 skips the others, not in the world; a player held elsewhere; 4 or more requests), *why says which and *held is that
// character (0: none). Busy: another member is in a talk or a scene with one of them. Idle otherwise. *held = the busy one, else
// the first held id (0: none).
enum class Held { Idle, Busy, Other };
Held characters(::Ctx* c, uint64_t runner, uint64_t* held, const char** why = nullptr) {
    const char* unused = nullptr;
    const char*& cause = why ? *why : unused;
    *held = 0;
    cause = "4 or more requests on the runner";
    if (!guest::ok(runner + kRunRequests, 4) || guest::rd<uint32_t>(runner + kRunRequests) >= 4) return Held::Other;
    const uint64_t list = guest::rd<uint64_t>(runner + kRunActors);
    const uint64_t count = guest::rd<uint64_t>(runner + kRunActorCount);
    cause = "its character list is not readable";
    if (count > 64 || (count && !guest::ok(list, count * 2))) return Held::Other;
    cause = nullptr;
    bool busy = false;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t id = list + i * 2;
        const uint32_t v = guest::rd<uint16_t>(id);
        const uint32_t kind = v >> 12;
        if ((v & 0x800) || kind < 1 || kind > 4) continue;
        const uint64_t actor = actor_of(c, id);
        if (!actor) {
            *held = id;
            cause = "the character is not in this world";
            return Held::Other;
        }
        if (guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kIsMine), actor) & 1) continue;
        if (kind == 1) {
            *held = id;
            cause = "the character is a player held by another process";
            return Held::Other;
        }
        const uint32_t key = talk::character_key(c, id);
        if (!busy && (talk::holder_elsewhere(key) >= 0 || scenes::holder_elsewhere(key) >= 0)) {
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

// A start that aborts and is not taken (the game's abort stands): once per scene, the character, its holder and why.
void log_abort(::Ctx* c, Pending& p, uint64_t id, const char* why) {
    if (p.logged & kAborts) return;
    p.logged |= kAborts;
    const uint64_t actor = id ? actor_of(c, id) : 0;
    const uint32_t owner =
        actor ? static_cast<uint32_t>(guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kOwnerOf), actor)) & 0xff : 0xff;
    const uint32_t chara = id && guest::ok(id, 2) ? guest::rd<uint16_t>(id) : 0;
    NXLOG_I(kTag, "Co-op contents: scene %u (event %u), start %u aborts: character 0x%04x (holder %u, 0xff none or not in the "
            "world): %s; not taken (logged once per scene)", p.scene, p.event, p.tries, chara, owner, why ? why : "?");
}

// This retry's start takes the characters another player holds (the header's three branches).
bool take_now(::Ctx* c, Pending& p, uint64_t runner) {
    uint64_t id = 0;
    const char* why = nullptr;
    const Held h = characters(c, runner, &id, &why);
    if (h == Held::Other) log_abort(c, p, id, why);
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
    if (s.pending.size() >= kMax) {
        refuse::say(kFull, -1, "scene %u (%s) is not remembered: %zu scenes wait already; it is lost until a record asks for it again", scene, why,
                    s.pending.size());
        return;
    }
    const double now = qpc::seconds();
    s.pending.push_back(Pending{scene, scene_event(c, scene), stage_here(), now, now + kFirst, 0, 0.0, 0.0, 0, how, 0, 0});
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

bool asked(uint32_t scene) {
    for (const Pending& p : st().pending)
        if (p.scene == scene) return true;
    return false;
}

// The retry lets go of a remembered scene that did not play (its starts or kGiveUp spent). Only a lost scene's own ask (Polled) that
// made a counted start is journalled; any other is only logged.
void give_up(const Pending& p, const char* why) {
    NXLOG_I(kTag, "Co-op contents: scene %u %s after %u starts, %u of them waiting for a busy holder", p.scene, why, p.tries,
            p.waited);
    if (p.how != Ask::Polled || p.tries == p.waited) return;
    journal::Rec(journal::Area::Event, "lost scene")
        .in("scene=%u event=%u starts=%u waited=%u after %.0f s", p.scene, p.event, p.tries, p.waited, qpc::seconds() - p.at)
        .refused("%s; not asked for again in this area entry", why);
}

// A member's record plays a scene whose script was not judged for a visitor: one line per scene and session.
void warn_visitor(uint32_t scene) {
    if (std::binary_search(std::begin(kVisitorJudged), std::end(kVisitorJudged), static_cast<uint16_t>(scene))) return;
    std::vector<uint16_t>& w = st().warned;
    if (std::find(w.begin(), w.end(), scene) != w.end() || w.size() >= kWarnedMax) return;
    w.push_back(static_cast<uint16_t>(scene));
    NXLOG_W(kTag, "Co-op contents: scene %u plays here, on a member, as a visitor: its script was not judged for a visitor (a "
            "host-only step of it may not happen; RE-Q3-Q4-Q6 Q6). Logged once per scene and session", scene);
}

}  // namespace

uint16_t current_event(::Ctx* c) {
    const uint16_t ev = static_cast<uint16_t>(guest::call(c, base() + kCurrentEvent, 0));
    return static_cast<uint16_t>(ev - 1) < kEventMax ? ev : 0;
}

int on_play_scene(::Ctx* c) {
    State& s = st();
    if (s.replaying || !link::in_session() || !c->x[0] || !guest::ok(c->x[0] + layout::kPlaySceneCmdScene, 4)) return 0;
    const uint32_t scene = guest::rd<uint32_t>(c->x[0] + layout::kPlaySceneCmdScene) & 0xffff;
    if (travel::gate_press_taken()) travel::on_gate_refused(c, scene, scene_event(c, scene));   // its records run on every press: played or not
    // The game's own test refuses these; a played scene is a replay.
    if (scene - 1 >= layout::kPlaySceneMax || played(scene)) return 0;
    if (link::visiting() && !link::is_authority()) warn_visitor(scene);
    remember(c, scene, "was queued by a content");
    return 0;   // the game's code runs: most of the time the queue takes it
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c || !link::in_session() || !story::world_started()) {
        if (!s.pending.empty())
            refuse::say(kAllDropped, -1, "%zu waiting scenes dropped: %s (first: scene %u)", s.pending.size(),
                        !c ? "no context" : !link::in_session() ? "not in a session" : "the world has not started", s.pending.front().scene);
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
            give_up(p, "given up (its starts spent)");
            s.pending.erase(s.pending.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
        p.next = now + kEvery;
        ++p.tries;
        play(c, p.scene);
        return;   // one a frame
    }
}

void ask_scene(::Ctx* c, uint32_t scene, const char* why, Ask how) {
    if (scene - 1 >= layout::kPlaySceneMax || played(scene)) return;
    remember(c, scene, why, how);
}

bool scene_played(uint32_t scene) { return played(scene); }
int scene_flag(::Ctx* c, uint32_t scene) {
    const uint64_t row = scene - 1 < layout::kPlaySceneMax ? scene_row(c, scene) : 0;
    return row && guest::ok(row + kSceneFlag, 1) ? guest::rd<uint8_t>(row + kSceneFlag) : -1;
}
bool scene_known(uint32_t scene) {
    const uint64_t root = save_root();
    return scene - 1 < layout::kPlaySceneMax && root && guest::ok(root + kPlayedFlags + (scene >> 3), 1);
}
uint16_t event_of(::Ctx* c, uint32_t scene) { return scene - 1 < layout::kPlaySceneMax ? scene_event(c, scene) : 0; }
bool asking(uint32_t scene) { return asked(scene); }
bool playing(uint16_t event) { return started(event); }

int on_scene_take(::Ctx* c) {
    if (c->x[28] & 1) return 0;   // every character is ready: the game's own start
    Pending* p = retried(c->x[19]);
    if (!p || !take_now(c, *p, c->x[19])) return 0;
    c->x[28] |= 1;
    return 0;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::contents

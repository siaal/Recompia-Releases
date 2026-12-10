// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's group travel (pkp_coop_internal.h). The group moves to another area together or not at all, and every
// move is decided by the group's own vote (pkp_coop_vote.h), not by the game's kind-1 area poll: the poll's readiness test reads the
// vanilla member records and refused every move of a group with one record it did not trust (POLL-BUSY-RE.md; PROJECT.md 6.7). The
// facts are in modding-docs/coop-v2/TRAVEL-RE.md and TRAVEL-OWN-VOTE-RE.md (the design: its section 6).
//
// Only the host's move takes the members along (a filer on the host files kind 1, and 0xbd84c sends StageMove; a member follows by
// StageMove -> 0xbe5f0 kind 2), so:
//   - the game's kind-1 poll is never opened in a group: its only opener 0x539408 (from StartPoll 0x444dac, script command 121: the
//     map, the return home, an event's own poll) is answered "opened" (x0 = 1) with the kind-1 result block's done byte cleared, so
//     StartPoll holds its script in its state 1 (it waits on that byte alone) until this file writes the result with 0x46a890; the
//     press goes to the vote. Kinds 2..5 (Dream Island and the others) keep the game's poll (pkp_coop_polls.cpp has their lines);
//   - a member never moves by itself: its area move by index (0xbda20) is refused and its gate entry (0x7b0d80) held, and its press
//     goes to the authority as a VoteAsk; the host's own gate entry is held for the vote and made again (replay) on a pass;
//   - the host's area move by index is never refused or held (census C-80, RE-Q11-Q13 3): it has exactly three callers in this build,
//     the gate passage's exit (0x7cbc88, x30 0x7cbf00) and the ends of event callbacks 0x52 / 0x53 (tail calls `b 0xbda20` at
//     0x49bad8 / 0x49bb54, after events 0x107b / 0xe59 that their queuers start once the script's poll read its result), and every
//     one of them runs after its fade, with no way back: a refusal there was a black screen for good. The move goes on, takes every
//     member, and is logged with its source and whether a vote covers it (the gate's at its door, a script's poll for that stage);
//   - on a pass the host departs in the RE's order (TRAVEL-OWN-VOTE-RE 6 rows 4..5): the departure-pending byte rec+0x1c (0xbdc60;
//     not for a gate, whose passage contact step 0x7cc180 refuses a walk while it is set; it also makes the host's join check 0x534820
//     refuse a join, which the poll did before), a bounded wait while any voter (or the host) is in its own trip window or the record
//     is busy, the tests cb 0x7c makes (0x257e44 online and not the leave window, record phase >= 5, another stage, not in a minigame
//     0x16918), then the move: the host's own held script gets its yes (0x46a890: StartPoll ends and its cb 0x7c runs the vanilla
//     departure), the host's own held move or gate is made again, and a member's press is filed by stage (0xbd5a0 as cb 0x7b files
//     it: D2 of the RE, the call this file made for a member's move before; D1's two arguments are guesses);
//   - called off (a No, the presser left, a voter still loading, a test refused): rec+0x1c is cleared again (nothing else would clear
//     it: 0xbca50 is the init), a held script gets a "no" result, a held gate stays closed;
//   - a member whose record is busy when the host's StageMove arrives would self-disconnect in 0xbe5f0 (STAGE_MOVE): the call is held
//     and made again from tick once it would file, or after kMoveHoldMax (then the game decides). Only StageMove kind 2 (a move).
// The area gate (as before the vote): the gate entry (0x7b0d80, which opens the gate's passage) is held and voted at its door; a pass
// enters the gate (replay) and the passage's exit then moves the group (0x7cbc88 -> 0xbda20 at 0x7cbefc); a No leaves the player at
// the closed gate. By the time the exit calls 0xbda20 it has closed the screen (0xa9199c), locked the player (0x243ce0 id 0x12 at
// 0x7ccd00) and faded out (0xa9fcc4).
// The source of a move by index: the gate exit by its return address; the callbacks by a mark their tail call's midhook sets (the
// dispatcher's x30 is shared by every callback), read and cleared by the very next 0xbda20 entry (the callback's own tail call). A
// member's refused move logs the source, the fade test 0xa9ff4c for layers 0 and 1 (raw; its meaning is a guess) and the events
// both runner slots run, to learn whether a member ever reaches one past its fade (it would need the screen reopened: not RE'd).
// The Dream Island trips (0xbd5a0 from 0x99ae98 / 0x99bea8) run as they are: neither reaches 0xbda20 nor a kind-1 poll.
// The group's followers are released when the move is made (pkp_coop_follow.cpp), which is before the stage changes: at once for a
// filed move, a passage's walk earlier for a gate, the departure event earlier for the host's map trip. From the pass the group is
// departing (moving()), until the trip record has run a stage change (its phase is below kRecordReady while one runs) and is idle
// again, or until none began in kDepartWait (kPassageWait while a gate's passage is walked): called off.
// A gate a content refused (modding-docs coop-v2/sync-overhaul/RE-NS-moretodo.md; the records in pkp_coop_contents.cpp's header): a
// record that waits for the gate's press plays a one-line scene ("more to do in <area>") and takes the press, so 0x7b0690 returns
// at 0x7b06fc and the gate entry 0x7b0d80 above never runs. Its tests read the presser's own save, so the host was refused where a
// member, whose press reaches 0x7b0d80 and asks the host, moved the group. A failed prerequisite does not block the group and the
// group travels together, so the refusal no longer depends on who pressed:
//   0x7b0420 (entry, door slot 5: x0 the door, w1 the action)   a press (w1 4, the only action that reaches 0x7b0690, which hands
//                                     the same door to 0x7b0d80) of a gate to another area is remembered with its stage
//   0x7b06fc (midhook, in 0x7b0690)  w0 bit 0 clear after the press's notice 0x7659c8: a content record took the press (journal
//                                     "gate press taken"); any scene a record plays within kTakenWindow is the press's, whichever
//                                     it is (no list of scene ids; none within the window is logged, RE-Q17-Q22.md Q18)
//   0x12b544 (pkp_coop_contents.cpp)  a scene such a record plays right after (the press posts the notice, the scheduler runs the
//                                     record at its next run, a frame later): the gate is refused,
//                                     the scene plays (the player reads why); a second scene of the same press takes its place
//   0x47bd00 (entry, a slot's event chain end; another guest thread)   the refused scene's event ended: marked only
//   tick                              then the tests 0x7b0690 makes between the content step and 0x7b0d80 run on the presser (the
//                                     door's vt+0x210, the can-enter test 0x7b0c50, which also needs the gate open: gate_refusal);
//                                     any refusal there stands, else the group votes as at the gate's entry. Also after
//                                     kRefusedWait with no chain end (the queue dropped the scene). Dropped at a stage change.
// Threads: 0x539408 runs in a script command and 0xbe5f0 in Link Play's receive, so both read only atomics and guest memory, take
// what they need under a lock and leave the work (the vote, the guest calls) to tick on the game thread.
// Lines (tag "Co-op travel:"): every held press and StageMove, the result written for a held script (with the done bytes read back),
// the pass's every step and test with its value, the move made and the record after it, every call-off and why.
#include <atomic>
#include <mutex>
#include <string>

#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_join.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_mut.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_coop_vote.h"
#include "core/pkp_coop_wire.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::travel {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kOwnSlot = 0xb3381;           // NM (layout::kNetManager) + : u8, this player's index in the session
constexpr uint8_t kMaxMembers = 4;
constexpr uint64_t kFlagRoot = 0x3483b60;        // **(main+kFlagRoot) + kPaletteFlag, bit 1: the departure's w2 for Palette Town
constexpr uint64_t kPaletteFlag = 0x13d40d0;
constexpr uint8_t kPaletteTown = 0xc;
constexpr uint8_t kKindArea = 1;                 // the poll kind of an area move
constexpr uint8_t kMaxStage = 31;
constexpr uint32_t kRecordReady = layout::kTripRecordReady;   // the trip record's phase from which a filer files

constexpr uint64_t kMoveByStage = 0xbd5a0;       // (rec, stage, w2, w3, w4, w5): the area move by stage
constexpr uint64_t kIndexStage = 0xa3ed34;       // (index) -> the stage
constexpr uint64_t kGateEntry = 0x7b0d80;        // (trigger): an area gate's entry, opens its passage (the hook)
constexpr uint64_t kGateExitCall = 0x7cbf00;     // the return address of the passage exit's 0xbda20 (0x7cbc88 state 3)
constexpr uint64_t kCallback52Move = 0x49bad8;   // event callback 0x52 (0x49ba2c): its tail call `b 0xbda20` (the midhook)
constexpr uint64_t kCallback53Move = 0x49bb54;   // event callback 0x53 (0x49badc): the same
constexpr uint64_t kFadeTest = 0xa9ff4c;         // (w0 layer 0 / 1) -> bool; the exit's state 3 tests it before its fade (guess: a fade is up)
constexpr uint64_t kRoomManager = 0x3577da0;     // *(main+this): the lookup 0x724680(rm, &{u32 trigger+0x18, u16 trigger+0x1c})
constexpr uint64_t kRoomFind = 0x724680;         // -> the gate's door (as 0x7b0690 finds it)
constexpr uint64_t kTriggerKey = 0x18;
constexpr uint64_t kDoorGate = 0x118;            // the door: s8, its gate id (0..31)
constexpr uint64_t kDoorHolds = 0x210;           // the door's vt+: () -> bool; true: 0x7b0690 returns at 0x7b073c (no entry)
constexpr uint64_t kCanEnter = 0x7b0c50;         // (door) -> 0 go, 1..4 refused (1: the gate not open yet or closed here)
constexpr uint64_t kGateIndex = 0x7cc01c;        // (gate id) -> the destination index (table slot 401 row +3; 0xff for none)

// The kind-1 result block (TRAVEL-OWN-VOTE-RE 1): event runner ER = *(main+kEventRunner), slot 0 at +0, slot 1 at +kSlotStride; the
// block of kind k at slot + kResultBlock + k*5: [0] requester, [1] yes bits, [2] participant bits, [3] done (StartPoll state 1 waits
// on it), [4] "a real poll ran" (cb 0x7c queues the busy events 0x106f / 0x1094 when 0).
constexpr uint64_t kEventRunner = 0x35650f8;
constexpr uint64_t kSlotStride = 0x2010;
constexpr uint64_t kResultBlock = 0x1f68;
constexpr uint64_t kResultDone = 3, kResultRan = 4;
// 0x46a890(ER, w1 requester, w2 kind, x3 u8[4] yes, x4 u8[4] participants): the poll end's result writer (0x5820bc's), for each slot
// that runs an event (+8 / +0xc phases); it sets done and "ran" (kind 1).
constexpr uint64_t kWriteResult = 0x46a890;
constexpr uint64_t kDeparting = 0xbdc60;         // (rec, w1): rec+0x1c = w1, the departure-pending byte (cb 0x7c sets it)
constexpr uint64_t kRecDeparting = 0x1c;
constexpr uint64_t kCanTravel = 0x257e44;        // () -> bool: online and not the leave window; 0xbd84c sends StageMove only then
constexpr uint64_t kStageMove = 0xbe5f0;         // (rec, w1 area, w2 arg, w3 kind, w4, w5): StageMove's receiver (the hook)
constexpr uint64_t kSessionBackup = 0x10;        // GM + : u8; 0xbe5f0 self-disconnects while & 0x81
constexpr uint32_t kStageMoveKind = 2;           // StageMove's kind of an area move (record kind 1 on the host)

constexpr double kPassedFor = 15.0;   // a passed vote lets its stage's move through this long (a script's StartPoll(4), then cb 0x53)
constexpr double kAskAgain = 10.0;    // the same stage is not asked about again this soon (a step that tries every frame)
constexpr double kLoadWait = 20.0;    // a pass waits this long for every voter's trip window and a ready record, then is called off
constexpr double kDepartWait = 20.0;  // a departure whose stage change did not begin by then was called off
constexpr double kChangeMax = 180.0;  // a departure whose trip record stays below kRecordReady this long (stage change running) is ended
constexpr double kPassageWait = 30.0; // the same while a gate's passage is walked (4 to 16 s of walking, then its exit files the move)
constexpr double kMoveHoldMax = 60.0; // a held StageMove is made anyway after this (the game decides: its own drop path)
constexpr double kScriptWarn = 60.0;  // a script held this long for a vote is logged again

// A gate a content refused.
constexpr uint32_t kActionPress = 4;             // 0x7b0420's w1: the press that goes on to 0x7b0690
constexpr uint64_t kRunnerEvent = 0x10;          // event runner + : u16 its event (still set at 0x47bd00)
constexpr double kPressFresh = 0.5;   // the press's notice (0x7b06fc) comes within this long of its entry (0x7b0420), in the same call
constexpr double kTakenWindow = 2.0;  // a scene a record plays this soon after a press it took is that press's (a frame later in the logs)
constexpr double kRefusedWait = 30.0; // no chain end of the refused scene by then: the group is asked anyway

constexpr refuse::Reason kScriptBusy{"travel.script_busy", journal::Area::Travel, 5.0};
constexpr refuse::Reason kAreaHeld{"travel.area_held", journal::Area::Travel, 10.0};

// What the host holds for the vote, and makes on a pass.
enum class Kind : uint8_t {
    Gate,     // an area gate's entry (0x7b0d80 on its trigger): the passage, whose exit then moves the group
    Stage,    // a member's press: the host files the move by stage (0xbd5a0)
    Script,   // the host's own script StartPoll: its result (yes) lets its cb 0x7c (or cb 0x52 / 0x53) depart
};
const char* kind_name(Kind k) {
    switch (k) {
    case Kind::Gate: return "through the gate";
    case Kind::Stage: return "by stage";
    case Kind::Script: return "by the host's own script";
    }
    return "?";
}

// The host's own gate entry, held for the vote.
struct Held {
    bool on = false;
    uint64_t trigger = 0;   // the gate's trigger
    uint32_t index = 0;     // its destination index
    uint8_t stage = 0;
    uint8_t from = 0;       // the stage the player was in
};

// A script StartPoll held for the vote (this process's own player's), answered once the vote ends.
struct Script {
    bool on = false;
    uint8_t stage = 0;
    double since = 0.0;
    double warned = 0.0;
};

// The host's departure after a pass: the wait, the tests, then the move.
struct Leave {
    bool on = false;
    uint32_t id = 0;
    Kind kind = Kind::Stage;
    Held what;
    uint8_t stage = 0;
    int presser = -1;
    double since = 0.0;
    std::string waiting;   // what the last line said it waits for
    bool past_joiners = false;   // kLoadWait passed while a joiner loaded: the move goes without waiting for joiners' windows
};

// An area gate's last press, and the gate a content refused at that press (kind Gate: trigger, index, stage, from).
struct Press {
    Held gate;
    double at = -1e9;
    bool taken = false;       // a content record took the press (0x7b06fc)
    double taken_at = -1e9;
    bool scene_seen = false;  // a scene played inside the window
};
struct Refused {
    bool on = false;
    bool ended = false;     // the scene's event chain ended
    Held gate;
    uint32_t scene = 0;
    uint16_t event = 0;     // 0: the scene has no event (nothing to wait for)
    double at = 0.0;
};

// What the two foreign-thread hooks hand to tick (under Pending::lock).
struct Pending {
    std::mutex lock;
    bool press = false;          // a script StartPoll held: its stage
    uint8_t press_stage = 0;
    uint32_t refused = 0;        // StartPolls refused for another stage's vote since the last tick, and the last one's stage
    uint8_t refused_stage = 0;
    bool move = false;           // a StageMove held: its arguments
    uint32_t move_args[5] = {};
    double move_since = 0.0;
    std::string move_why;
};

// Who called the area move by index (its three callers, RE-Q11-Q13 3).
enum class MoveFrom : uint8_t { Unknown, GateExit, Callback52, Callback53 };
const char* move_from_name(MoveFrom f) {
    switch (f) {
    case MoveFrom::GateExit: return "the gate exit 0x7cbc88";
    case MoveFrom::Callback52: return "event callback 0x52";
    case MoveFrom::Callback53: return "event callback 0x53";
    case MoveFrom::Unknown: break;
    }
    return "an unknown caller";
}

struct State {
    Held held;
    Script script;
    Leave leave;
    Press press;
    Refused refused;
    uint8_t passed_stage = 0;   // the stage of the last vote that passed, and when
    double passed_at = -1e9;
    uint8_t asked_stage = 0;    // the stage this player last asked about, and when
    double asked_at = -1e9;
    uint8_t walk_stage = 0;     // the stage whose gate the host entered after a vote (or alone): its exit is the group's move
    bool departing = false;     // the group's followers were released for a move whose stage change has not finished
    bool changing = false;      // that stage change was seen running
    double changing_since = 0.0;   // when it was first seen running
    bool pending_byte = false;  // rec+0x1c was set for this departure (by this file or by the script's cb 0x7c)
    uint32_t departing_id = 0;
    uint8_t departing_stage = 0;
    double departing_since = 0.0;
    bool replaying = false;     // the hook's own call of the gate entry: let it run
    MoveFrom move_from = MoveFrom::Unknown;   // the mark of a callback's tail call into 0xbda20, for the entry it makes next
    double move_state_at = -1e9;              // a member's refused move: when its screen and events were last read for a line
};
State& st() {
    static State s;
    return s;
}
Pending& pending() {
    static Pending p;
    return p;
}
std::atomic<bool> g_group{false};        // a group session (this process plays with others): the 0x539408 hook asks it
std::atomic<uint8_t> g_voting{0};        // the stage of the vote or held script this process knows of (0: none)
std::atomic<bool> g_member{false};       // this process is a member of a session: the 0xbe5f0 hook asks it (Link Play's thread)
std::atomic<bool> g_replaying{false};    // the tick's own replay of a held StageMove runs: the 0xbe5f0 hook lets it through

uint64_t game_state() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, layout::kTripRecord + 0x20) ? gm : 0;
}

uint8_t own_slot() {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    return guest::ok(nm, kOwnSlot + 1) ? guest::rd<uint8_t>(nm + kOwnSlot) : 0;
}

bool is_host() { return session_bits() & layout::kSessionHost; }
bool in_session() { return (session_bits() & layout::kSessionOnline) && link::in_session(); }
uint8_t current_stage(uint64_t gm) { return guest::rd<uint8_t>(gm + layout::kStateStage); }
uint32_t record_phase(uint64_t gm) { return guest::rd<uint32_t>(gm + layout::kTripRecord); }

uint8_t palette_flag() {
    const uint64_t p = guest::rd<uint64_t>(base() + kFlagRoot);
    if (!guest::ok(p, 8)) return 0;
    const uint64_t r = guest::rd<uint64_t>(p);
    return guest::ok(r + kPaletteFlag, 1) ? (guest::rd<uint8_t>(r + kPaletteFlag) >> 1) & 1 : 0;
}

using guest::scratch;

uint64_t event_runner() {
    const uint64_t er = guest::rd<uint64_t>(base() + kEventRunner);
    return guest::ok(er, kSlotStride + kResultBlock + 0x20) ? er : 0;
}
uint64_t result_block(uint64_t er, int slot) { return er + slot * kSlotStride + kResultBlock + kKindArea * 5; }

// The kind-1 result of this process's held script: yes = every player here (each member index with a character, and this one) said
// yes; no = only this player took part and said nothing, so cb 0x7c (and a script's reader) goes nowhere. The done bytes are read
// back: 0x46a890 writes only a slot that runs an event, and a held script with no written byte would wait for good.
void answer_script(::Ctx* c, State& s, bool yes, const char* why) {
    if (!s.script.on) return;
    const Script held = s.script;
    s.script = Script{};
    const uint64_t er = event_runner();
    if (!er) {
        NXLOG_W(kTag, "Co-op travel: the script held for the vote on stage %u could not be answered (%s): no event runner", held.stage, why);
        return;
    }
    const uint8_t own = own_slot();
    const uint32_t here = players_present();
    const uint64_t sp = scratch(c);
    for (uint8_t i = 0; i < kMaxMembers; ++i) {
        const bool takes_part = i == own || (yes && (here >> i) & 1);
        guest::wr<uint8_t>(sp + 0x10 + i, yes && takes_part ? 1 : 0);
        guest::wr<uint8_t>(sp + 0x14 + i, takes_part ? 1 : 0);
    }
    guest::call(c, base() + kWriteResult, er, own, kKindArea, sp + 0x10, sp + 0x14, sp);
    const uint8_t done0 = guest::rd<uint8_t>(result_block(er, 0) + kResultDone);
    const uint8_t done1 = guest::rd<uint8_t>(result_block(er, 1) + kResultDone);
    if (done0 || done1)
        NXLOG_I(kTag, "Co-op travel: the script held %.1f s for the vote on stage %u gets %s (%s; player %u, players 0x%x): done bytes "
                      "slot 0 %u slot 1 %u, yes bits %02x / %02x",
                qpc::seconds() - held.since, held.stage, yes ? "yes" : "no", why, own, here, done0, done1,
                guest::rd<uint8_t>(result_block(er, 0) + 1), guest::rd<uint8_t>(result_block(er, 1) + 1));
    else {
        // Neither slot runs an event now, so 0x46a890 wrote nothing: the block is written as it would have (a held script never waits
        // for good).
        uint8_t yes_bits = 0, part_bits = 0;
        for (uint8_t i = 0; i < kMaxMembers; ++i) {
            yes_bits |= guest::rd<uint8_t>(sp + 0x10 + i) ? static_cast<uint8_t>(1u << i) : 0;
            part_bits |= guest::rd<uint8_t>(sp + 0x14 + i) ? static_cast<uint8_t>(1u << i) : 0;
        }
        for (int slot = 0; slot < 2; ++slot) {
            const uint64_t blk = result_block(er, slot);
            guest::wr<uint8_t>(blk + 0, own);
            guest::wr<uint8_t>(blk + 1, yes_bits);
            guest::wr<uint8_t>(blk + 2, part_bits);
            guest::wr<uint8_t>(blk + kResultDone, 1);
            guest::wr<uint8_t>(blk + kResultRan, 1);
        }
        NXLOG_W(kTag, "Co-op travel: the script held for the vote on stage %u got %s (%s), but 0x46a890 wrote no slot (neither runs an "
                      "event now): both slots' kind-1 blocks written directly (yes %02x, participants %02x)",
                held.stage, yes ? "yes" : "no", why, yes_bits, part_bits);
    }
}

void set_departing(::Ctx* c, uint64_t gm, bool on) {
    guest::call(c, base() + kDeparting, gm + layout::kTripRecord, on ? 1 : 0, 0, 0, 0, scratch(c));
    NXLOG_I(kTag, "Co-op travel: departure-pending byte rec+0x1c %s (now %u)", on ? "set" : "cleared",
            guest::rd<uint8_t>(gm + layout::kTripRecord + kRecDeparting));
}

bool passed_recently(const State& s, uint8_t stage) { return s.passed_stage == stage && qpc::seconds() - s.passed_at < kPassedFor; }
bool asked_recently(const State& s, uint8_t stage) { return s.asked_stage == stage && qpc::seconds() - s.asked_at < kAskAgain; }

// An area gate trigger's door as 0x7b0690 finds it (0: none).
uint64_t gate_door(::Ctx* c, uint64_t trigger) {
    const uint64_t rm = guest::rd<uint64_t>(base() + kRoomManager);
    if (!guest::ok(rm, 8) || !guest::ok(trigger + kTriggerKey, 6)) return 0;
    const uint64_t sp = scratch(c);
    guest::wr<uint32_t>(sp + 0x10, guest::rd<uint32_t>(trigger + kTriggerKey));
    guest::wr<uint16_t>(sp + 0x14, guest::rd<uint16_t>(trigger + kTriggerKey + 4));
    const uint64_t door = guest::call(c, base() + kRoomFind, rm, sp + 0x10, 0, 0, 0, sp);
    return guest::ok(door + kDoorGate, 1) && guest::ok(guest::rd<uint64_t>(door) + kDoorHolds, 8) ? door : 0;
}

// The stage an area gate's trigger leads to (0: none): its door, the door's gate id, that gate's destination index and the index's
// stage, each through the game's own lookup.
uint8_t gate_stage(::Ctx* c, uint64_t trigger, uint32_t* index) {
    const uint64_t door = gate_door(c, trigger);
    if (!door) return 0;
    const uint64_t sp = scratch(c);
    const int8_t gate = guest::rd<int8_t>(door + kDoorGate);
    if (gate < 0 || gate > static_cast<int8_t>(kMaxStage)) return 0;
    *index = static_cast<uint8_t>(guest::call(c, base() + kGateIndex, static_cast<uint8_t>(gate), 0, 0, 0, 0, sp));
    if (*index > kMaxStage) return 0;
    const uint8_t stage = static_cast<uint8_t>(guest::call(c, base() + kIndexStage, *index, 0, 0, 0, 0, sp));
    return stage <= kMaxStage ? stage : 0;
}

// The agreed move is being made: the group's followers leave now, and the group is departing until the stage change is over.
void depart(::Ctx* c, State& s, uint32_t id, uint8_t stage) {
    follow::release_for_move(c);
    s.departing = true;
    s.changing = false;
    s.departing_id = id;
    s.departing_stage = stage;
    s.departing_since = qpc::seconds();
}

// Ends the departure once its stage change has run, or when none began in time (then rec+0x1c is cleared again: no trip ran, so
// the record's idle reset in 0xbaf54 never clears it, and the host's join check 0x534820 would refuse every join).
void watch_departure(::Ctx* c, State& s, uint64_t gm) {
    if (!s.departing) return;
    if (record_phase(gm) < kRecordReady) {
        const double now = qpc::seconds();
        if (!s.changing) s.changing_since = now;
        s.changing = true;
        if (now - s.changing_since < kChangeMax || COOP_MUT_IF("depart_cap")) return;
        NXLOG_W(kTag, "Co-op travel: the group's move to stage %u: trip record phase %u stuck for %.0f s (now at stage %u); the "
                      "departure is ended", s.departing_stage, record_phase(gm), now - s.changing_since, current_stage(gm));
        if (s.pending_byte && is_host()) set_departing(c, gm, false);
        if (link::is_authority() && s.departing_id) vote::departure_off(c, s.departing_id, vote::Why::NoStart, -1, s.departing_stage);
        s.departing = false;
        s.pending_byte = false;
        return;
    }
    const double waited = qpc::seconds() - s.departing_since;
    if (!s.changing && waited <= (s.walk_stage ? kPassageWait : kDepartWait)) return;
    if (!s.changing) {
        NXLOG_W(kTag, "Co-op travel: no stage change began %.0f s after the group's followers were released for stage %u; the move "
                      "was called off", waited, s.departing_stage);
        if (s.pending_byte && is_host()) set_departing(c, gm, false);
        if (link::is_authority() && s.departing_id) vote::departure_off(c, s.departing_id, vote::Why::NoStart, -1, s.departing_stage);
    } else {
        NXLOG_I(kTag, "Co-op travel: the group's move to stage %u is over (%.1f s; now at stage %u, rec+0x1c %u)", s.departing_stage,
                waited, current_stage(gm), guest::rd<uint8_t>(gm + layout::kTripRecord + kRecDeparting));
    }
    s.departing = false;
    s.pending_byte = false;
}

// A move this player wants to make that needs the group's vote first: false when one runs already (held, departing or voting).
bool busy(const State& s) { return s.held.on || s.leave.on || s.script.on || vote::running_stage() != 0; }

// The host holds its own gate entry for the vote (or joins the running one for the same stage).
void hold_for_vote(::Ctx* c, State& s, uint64_t gm, const Held& what) {
    s.held = what;
    if (!vote::open(c, link::self(), vote::Source::Gate, what.stage, current_stage(gm))) {
        s.held = Held{};
        NXLOG_W(kTag, "Co-op travel: the host's gate to stage %u (index %u) is off: another vote runs; the gate stays closed", what.stage,
                what.index);
        return;
    }
    NXLOG_I(kTag, "Co-op travel: the host's gate to stage %u (index %u) waits for the group's vote", what.stage, what.index);
}

// The group is asked about an area gate (kind Gate): the host holds it for the vote, a member asks the authority. The caller has
// checked busy().
void ask_group_gate(::Ctx* c, State& s, uint64_t gm, const Held& gate) {
    s.asked_stage = gate.stage;
    s.asked_at = qpc::seconds();
    if (!is_host()) {
        vote::ask(vote::Source::Gate, gate.stage, gate.from);
        NXLOG_I(kTag, "Co-op travel: this member's gate to stage %u (index %u) waits; the group's vote is asked for", gate.stage, gate.index);
        return;
    }
    hold_for_vote(c, s, gm, gate);
}

// The tests 0x7b0690 makes on this process after the content step and before the gate entry, as they are now (0: the gate would
// be entered): -1 no door, -2 the door's vt+0x210, else the can-enter test 0x7b0c50's refusal (1: the gate not open yet or closed
// here, which 0x7b0690 would have tried to open; 2 / 3 story followers, off in a session; 4 gate 13's test). Its follower walk
// stops no press in a session (pkp_coop_party_table.inc), so it is not run.
int gate_refusal(::Ctx* c, uint64_t trigger) {
    const uint64_t door = gate_door(c, trigger);
    if (!door) return -1;
    const uint64_t sp = scratch(c);
    if (guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(door) + kDoorHolds), door, 0, 0, 0, 0, sp) & 1) return -2;
    return static_cast<int>(guest::call(c, base() + kCanEnter, door, 0, 0, 0, 0, sp) & 0xff);
}

// A gate a content refused: once its scene's chain ended (or kRefusedWait passed), the group is asked about it, when the game's own
// tests after the content step pass on this process.
void ask_refused(::Ctx* c, State& s, uint64_t gm) {
    Refused& r = s.refused;
    if (!r.on) return;
    if (current_stage(gm) != r.gate.from) {
        NXLOG_I(kTag, "Co-op travel: the gate to stage %u refused by scene %u is left behind (the stage changed); nothing asked", r.gate.stage,
                r.scene);
        r = Refused{};
        return;
    }
    const bool late = qpc::seconds() - r.at >= kRefusedWait;
    if (!r.ended && !late) return;
    const Refused done = r;
    r = Refused{};
    if (busy(s)) {
        NXLOG_I(kTag, "Co-op travel: the gate to stage %u was refused here by scene %u; another move or vote runs, nothing asked",
                done.gate.stage, done.scene);
        return;
    }
    if (const int why = gate_refusal(c, done.gate.trigger)) {
        NXLOG_I(kTag, "Co-op travel: the gate to stage %u was refused here by scene %u, and the game's own gate test refuses too (%d); "
                "nothing asked", done.gate.stage, done.scene, why);
        return;
    }
    NXLOG_I(kTag, "Co-op travel: the gate to stage %u was refused here by scene %u (\"more to do\"%s); the group is asked instead",
            done.gate.stage, done.scene, done.ended ? "" : ", its event did not end in time");
    ask_group_gate(c, s, gm, done.gate);
}

// ---- the host's departure after a pass ----

void leave_off(::Ctx* c, State& s, uint64_t gm, vote::Why why, int node, const std::string& detail) {
    const Leave l = s.leave;
    s.leave = Leave{};
    NXLOG_W(kTag, "Co-op travel: the group's move to stage %u (vote %u, %s) is called off: %s (%s)", l.stage, l.id, kind_name(l.kind),
            vote::why_name(why), detail.c_str());
    if (l.kind != Kind::Gate && gm) set_departing(c, gm, false);
    answer_script(c, s, false, "the departure was called off");
    if (l.kind == Kind::Gate) NXLOG_I(kTag, "Co-op travel: the host's held gate stays closed");
    vote::departure_off(c, l.id, why, node, l.stage);
}

// Who the departure waits for: this process's own trip window, a voter's (its beats say so), the record busy. Empty: nobody.
// past_joiners: a member still joining (pkp_coop_join.h) is not waited for (drop-in: a joiner neither holds the group's move for
// good nor stops it; it joins at the new area, its pull answered at the host's entry there).
std::string waiting_for(uint64_t gm, int* node, bool past_joiners) {
    if (entry::in_trip()) return "the host's own trip window";
    for (int n : link::members())
        if (lease::in_window(n) && !(past_joiners && join::joining(n))) {
            *node = n;
            return journal::fmt("n%d's trip window", n);
        }
    if (record_phase(gm) < kRecordReady) return journal::fmt("the host's trip record (phase %u)", record_phase(gm));
    return std::string();
}

void make_move(::Ctx* c, State& s, uint64_t gm) {
    Leave& l = s.leave;
    if (!l.on) return;
    const double waited = qpc::seconds() - l.since;
    int node = -1;
    std::string wait = waiting_for(gm, &node, l.past_joiners);
    if (!wait.empty() && waited >= kLoadWait && node >= 0 && join::joining(node)) {
        l.past_joiners = true;
        NXLOG_I(kTag, "Co-op travel: the group's move to stage %u goes without waiting longer for n%d, still joining after %.0f s: it "
                "joins at the new area", l.stage, node, waited);
        node = -1;
        wait = waiting_for(gm, &node, true);
    }
    if (!wait.empty()) {
        if (wait != l.waiting) {
            NXLOG_I(kTag, "Co-op travel: the group's move to stage %u waits for %s (%.1f s so far, up to %.0f s)", l.stage, wait.c_str(),
                    waited, kLoadWait);
            l.waiting = wait;
        }
        if (waited >= kLoadWait) leave_off(c, s, gm, vote::Why::Loading, node, wait + journal::fmt(" after %.0f s", waited));
        return;
    }
    const uint64_t sp = scratch(c);
    const bool online = guest::call(c, base() + kCanTravel, 0, 0, 0, 0, 0, sp) & 1;
    const uint8_t current = current_stage(gm);
    const bool minigame = vote::own_minigame(c);
    const std::string tests = journal::fmt("0x257e44 %d, record phase %u, stage %u -> %u, minigame (0x16918) %d, waited %.1f s",
                                           online ? 1 : 0, record_phase(gm), current, l.stage, minigame ? 1 : 0, waited);
    if (!online || current == l.stage || minigame) {
        leave_off(c, s, gm, vote::Why::NotReady, -1, tests);
        return;
    }
    const Leave go = l;
    s.leave = Leave{};
    switch (go.kind) {
    case Kind::Script:
        depart(c, s, go.id, go.stage);
        s.pending_byte = true;   // the script's cb 0x7c sets it again before its departure event
        answer_script(c, s, true, "the group passed the vote");
        break;
    case Kind::Gate:
        if (current != go.what.from || !guest::ok(go.what.trigger + kTriggerKey, 6)) {
            NXLOG_W(kTag, "Co-op travel: the group passed the gate to stage %u, but the host is no longer at it; nobody moves", go.stage);
            vote::departure_off(c, go.id, vote::Why::NotReady, -1, go.stage);
            return;
        }
        s.walk_stage = go.stage;
        depart(c, s, go.id, go.stage);
        s.replaying = true;
        guest::call(c, base() + kGateEntry, go.what.trigger, 0, 0, 0, 0, sp);
        s.replaying = false;
        break;
    case Kind::Stage:
        depart(c, s, go.id, go.stage);
        guest::call_n<6>(c, base() + kMoveByStage,
                         {gm + layout::kTripRecord, go.stage, go.stage == kPaletteTown ? palette_flag() : 0u, 1, 0, 0}, sp);
        break;
    }
    if (go.kind != Kind::Gate) s.pending_byte = true;
    NXLOG_I(kTag, "Co-op travel: the group passed vote %u (presser n%d); the host takes everyone to stage %u %s (%s; record phase now "
                  "%u, kind %u, stage %u, rec+0x1c %u)",
            go.id, go.presser, go.stage, kind_name(go.kind), tests.c_str(), record_phase(gm),
            guest::rd<uint8_t>(gm + layout::kTripRecord + 4), guest::rd<uint8_t>(gm + layout::kTripRecord + 8),
            guest::rd<uint8_t>(gm + layout::kTripRecord + kRecDeparting));
}

// ---- a member's StageMove that would self-disconnect ----

// Why 0xbe5f0 would self-disconnect now (TRAVEL-RE 4): empty when it would file the move.
std::string stage_move_refusal(uint64_t gm) {
    if (!gm) return "no game state";
    std::string why;
    const uint32_t phase = record_phase(gm);
    if (phase < kRecordReady) why += journal::fmt("record phase %u < 5; ", phase);
    if (guest::rd<uint8_t>(gm + kSessionBackup) & 0x81) why += journal::fmt("GM+0x10 = 0x%02x (& 0x81); ", guest::rd<uint8_t>(gm + kSessionBackup));
    if (!(guest::rd<uint8_t>(gm + layout::kStateSession) & layout::kSessionVisitor)) why += "GM+0x90 bit 2 clear; ";
    return why;
}

void replay_stage_move(::Ctx* c, State& s, uint64_t gm) {
    Pending& p = pending();
    uint32_t a[5];
    double since;
    std::string first;
    {
        std::lock_guard<std::mutex> g(p.lock);
        if (!p.move) return;
        std::copy(p.move_args, p.move_args + 5, a);
        since = p.move_since;
        first = p.move_why;
    }
    const std::string why = stage_move_refusal(gm);
    const double held = qpc::seconds() - since;
    if (!why.empty() && held < kMoveHoldMax) return;
    {
        std::lock_guard<std::mutex> g(p.lock);
        p.move = false;
    }
    if (!gm) {
        NXLOG_W(kTag, "Co-op travel: the held StageMove to area %u is dropped after %.1f s: no game state", a[0], held);
        return;
    }
    NXLOG_I(kTag, "Co-op travel: the held StageMove to area %u (arg %u, kind %u, w4 %u, w5 %u) is made now after %.1f s (held for: "
                  "%s; now: %s)",
            a[0], a[1], a[2], a[3], a[4], held, first.c_str(), why.empty() ? "it files" : "still refused, the game decides");
    g_replaying.store(true, std::memory_order_release);
    guest::call_n<6>(c, base() + kStageMove, {gm + layout::kTripRecord, a[0], a[1], a[2], a[3], a[4]}, scratch(c));
    g_replaying.store(false, std::memory_order_release);
    NXLOG_I(kTag, "Co-op travel: after the replayed StageMove: record phase %u, kind %u, stage %u", record_phase(gm),
            guest::rd<uint8_t>(gm + layout::kTripRecord + 4), guest::rd<uint8_t>(gm + layout::kTripRecord + 8));
}

// ---- a script StartPoll held for the vote ----

void take_press(::Ctx* c, State& s, uint64_t gm) {
    Pending& p = pending();
    bool press = false;
    uint8_t stage = 0, refused_stage = 0;
    uint32_t refused = 0;
    {
        std::lock_guard<std::mutex> g(p.lock);
        press = p.press;
        stage = p.press_stage;
        refused = p.refused;
        refused_stage = p.refused_stage;
        p.press = false;
        p.refused = 0;
    }
    if (refused)
        refuse::say(kScriptBusy, link::self(), "%u script poll(s) for stage %u answered \"not opened\" (the game's busy message): the vote "
                                               "for stage %u runs", refused, refused_stage, g_voting.load());
    if (!press) return;
    const uint8_t current = current_stage(gm);
    if (s.script.on) {
        NXLOG_I(kTag, "Co-op travel: a script poll for stage %u again while one is held for it; both wait for the same vote", stage);
        return;
    }
    s.script = Script{true, stage, qpc::seconds(), qpc::seconds()};
    if (s.leave.on || s.departing) {
        // The group is already on its way (a vote passed). A poll for the same stage is that departure's own step: a gate's passage
        // ends in its exit event (3742 for gate index 9), whose script asks StartPoll for the gate's stage and files the move only on
        // a yes. Answering it no left the host's gate walk with no move (0.21.0 report, 2026-12-01: "the second part of the gate does
        // nothing"; the member's gate goes by stage and has no such step). A poll for another stage would be a second departure.
        const uint8_t going = s.leave.on ? s.leave.stage : s.departing_stage;
        const uint32_t id = s.leave.on ? s.leave.id : s.departing_id;
        const bool same = stage == going || stage == s.walk_stage;
        NXLOG_I(kTag, "Co-op travel: a script poll for stage %u while the group departs for stage %u (vote %u, gate walk stage %u, %.1f s "
                      "after the pass): %s", stage, going, id, s.walk_stage, qpc::seconds() - s.passed_at,
                same ? "the departure's own step, answered yes" : "another stage, answered no");
        answer_script(c, s, same, same ? "the group's vote for this stage passed" : "the group is already departing for another stage");
        return;
    }
    NXLOG_I(kTag, "Co-op travel: a script poll (StartPoll, kind 1) for stage %u from stage %u is held for the group's vote; the game "
                  "opens no poll",
            stage, current);
    if (link::is_authority()) {
        if (!vote::open(c, link::self(), vote::Source::Script, stage, current))
            answer_script(c, s, false, "another vote runs");
        return;
    }
    if (!vote::ask(vote::Source::Script, stage, current)) answer_script(c, s, false, "the ask could not be sent");
}

// A member's refused move: what its screen and events were doing (a move past a fade would leave it black).
// Read at most once per kAreaHeld period (a step may try every frame; the refusal's line is rate-limited the same way).
std::string member_move_state(::Ctx* c, State& s, MoveFrom from) {
    const double now = qpc::seconds();
    if (now - s.move_state_at < kAreaHeld.every) return journal::fmt("from %s; screen and events as last logged", move_from_name(from));
    s.move_state_at = now;
    const uint64_t sp = scratch(c);
    const uint32_t fade0 = static_cast<uint32_t>(guest::call(c, base() + kFadeTest, 0, 0, 0, 0, 0, sp) & 0xff);
    const uint32_t fade1 = static_cast<uint32_t>(guest::call(c, base() + kFadeTest, 1, 0, 0, 0, 0, sp) & 0xff);
    const uint64_t er = event_runner();
    const uint32_t ev0 = er ? guest::rd<uint16_t>(er + kRunnerEvent) : 0xffff;
    const uint32_t ev1 = er && guest::ok(er + kSlotStride + kRunnerEvent, 2) ? guest::rd<uint16_t>(er + kSlotStride + kRunnerEvent) : 0xffff;
    return journal::fmt("from %s; fade test 0xa9ff4c(0) %u, (1) %u; runner events slot 0 0x%x, slot 1 0x%x", move_from_name(from), fade0,
                        fade1, ev0, ev1);
}

}  // namespace

int on_poll_start(::Ctx* c) {
    if (static_cast<uint8_t>(c->x[1]) != kKindArea || !g_group.load(std::memory_order_acquire) || !guest::ok(c->x[2], 4)) return 0;
    const uint32_t target = guest::rd<uint32_t>(c->x[2]);
    const uint64_t er = event_runner();
    Pending& p = pending();
    std::lock_guard<std::mutex> g(p.lock);
    const uint8_t voting = g_voting.load(std::memory_order_acquire);
    if (target == 0 || target > kMaxStage || !er || (voting && voting != target) || (p.press && p.press_stage != target)) {
        // StartPoll takes its own failure path: the solo result 0x46a788, and cb 0x7c shows the game's busy message (0x106f / 0x1094).
        ++p.refused;
        p.refused_stage = static_cast<uint8_t>(target);
        c->x[0] = 0;
        return 1;
    }
    for (int slot = 0; slot < 2; ++slot) {
        guest::wr<uint8_t>(result_block(er, slot) + kResultDone, 0);
        guest::wr<uint8_t>(result_block(er, slot) + kResultRan, 0);
    }
    p.press = true;
    p.press_stage = static_cast<uint8_t>(target);
    c->x[0] = 1;   // "opened": StartPoll goes to its state 1 and waits on the done byte
    return 1;
}

int on_stage_move(::Ctx* c) {
    // Link Play's receive thread: only the atomics and guest memory are read here.
    if (g_replaying.load(std::memory_order_acquire) || !g_member.load(std::memory_order_acquire) ||
        static_cast<uint32_t>(c->x[3]) != kStageMoveKind)
        return 0;
    const uint64_t gm = game_state();
    const std::string why = stage_move_refusal(gm);
    if (why.empty()) return 0;
    Pending& p = pending();
    std::lock_guard<std::mutex> g(p.lock);
    const bool again = p.move;
    for (int i = 0; i < 5; ++i) p.move_args[i] = static_cast<uint32_t>(c->x[1 + i]);
    p.move_since = qpc::seconds();
    p.move_why = why;
    p.move = true;
    NXLOG_I(kTag, "Co-op travel: the host's StageMove to area %u (arg %u) would disconnect this member (%s); held, made again once "
                  "it would file (at most %.0f s)%s",
            p.move_args[0], p.move_args[1], why.c_str(), kMoveHoldMax, again ? "; it replaces a StageMove held before" : "");
    c->x[0] = 0;   // 0xbe5f0 returns 0 (TRAVEL-OWN-VOTE-RE 2, row 6)
    return 1;
}

void on_vote_decided(::Ctx* c, const vote::Decision& d) {
    State& s = st();
    const uint64_t gm = in_session() ? game_state() : 0;
    if (!link::is_authority() || d.id == 0 || !d.passed) {
        // A member's held script ends with the vote either way (on a pass its cb 0x7c returns: not the host); the host's ends here
        // only when nothing passed.
        if (s.script.on && (d.stage == s.script.stage || d.id == 0 || d.why == vote::Why::Session))
            answer_script(c, s, d.passed && !link::is_authority(), d.passed ? "the group passed the vote" : vote::why_name(d.why));
        if (d.passed) {
            s.passed_stage = d.stage;
            s.passed_at = qpc::seconds();
        } else if (d.id != 0) {
            s.passed_stage = 0;   // a departure called off after its pass (a second VoteResult): its stage is not let through
        }
        if (!d.passed && s.asked_stage == d.stage) {   // the ask is answered: this player's next press asks again at once
            NXLOG_I(kTag, "Co-op travel: the vote on stage %u did not pass (%s): this player's next move there asks again", d.stage,
                    vote::why_name(d.why));
            s.asked_stage = 0;   // before, a press within kAskAgain of the ask was refused silently (log only)
        }
        if (s.held.on && !d.passed && (d.stage == s.held.stage || d.why == vote::Why::Session)) {
            NXLOG_I(kTag, "Co-op travel: the host's held gate to stage %u stays closed: %s", s.held.stage, vote::why_name(d.why));
            s.held = Held{};
        }
        return;
    }
    // The authority: a pass. The host's own held press for this stage is the move (its script, its gate); a member's press is filed
    // by stage.
    Leave l;
    l.on = true;
    l.id = d.id;
    l.stage = d.stage;
    l.presser = d.presser;
    l.since = qpc::seconds();
    if (s.script.on && s.script.stage == d.stage) {
        l.kind = Kind::Script;
    } else if (s.held.on && s.held.stage == d.stage) {
        l.kind = Kind::Gate;
        l.what = s.held;
    } else {
        l.kind = Kind::Stage;
    }
    s.held = Held{};
    s.passed_stage = d.stage;
    s.passed_at = qpc::seconds();
    NXLOG_I(kTag, "Co-op travel: vote %u passed; the host's departure to stage %u %s starts (presser n%d, %s)", d.id, d.stage,
            kind_name(l.kind), d.presser, vote::source_name(d.source));
    if (!gm) {
        s.leave = l;
        leave_off(c, s, gm, vote::Why::NotReady, -1, "no game state");
        return;
    }
    if (l.kind != Kind::Gate) set_departing(c, gm, true);   // joins refused from now (0x534820), as the game's poll did
    s.leave = l;
}

int on_move_source(::Ctx*, uint64_t site) {
    st().move_from = site == kCallback52Move ? MoveFrom::Callback52 : site == kCallback53Move ? MoveFrom::Callback53 : MoveFrom::Unknown;
    return 0;
}

int on_area_move(::Ctx* c) {
    State& s = st();
    const MoveFrom from = c->x[30] - base() == kGateExitCall ? MoveFrom::GateExit : s.move_from;
    s.move_from = MoveFrom::Unknown;   // a callback's mark is for this one entry only
    if (s.replaying || !in_session() || link::member_count() == 0) return 0;   // alone, the game's own move is enough
    const uint64_t gm = game_state();
    if (!gm) return 0;
    const uint32_t index = static_cast<uint32_t>(c->x[1]);
    const uint8_t stage = static_cast<uint8_t>(guest::call(c, base() + kIndexStage, index, 0, 0, 0, 0, scratch(c)));
    const uint8_t current = current_stage(gm);
    if (stage == 0 || stage > kMaxStage || stage == current) return 0;   // the game refuses or moves nowhere; let it decide
    if (is_host()) {
        // Every caller is past its fade (see the header): the move goes on and the host's move takes every member along.
        const bool gate_vote = from == MoveFrom::GateExit && s.walk_stage == stage;
        const bool script_vote = passed_recently(s, stage);
        if (gate_vote) {
            NXLOG_I(kTag, "Co-op travel: area move index %u stage %u from %s; voted at the gate's door; the host's move takes everyone",
                    index, stage, move_from_name(from));
        } else if (script_vote) {
            NXLOG_I(kTag, "Co-op travel: area move index %u stage %u from %s; the group's vote for it passed %.1f s ago; the host's move "
                          "takes everyone", index, stage, move_from_name(from), qpc::seconds() - s.passed_at);
        } else {
            NXLOG_W(kTag, "Co-op travel: area move index %u stage %u from %s with no vote covering it (gate walk stage %u, last pass stage "
                          "%u %.1f s ago); past its fade it goes on and takes everyone, a refusal here would leave the screen black",
                    index, stage, move_from_name(from), s.walk_stage, s.passed_stage, qpc::seconds() - s.passed_at);
            if (from != MoveFrom::GateExit) depart(c, s, 0, stage);   // the followers released and the move watched, as for a pass
        }
        if (from == MoveFrom::GateExit) s.walk_stage = 0;
        return 0;
    }
    c->x[0] = 0;
    // A member never moves alone: refused, and the group's vote asked for unless one runs or this stage was just asked about (a step
    // may try every frame).
    if (passed_recently(s, stage) || busy(s) || asked_recently(s, stage)) {
        refuse::say(kAreaHeld, link::self(), "move by index %u to stage %u: %s (%s)", index, stage,
                    passed_recently(s, stage) ? "its vote passed (the host's move brings this player)" : busy(s) ? "a vote or move runs" : "asked just now",
                    member_move_state(c, s, from).c_str());
        return 1;
    }
    s.asked_stage = stage;
    s.asked_at = qpc::seconds();
    vote::ask(vote::Source::Index, stage, current);
    NXLOG_I(kTag, "Co-op travel: this member's move to stage %u (index %u) is held; the group's vote is asked for (%s)", stage, index,
            member_move_state(c, s, from).c_str());
    return 1;
}

int on_gate_entry(::Ctx* c) {
    State& s = st();
    if (s.replaying || !in_session()) return 0;
    const uint64_t gm = game_state();
    if (!gm) return 0;
    const uint64_t trigger = c->x[0];
    uint32_t index = 0;
    const uint8_t stage = gate_stage(c, trigger, &index);
    const uint8_t current = current_stage(gm);
    if (stage == 0 || stage == current) return 0;   // no area move behind this gate (or not readable): the game's own entry
    if (link::member_count() == 0) {
        if (is_host()) s.walk_stage = stage;        // entered alone: its exit is this player's own move
        return 0;
    }
    // The group is departing (the vote passed, the gate's replay ran, held / leave / vote are clear, so busy() is false): an entry
    // for the stage it is going to is that move's own walk (the game's), one for another stage stays closed. Without this a
    // re-entry during the passage walk opened a second vote for the same stage, whose pass found the host gone ("called off").
    if (s.departing) {
        const bool same = stage == s.departing_stage || stage == s.walk_stage;
        NXLOG_I(kTag, "Co-op travel: gate entry for stage %u (index %u) while the group departs for stage %u: %s", stage, index,
                s.departing_stage, same ? "the move's own walk, the game's entry runs" : "another stage, the gate stays closed");
        if (same) return 0;
        c->x[0] = 0;
        return 1;
    }
    // Held: the gate stays closed and nothing fades until the group said yes. 0x7b0d80 returns nothing its caller (0x7b0690) uses.
    c->x[0] = 0;
    if (busy(s)) return 1;
    ask_group_gate(c, s, gm, Held{true, trigger, index, stage, current});
    return 1;
}

int on_gate_press(::Ctx* c) {
    State& s = st();
    if (static_cast<uint32_t>(c->x[1]) != kActionPress || !in_session()) return 0;
    const uint64_t gm = game_state();
    if (!gm) return 0;
    const uint64_t trigger = c->x[0];
    uint32_t index = 0;
    const uint8_t stage = gate_stage(c, trigger, &index);
    const uint8_t current = current_stage(gm);
    if (stage == 0 || stage == current) return 0;   // not an area gate (or not readable)
    s.press = Press{Held{true, trigger, index, stage, current}, qpc::seconds()};
    return 0;
}

// 0x7b06fc: the press's notice 0x7659c8 returned in w0; bit 0 clear = a record took it.
int on_gate_taken(::Ctx* c) {
    State& s = st();
    if (!in_session() || (c->x[0] & 1)) return 0;
    const double now = qpc::seconds();
    if (!s.press.gate.on || now - s.press.at > kPressFresh) return 0;   // not the area gate press remembered at 0x7b0420
    s.press.taken = true;
    s.press.taken_at = now;
    s.press.scene_seen = false;
    const Held& g = s.press.gate;
    journal::Rec(journal::Area::Travel, "gate press taken")
        .in("trigger=0x%llx stage=%u index=%u from=%u", static_cast<unsigned long long>(g.trigger), g.stage, g.index, g.from)
        .out("a content record took the press: the gate's go-through does not run; a scene a record plays within %.1f s is its refusal",
             kTakenWindow);
    return 0;
}

bool gate_press_taken() {
    const State& s = st();
    return s.press.gate.on && s.press.taken && qpc::seconds() - s.press.taken_at <= kTakenWindow;
}

void on_gate_refused(::Ctx* c, uint32_t scene, uint16_t event) {
    State& s = st();
    if (!in_session()) return;
    const uint64_t gm = game_state();
    if (!gm) return;
    const double now = qpc::seconds();
    const Held& gate = s.press.gate;
    if (!gate.on || !s.press.taken || now - s.press.taken_at > kTakenWindow || current_stage(gm) != gate.from) {
        NXLOG_I(kTag, "Co-op travel: a gate refusal scene %u played with no gate press just before; nothing asked", scene);
        return;
    }
    s.press.scene_seen = true;
    const bool alone = link::member_count() == 0;
    actor::Record run;
    const bool known = actor::running(&run);
    actor::Cause cause;   // for the line only: the press window above decides which press it was (census C-87)
    const bool caused = actor::now(&cause);
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const bool readable = guest::ok(r + layout::kSaveTrainerLevel, 1) && guest::ok(r + layout::kSaveStoryFlags, 4);
    journal::Rec rec(journal::Area::Travel, "gate refused by a content");
    rec.in("trigger=0x%llx stage=%u index=%u from=%u scene=%u event=%u content entry=%d record=%d trainer=%u flags=0x%06x for %s",
           static_cast<unsigned long long>(gate.trigger), gate.stage, gate.index, gate.from, scene, event,
           known ? static_cast<int>(run.entry) : -1, known ? static_cast<int>(run.id) : -1,
           readable ? guest::rd<uint8_t>(r + layout::kSaveTrainerLevel) : 0u,
           readable ? guest::rd<uint32_t>(r + layout::kSaveStoryFlags) & 0xffffffu : 0u,
           caused ? actor::name(cause).c_str() : "no actor (the authority's own, or a member's own process)");
    if (alone) {
        rec.out("scene plays; alone in the session, the game's refusal stands");
        return;
    }
    // A second scene of the same press (records 1 / 5 queue two) is the one whose end is waited for.
    s.refused = Refused{true, event == 0, gate, scene, event, now};
    rec.out("scene plays; then the game's own gate tests, and the group's vote if they pass")
        .expect("the group decides, whoever pressed");
}

void on_chain_end(::Ctx* c) {
    State& s = st();
    const uint64_t runner = c->x[0];
    if (!s.refused.on || s.refused.ended || !guest::ok(runner + kRunnerEvent, 2)) return;
    if (guest::rd<uint16_t>(runner + kRunnerEvent) == s.refused.event) s.refused.ended = true;   // asked in tick (the game thread)
}

void tick(::Ctx* c) {
    State& s = st();
    if (s.press.taken && qpc::seconds() - s.press.taken_at > kTakenWindow) {   // the window is over: one line if no scene came
        if (!s.press.scene_seen)
            journal::Rec(journal::Area::Travel, "gate press taken")
                .in("trigger=0x%llx stage=%u", static_cast<unsigned long long>(s.press.gate.trigger), s.press.gate.stage)
                .note("no scene within %.1f s: the group is not asked (a record that took the press silently would show here)",
                      kTakenWindow);
        s.press.taken = false;
    }
    const link::Standing standing = link::standing();
    g_group.store((standing == link::Standing::Authority && link::member_count() > 0) || standing == link::Standing::Member,
                  std::memory_order_release);
    g_member.store(standing == link::Standing::Member, std::memory_order_release);
    const uint64_t raw = game_state();
    // A held StageMove is made while the channel is up, even when the game's online bit is down mid-load.
    if (link::in_session() && raw) replay_stage_move(c, s, raw);
    const uint64_t gm = in_session() ? raw : 0;
    if (!gm) {
        // Out of the session: a held script still gets its answer (the vote ended with the session), a held StageMove goes, and a
        // departure byte this file set is cleared again (no trip ran, nothing else clears it).
        {
            Pending& p = pending();
            std::lock_guard<std::mutex> g(p.lock);
            if (p.move && !link::in_session()) {
                NXLOG_I(kTag, "Co-op travel: the held StageMove to area %u is dropped: out of the session", p.move_args[0]);
                p.move = false;
            }
            if (p.press && !s.script.on) s.script = Script{true, p.press_stage, qpc::seconds(), qpc::seconds()};
            p.press = false;
            p.refused = 0;
        }
        if (s.script.on) answer_script(c, s, false, "the session ended");
        if (raw && ((s.leave.on && s.leave.kind != Kind::Gate) || s.pending_byte) && !s.changing) {
            NXLOG_I(kTag, "Co-op travel: out of the session during the departure to stage %u: the departure-pending byte is cleared",
                    s.leave.on ? s.leave.stage : s.departing_stage);
            set_departing(c, raw, false);
        }
        const bool replaying = s.replaying;
        s = State{};
        s.replaying = replaying;
        g_voting.store(0, std::memory_order_release);
        return;
    }
    take_press(c, s, gm);
    const uint8_t voting = vote::running_stage();
    g_voting.store(voting ? voting : s.script.on ? s.script.stage : 0, std::memory_order_release);
    if (s.script.on && qpc::seconds() - s.script.warned >= kScriptWarn) {
        s.script.warned = qpc::seconds();
        NXLOG_W(kTag, "Co-op travel: the script poll for stage %u has been held for the vote %.0f s (vote running for stage %u)",
                s.script.stage, qpc::seconds() - s.script.since, voting);
    }
    if (s.walk_stage && current_stage(gm) == s.walk_stage) s.walk_stage = 0;   // arrived: the walk is over
    watch_departure(c, s, gm);
    make_move(c, s, gm);
    ask_refused(c, s, gm);
}

bool moving() {
    const State& s = st();
    if (s.departing || s.leave.on) return true;
    const uint64_t gm = game_state();
    return gm && record_phase(gm) < kRecordReady;
}

void reset() {
    st() = State{};
    Pending& p = pending();
    std::lock_guard<std::mutex> g(p.lock);
    p.press = false;
    p.move = false;
    p.refused = 0;
    g_group.store(false);
    g_voting.store(0);
    g_member.store(false);
    g_replaying.store(false);
}

}  // namespace nxrt::games::pkp::coop::travel

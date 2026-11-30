// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's group travel (pkp_coop_internal.h). The group moves to another area together or not at all, and every
// move is decided by the game's own poll (kind 1, "Headed to <area>. Please respond to the poll."): every player votes in the game's
// own UI, and the result is unanimous (0x582ae0). The facts are in modding-docs/coop-v2/TRAVEL-RE.md.
//
// Only the host's move takes the members along (0xbd5a0 on the host files kind 1, and 0xbd84c sends StageMove), and only the host
// opens the poll (0x580a98), so:
//   - a member never moves by itself: its area move by index (0xbda20, the hook) is refused and its gate entry held, and it asks the
//     host for the poll (TravelAsk); the host opens it in the member's name and, on a yes, files the move itself (0xbd5a0 with the
//     arguments of the map's departure, cb 0x7b): vanilla does nothing on the host then (cb 0x7c runs on the requester alone and
//     returns on a visitor);
//   - the host's own area move by index runs only after a poll for its stage passed: refused, the poll opens in the host's name, and
//     on a yes the move is made again by call (replay);
//   - an area gate is polled at its door, before anything fades: the gate entry (0x7b0d80, which opens the gate's passage) is held
//     and the poll opens; a yes enters the gate (replay) and the passage's exit then moves the group (0x7cbc88 -> 0xbda20 at
//     0x7cbefc); a No leaves the player at the closed gate. The exit itself is never refused on the host: by the time it calls
//     0xbda20 it has closed the screen (0xa9199c), locked the player (0x243ce0 id 0x12 at 0x7ccd00) and faded out (0xa9fcc4), and it
//     has no way back (state 4 only waits, then resets itself, nothing reopens the screen), so a refusal there was a black screen
//     for good.
// The host's poll is opened for a stage the host has not been to yet, too: 0x580a98 refuses kind 1 when the target's bit in the
// stages it may name (R + 0x98) is clear, and a gate's first trip leads to such an area. The bit is set for the call alone.
// A No leaves everyone where they are: the move is cancelled. A player who does not answer counts as yes (bug 7): the game keeps one
// vote byte per player (status +0x19), 0 for a No and for no answer alike, and its result (0x582ae0, host) fails on any 0. So every
// process votes yes for its own player through the game's setter (0x417bcc) once its vote phase begins (preset_yes); a No picked
// in the poll's UI (0xf5f408) writes 0 over it. The vote phase ends on each player's countdown (0x2fbe78), never on the votes, so
// the yes closes no poll early.
// The result is the one the game hands its poll end 0x5820bc(_, w1 requester, w2 kind, x3 u8[4] yes, x4 u8[4] participants), on
// every process (the host's tally 0x582cc0 -> 0x582e8c, a member's SurveyCommand end 0x55aaa4): it passes when every participant
// said yes, the test cb 0x7c makes on the copy 0x46a890 writes (event slot +0x1f6e yes, +0x1f6f participants; tbnz 0x4a3ffc). Not
// poll +8: the host's tally (0x5824a0) writes +8 only on its vote -> result step, and with one participant left it ends the poll at
// once (0x582634: 0x582cc0, then state 4) with +8 still 0, which read as a No (bug: "did not agree", then the game moved anyway).
// Not the event slot's copy either: 0x46a890 writes it only while that slot runs an event, so a poll this file opens has none.
// A member who left counts as yes (owner rule): the host's tally (0x5824a0, no kind test: every poll kind 1..5) waits until every
// participant (poll +4..+7) has a player character with that member index whose status is at the step (0x582900), so a participant
// whose character is gone held the poll open for good, and every later poll was refused as "a poll is open". On the host, a
// participant with no player character here is taken out of the poll (its mark cleared) in any state of a poll of any kind, when a
// member leaves and every frame after (the game removes a leaver's character at its MemberDelete 0x535c80); not while the group
// departs, when the characters are rebuilt. The players present then decide, but a move asked for by a member who left is not made.
// When the game refuses to open an area poll, the refusal tests are logged at that moment (TRAVEL-RE 3 and 9): the host's own
// poll right after its 0x580a98 call, a member's ask after the same call, and a script's StartPoll 0x444dac or a SurveyCommand
// refusal at the game's solo result 0x46a788. On a member only the tests it makes itself (StartPoll, 0x539408) are logged; the
// rest are 0x580a98's on the host, whose copy of them a member does not have.
// The host's own map travel is vanilla already (StartPoll(5), then the departure on a yes), and the Dream Island trips (0xbd5a0 from
// 0x99ae98 / 0x99bea8) run as they are: neither reaches 0xbda20.
// The group's followers are released when an agreed move is made (pkp_coop_follow.cpp), which is before the stage changes: at once
// for a filed move, a passage's walk earlier for a gate, the departure event earlier for the host's map trip. From the release
// the group is departing (moving()), until the trip record has run a stage change (its phase is below kRecordReady while one
// runs) and is idle again, or until none began in kDepartWait (kPassageWait while a gate's passage is walked): called off.
// A gate a content refused (modding-docs coop-v2/sync-overhaul/RE-NS-moretodo.md; the records in pkp_coop_contents.cpp's header): a
// record that waits for the gate's press plays a one-line scene ("more to do in <area>") and takes the press, so 0x7b0690 returns
// at 0x7b06fc and the gate entry 0x7b0d80 above never runs. Its tests read the presser's own save, so the host was refused where a
// member, whose press reaches 0x7b0d80 and asks the host, moved the group. A failed prerequisite does not block the group and the
// group travels together, so the refusal no longer depends on who pressed:
//   0x7b0420 (entry, door slot 5: x0 the door, w1 the action)   a press (w1 4, the only action that reaches 0x7b0690, which hands
//                                     the same door to 0x7b0d80) of a gate to another area is remembered with its stage
//   0x12b544 (pkp_coop_contents.cpp)  one of the gate refusal or hint scenes right after (kPressFresh; the press posts the notice,
//                                     the scheduler runs the record at its next run, a frame later): the gate is refused,
//                                     the scene plays (the player reads why); a second scene of the same press takes its place
//   0x47bd00 (entry, a slot's event chain end; another guest thread)   the refused scene's event ended: marked only
//   tick                              then the tests 0x7b0690 makes between the content step and 0x7b0d80 run on the presser (the
//                                     door's vt+0x210, the can-enter test 0x7b0c50, which also needs the gate open: gate_refusal);
//                                     any refusal there stands, else the group is asked as at the gate's entry: the host holds the
//                                     gate for its poll (a yes enters it by 0x7b0d80, the passage's exit moves everyone), a member
//                                     asks the host. Also after kRefusedWait with no chain end (the queue dropped the scene).
//                                     Dropped at a stage change.
#include <string>

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_wire.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::travel {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kNetManager = 0x3561a20;      // the network manager; +kOwnSlot: u8, this player's index in the session
constexpr uint64_t kOwnSlot = 0xb3381;
constexpr uint8_t kMaxSlot = 3;                  // poll requesters are 0..3 (participants poll[4..7])
constexpr uint64_t kFlagRoot = 0x3483b60;        // **(main+kFlagRoot) + kPaletteFlag, bit 1: the departure's w2 for Palette Town
constexpr uint64_t kPaletteFlag = 0x13d40d0;
constexpr uint8_t kPaletteTown = 0xc;
constexpr uint64_t kPollStages = 0x98;           // R (layout::kSaveRoot) + this: u8[4], a bit per stage the area poll may name
constexpr uint64_t kTripRecord = 0x3bb600;       // game state: the trip record; +0 u32 its phase (a move is filed only at >= 5)
constexpr uint64_t kPoll = 0x4d25b4;             // game state: the poll; +0 kind, +1 state, +2 requester, +3 target, +8 result
constexpr uint64_t kParticipants = 4;            // poll +: u8[4], 1 per member index in the poll (0x580a98 marks them)
constexpr uint8_t kMaxMembers = 4;
constexpr uint8_t kKindArea = 1;                 // the poll kind of an area move
constexpr uint8_t kStateVote = 2;                // +1: 1 ask, 2 vote, 3 result, 4 end
constexpr uint8_t kStateResult = 3;
constexpr uint8_t kMaxStage = 31;

constexpr uint64_t kMoveByStage = 0xbd5a0;       // (rec, stage, w2, w3, w4, w5): the area move by stage
constexpr uint64_t kMoveByIndex = 0xbda20;       // (rec, index, w2): the area move by destination index (the hook)
constexpr uint64_t kIndexStage = 0xa3ed34;       // (index) -> the stage
constexpr uint64_t kOpenPoll = 0x580a98;         // (poll, kind, requester, &target): host only, the poll on every process
constexpr uint64_t kGateEntry = 0x7b0d80;        // (trigger): an area gate's entry, opens its passage (the hook)
constexpr uint64_t kGateExitCall = 0x7cbf00;     // the return address of the passage exit's 0xbda20 (0x7cbc88 state 3)
constexpr uint64_t kRoomManager = 0x3577da0;     // *(main+this): the lookup 0x724680(rm, &{u32 trigger+0x18, u16 trigger+0x1c})
constexpr uint64_t kRoomFind = 0x724680;         // -> the gate's door (as 0x7b0690 finds it)
constexpr uint64_t kTriggerKey = 0x18;
constexpr uint64_t kDoorGate = 0x118;            // the door: s8, its gate id (0..31)
constexpr uint64_t kDoorHolds = 0x210;           // the door's vt+: () -> bool; true: 0x7b0690 returns at 0x7b073c (no entry)
constexpr uint64_t kCanEnter = 0x7b0c50;         // (door) -> 0 go, 1..4 refused (1: the gate not open yet or closed here)
constexpr uint64_t kGateIndex = 0x7cc01c;        // (gate id) -> the destination index (table slot 401 row +3; 0xff for none)

// A player's poll status (its replicated block at chara +0x5218), as 0x581af4 finds this process's own.
constexpr uint64_t kPlayerManager = 0x3561928;   // *(main+this) +kOwnPlayer: this process's player actor
constexpr uint64_t kOwnPlayer = 0x30;
constexpr uint64_t kActorId = 0x27fe;            // actor + : u16 its actor id
constexpr uint64_t kStatusOf = 0x417c48;         // (&u16 actor id) -> its status block, or the dummy main+kStatusDummy
constexpr uint64_t kStatusDummy = 0x3567ab0;
constexpr uint64_t kStatusKind = 0x15;           // status +: u8 the poll kind it is in
constexpr uint64_t kStatusRequester = 0x16;      // u8 that poll's requester
constexpr uint64_t kStatusPhase = 0x17;          // u8 its phase (2 vote; 0x2fbe78 sets 3 when its countdown ends)
constexpr uint64_t kSetVote = 0x417bcc;          // (status, yes): +0x19 = yes in phase 2 of the running poll, sent as kind 0x21
constexpr uint8_t kPhaseVote = 2;

constexpr uint8_t kStateEnd = 4;
constexpr uint32_t kRecordReady = 5;             // the trip record's phase from which a filer files (below it refuses silently)

// The refusal tests of an area poll's opening (TRAVEL-RE 3 and 9), for the line that says why the game opened none.
constexpr uint64_t kStateLeave = 0x11;           // game state + : u8, bit 0 the leave window (0xb6150); StartPoll, 0x539408, 0x580a98 refuse
constexpr uint64_t kNetBusy = 0x4073f8;          // () -> bool: 0x580a98 refuses kind 1 while true (a test on NM+0xb3298)
constexpr uint64_t kMinParticipants = 0x534224;  // () -> u32: 0x580a98 refuses kind 1 with fewer participants than this
constexpr uint64_t kPaletteOpen = 0x6cfdd9;      // R + : bit 5, also needed for a poll that names Palette Town
constexpr uint64_t kStartPollFail = 0x444fc0;    // the return address of StartPoll's 0x46a788 (its 0x539408 opened nothing)

constexpr double kPassedFor = 15.0;   // a passed poll lets its stage's move through this long (a script's StartPoll, then its move)
constexpr double kAskAgain = 10.0;    // the same stage is not asked about again this soon (a step that tries every frame)
constexpr double kGoWait = 5.0;       // a decided move waits this long for the trip record to be ready
constexpr double kDepartWait = 30.0;  // a departure whose stage change did not begin by then was called off
constexpr double kPassageWait = 60.0; // the same while a gate's passage is walked (4 to 16 s of walking, then its exit files the move)

// A gate a content refused.
constexpr uint32_t kActionPress = 4;             // 0x7b0420's w1: the press that goes on to 0x7b0690
constexpr uint64_t kRunnerEvent = 0x10;          // event runner + : u16 its event (still set at 0x47bd00)
constexpr double kPressFresh = 0.5;   // a refusal scene this soon after a gate's press is that press's (one frame later in the logs)
constexpr double kRefusedWait = 30.0; // no chain end of the refused scene by then: the group is asked anyway

// A poll as last seen open (the struct is cleared once it ends, so its facts are kept while it runs). Its result is taken once, from
// the game's poll end (on_poll_end, 0x5820bc); the move is made once the poll ended, as vanilla's departure runs only after the end.
struct Seen {
    bool open = false;
    bool decided = false;
    bool yes = false;
    bool preset = false;   // this player's yes was set for this poll (once: a later call would undo a No picked since)
    uint8_t state = 0;
    uint8_t requester = 0;
    uint8_t target = 0;
};

// What the host holds for its own poll, and makes on a yes.
enum class Kind : uint8_t {
    Index,   // an area move by index (0xbda20 with its own arguments)
    Gate,    // an area gate's entry (0x7b0d80 on its trigger): the passage, whose exit then moves the group
    Stage,   // a member's poll: the host files the move by stage (0xbd5a0)
};

// The host's own move or gate entry, held for its poll.
struct Held {
    bool on = false;
    Kind kind = Kind::Index;
    uint64_t trigger = 0;   // Gate: the gate's trigger
    uint32_t index = 0;
    uint32_t w2 = 0;
    uint8_t stage = 0;
    uint8_t from = 0;       // the stage the player was in
};

// A move the group agreed to, made by the host as soon as the game is ready for it.
struct Go {
    bool on = false;
    Held what;
    uint8_t requester = 0;
    double since = 0.0;
};

// An area gate's last press, and the gate a content refused at that press (kind Gate: trigger, index, stage, from).
struct Press {
    Held gate;
    double at = -1e9;
};
struct Refused {
    bool on = false;
    bool ended = false;     // the scene's event chain ended
    Held gate;
    uint32_t scene = 0;
    uint16_t event = 0;     // 0: the scene has no event (nothing to wait for)
    double at = 0.0;
};

struct State {
    Seen seen;
    Held held;
    Go go;
    Press press;
    Refused refused;
    uint8_t passed_stage = 0;   // the stage of the last poll that passed, and when
    double passed_at = -1e9;
    uint8_t asked_stage = 0;    // the stage this player last asked about, and when
    double asked_at = -1e9;
    uint8_t walk_stage = 0;     // the stage whose gate the host entered after a poll (or alone): its exit is the group's move
    bool departing = false;     // the group's followers were released for a move whose stage change has not finished
    bool changing = false;      // that stage change was seen running
    double departing_since = 0.0;
    bool replaying = false;     // the hook's own call of the index move or the gate entry: let it run
};
State& st() {
    static State s;
    return s;
}

uint64_t game_state() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, kTripRecord + 0x10) && guest::ok(gm, kPoll + 0x10) ? gm : 0;
}

uint8_t own_slot() {
    const uint64_t nm = guest::rd<uint64_t>(base() + kNetManager);
    return guest::ok(nm, kOwnSlot + 1) ? guest::rd<uint8_t>(nm + kOwnSlot) : 0;
}

bool is_host() { return session_bits() & layout::kSessionHost; }
bool in_session() { return (session_bits() & layout::kSessionOnline) && link::in_session(); }
uint8_t current_stage(uint64_t gm) { return guest::rd<uint8_t>(gm + layout::kStateStage); }

uint8_t palette_flag() {
    const uint64_t p = guest::rd<uint64_t>(base() + kFlagRoot);
    if (!guest::ok(p, 8)) return 0;
    const uint64_t r = guest::rd<uint64_t>(p);
    return guest::ok(r + kPaletteFlag, 1) ? (guest::rd<uint8_t>(r + kPaletteFlag) >> 1) & 1 : 0;
}

using guest::scratch;

// The host opens the area poll in requester's name; the target goes by pointer (a u32 on the scratch stack, the stack pointer below
// it). 0x580a98 names only a stage whose bit is set in R + kPollStages (0x5810b4: a clear bit refuses kind 1), which is the case for
// every map destination but not for an area a gate leads to for the first time: the bit is set for the call and put back after it.
// Palette Town also needs R + 0x6cfdd9 bit 5 there; no gate leads to it, and that bit is left alone.
void open_poll(::Ctx* c, uint64_t gm, uint8_t requester, uint8_t stage) {
    const uint64_t sp = scratch(c);
    guest::wr<uint32_t>(sp + 0x10, stage);
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t at = r + kPollStages + (stage >> 3);
    const uint8_t bit = static_cast<uint8_t>(1u << (stage & 7));
    const bool lend = guest::ok(at, 1) && !(guest::rd<uint8_t>(at) & bit);
    if (lend) guest::wr<uint8_t>(at, guest::rd<uint8_t>(at) | bit);
    guest::call(c, base() + kOpenPoll, gm + kPoll, kKindArea, requester, sp + 0x10, 0, sp);
    if (lend) guest::wr<uint8_t>(at, guest::rd<uint8_t>(at) & static_cast<uint8_t>(~bit));
}

// A member asks the host for the poll (it opens it in the member's name, on_ask_message).
bool ask_host(uint8_t stage) {
    return link::to_authority(wire::Type::TravelAsk, wire::Writer(link::self()).u8(own_slot()).u8(stage).take());
}

bool passed_recently(const State& s, uint8_t stage) { return s.passed_stage == stage && qpc::seconds() - s.passed_at < kPassedFor; }
bool asked_recently(const State& s, uint8_t stage) { return s.asked_stage == stage && qpc::seconds() - s.asked_at < kAskAgain; }
bool poll_open(uint64_t gm) {
    const uint8_t kind = guest::rd<uint8_t>(gm + kPoll);
    return kind >= 1 && kind <= 5;
}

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
void depart(::Ctx* c, State& s) {
    follow::release_for_move(c);
    s.departing = true;
    s.changing = false;
    s.departing_since = qpc::seconds();
}

// Ends the departure once its stage change has run, or when none began in time.
void watch_departure(State& s, uint64_t gm) {
    if (!s.departing) return;
    if (guest::rd<uint32_t>(gm + kTripRecord) < kRecordReady) {
        s.changing = true;
        return;
    }
    const double waited = qpc::seconds() - s.departing_since;
    if (!s.changing && waited <= (s.walk_stage ? kPassageWait : kDepartWait)) return;
    if (!s.changing)
        NXLOG_I(kTag, "Co-op travel: no stage change began %.0f s after the group's followers were released; the move was called off", waited);
    s.departing = false;
}

// A poll that passed, once it ended: the host makes the move when vanilla does not make it by itself.
void on_passed(::Ctx* c, State& s, const Seen& p) {
    if (!is_host()) return;
    if (p.requester == own_slot()) {
        if (!s.held.on || s.held.stage != p.target) {   // the host's own map trip or script poll: vanilla moves
            depart(c, s);
            return;
        }
        s.go = Go{true, s.held, p.requester, qpc::seconds()};
        s.held = Held{};
        return;
    }
    // A member's move: not when that member left (its mark was cleared, so the players here passed it in its name).
    const uint32_t here = players_present();
    if (here && !(here & (1u << p.requester))) {
        NXLOG_I(kTag, "Co-op travel: the poll on player %u's move to stage %u passed, but player %u left; nobody moves", p.requester,
                p.target, p.requester);
        return;
    }
    Held stage_move{};
    stage_move.kind = Kind::Stage;
    stage_move.stage = p.target;
    stage_move.w2 = p.target == kPaletteTown ? palette_flag() : 0u;
    s.go = Go{true, stage_move, p.requester, qpc::seconds()};
}

// The agreed move, on the host: a gate entered at once (its exit files the move), a move filed once the trip record is ready, or
// dropped after kGoWait.
void make_move(::Ctx* c, State& s, uint64_t gm) {
    if (!s.go.on) return;
    const uint8_t current = current_stage(gm);
    const Held& w = s.go.what;
    if (current == w.stage) {
        s.go = Go{};
        return;
    }
    if (w.kind == Kind::Gate) {
        const Go g = s.go;
        s.go = Go{};
        if (current != g.what.from || !guest::ok(g.what.trigger + kTriggerKey, 6)) {
            NXLOG_W(kTag, "Co-op travel: the group said yes to the gate to stage %u, but the host is no longer at it; nobody moves", g.what.stage);
            return;
        }
        s.walk_stage = g.what.stage;
        depart(c, s);
        s.replaying = true;
        guest::call(c, base() + kGateEntry, g.what.trigger, 0, 0, 0, 0, scratch(c));
        s.replaying = false;
        NXLOG_I(kTag, "Co-op travel: the group said yes; the host goes through the gate to stage %u, and its exit takes everyone", g.what.stage);
        return;
    }
    if (guest::rd<uint32_t>(gm + kTripRecord) < kRecordReady) {
        if (qpc::seconds() - s.go.since > kGoWait) {
            NXLOG_W(kTag, "Co-op travel: the group said yes to stage %u, but the game was not ready to travel; nobody moves", w.stage);
            s.go = Go{};
        }
        return;
    }
    const Go g = s.go;
    s.go = Go{};
    depart(c, s);
    if (g.what.kind == Kind::Index) {
        s.replaying = true;
        guest::call(c, base() + kMoveByIndex, gm + kTripRecord, g.what.index, g.what.w2, 0, 0, scratch(c));
        s.replaying = false;
    } else {
        guest::call_n<6>(c, base() + kMoveByStage, {gm + kTripRecord, g.what.stage, g.what.w2, 1, 0, 0}, scratch(c));
    }
    NXLOG_I(kTag, "Co-op travel: the group said yes to player %u's move; the host takes everyone to stage %u (%s, record phase now %u)",
            g.requester, g.what.stage, g.what.kind == Kind::Index ? "by index" : "by stage", guest::rd<uint32_t>(gm + kTripRecord));
}

// This player's yes for the area poll another player asked for, set once its own status is in the vote phase of that poll (0x581af4
// writes the phase after the prompt 0xa891f8 opens, and 0x417bcc votes only in that phase): true once set. The game's setter
// replicates it like a vote picked in the UI, so the host's result reads it as this player's answer unless a No replaces it. The
// requester's own yes is the game's (0x582ae0 counts the requester as yes).
bool preset_yes(::Ctx* c, uint8_t requester) {
    const uint64_t pm = guest::rd<uint64_t>(base() + kPlayerManager);
    if (!guest::ok(pm + kOwnPlayer, 8)) return false;
    const uint64_t player = guest::rd<uint64_t>(pm + kOwnPlayer);
    if (!guest::ok(player + kActorId, 2)) return false;
    const uint64_t sp = scratch(c);
    guest::wr<uint16_t>(sp + 0x10, guest::rd<uint16_t>(player + kActorId));
    const uint64_t status = guest::call(c, base() + kStatusOf, sp + 0x10, 0, 0, 0, 0, sp);
    if (status == base() + kStatusDummy || !guest::ok(status + kStatusPhase, 1)) return false;
    if (guest::rd<uint8_t>(status + kStatusKind) != kKindArea || guest::rd<uint8_t>(status + kStatusRequester) != requester ||
        guest::rd<uint8_t>(status + kStatusPhase) != kPhaseVote)
        return false;
    guest::call(c, base() + kSetVote, status, 1, 0, 0, 0, sp);
    return true;
}

// A move this player wants to make that needs the group's poll first: false when one runs already (held, decided or open).
bool busy(const State& s, uint64_t gm) { return s.held.on || s.go.on || poll_open(gm); }

// The tests the game makes before it opens an area poll (StartPoll 0x444dac, 0x539408, the host's 0x580a98), as they are now: the
// answer to "why did no poll open". On a member only StartPoll's and 0x539408's (online, the leave window, a poll open): the rest
// are the host's 0x580a98 on the host's own state.
std::string refusal_text(::Ctx* c, uint64_t gm) {
    const uint8_t bits = session_bits();
    std::string text = journal::fmt("online %d, host %d, leave window (GM+0x11 bit 0) %d, a poll open %d (kind %u state %u requester %u)",
                                    bits & layout::kSessionOnline ? 1 : 0, bits & layout::kSessionHost ? 1 : 0,
                                    guest::rd<uint8_t>(gm + kStateLeave) & 1, poll_open(gm) ? 1 : 0, guest::rd<uint8_t>(gm + kPoll),
                                    guest::rd<uint8_t>(gm + kPoll + 1), guest::rd<uint8_t>(gm + kPoll + 2));
    if (!(bits & layout::kSessionHost)) return text;
    const uint64_t pm = guest::rd<uint64_t>(base() + kPlayerManager);
    const bool own = guest::ok(pm + kOwnPlayer, 8) && guest::rd<uint64_t>(pm + kOwnPlayer) != 0;
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint32_t stages = guest::ok(r + kPollStages, 4) ? guest::rd<uint32_t>(r + kPollStages) : 0;
    const bool palette = guest::ok(r + kPaletteOpen, 1) && ((guest::rd<uint8_t>(r + kPaletteOpen) >> 5) & 1);
    const uint64_t sp = scratch(c);
    const bool net_busy = guest::call(c, base() + kNetBusy, 0, 0, 0, 0, 0, sp) & 1;
    const uint32_t least = static_cast<uint32_t>(guest::call(c, base() + kMinParticipants, 0, 0, 0, 0, 0, sp));
    const uint32_t here = players_present();
    int players = 0;
    for (uint8_t i = 0; i < kMaxMembers; ++i) players += (here >> i) & 1;
    // Player characters, not the game's own count: 0x580a98 counts the members whose state passes 0x533924 (TRAVEL-RE row 155).
    text += journal::fmt(", own character %d, network busy (0x4073f8) %d, player characters here %d (members 0x%x; the game counts "
                         "members by state) of at least %u participants (0x534224), stages the poll may name R+0x98 = %08x, Palette "
                         "Town's R+0x6cfdd9 bit 5 %d",
                         own ? 1 : 0, net_busy ? 1 : 0, players, here, least, stages, palette ? 1 : 0);
    return text;
}

// The host takes a participant out of an open poll of any kind (its mark cleared), in any of its states: every step of the tally
// (0x5824a0, which has no kind test) waits on 0x582900 (states 1..4 with N = 1 / 3 / 5 / 6), which needs a character for each
// participant, and the end's arrays (0x582cc0) would give it no yes. Then the players present decide. Not this process's own player.
void drop_participant(uint64_t gm, uint8_t index, const char* why) {
    if (!is_host() || index >= kMaxMembers || index == own_slot()) return;
    const uint8_t state = guest::rd<uint8_t>(gm + kPoll + 1);
    if (!poll_open(gm) || state < 1 || state > kStateEnd) return;
    const uint64_t at = gm + kPoll + kParticipants + index;
    if (!guest::rd<uint8_t>(at)) return;
    guest::wr<uint8_t>(at, 0);
    NXLOG_I(kTag, "Co-op travel: player %u %s; it is out of the poll (kind %u) player %u asked for (stage %u), the players here decide",
            index, why, guest::rd<uint8_t>(gm + kPoll), guest::rd<uint8_t>(gm + kPoll + 2), guest::rd<uint8_t>(gm + kPoll + 3));
}

// Every participant with no player character here (it left, or its character is gone) is out of the poll. Not while the group
// departs: the stage change rebuilds the characters (0xbcde0 .. 0xb4240), and one missing then has not left.
void drop_absent(uint64_t gm) {
    if (moving()) return;
    const uint32_t here = players_present();
    if (!here) return;   // no character read: the world is not up
    for (uint8_t i = 0; i < kMaxMembers; ++i)
        if (!(here & (1u << i))) drop_participant(gm, i, "has no character here (it left)");
}

// The host holds its own move or gate entry and opens the poll for it. 0x580a98 opens it at once or not at all (it writes the poll
// before it returns, as on_ask_message relies on too): refused, the move is off and the game's tests are logged as they are now.
void hold_for_poll(::Ctx* c, State& s, uint64_t gm, const Held& what) {
    const char* name = what.kind == Kind::Gate ? "gate" : "move";
    s.held = what;
    open_poll(c, gm, own_slot(), what.stage);
    if (!poll_open(gm)) {
        s.held = Held{};
        NXLOG_W(kTag, "Co-op travel: the game did not open the poll for the host's %s to stage %u (index %u): %s; %s", name, what.stage,
                what.index, refusal_text(c, gm).c_str(), what.kind == Kind::Gate ? "the gate stays closed" : "the move is off");
        return;
    }
    NXLOG_I(kTag, "Co-op travel: the host's %s to stage %u (index %u) waits for the group's poll", name, what.stage, what.index);
}

// The group is asked about an area gate (kind Gate): the host holds it for its poll, a member asks the host for one. The caller has
// checked busy().
void ask_group_gate(::Ctx* c, State& s, uint64_t gm, const Held& gate) {
    s.asked_stage = gate.stage;
    s.asked_at = qpc::seconds();
    if (!is_host()) {
        ask_host(gate.stage);
        NXLOG_I(kTag, "Co-op travel: this member's gate to stage %u (index %u) waits; the host is asked for a poll", gate.stage, gate.index);
        return;
    }
    hold_for_poll(c, s, gm, gate);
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
    if (busy(s, gm)) {
        NXLOG_I(kTag, "Co-op travel: the gate to stage %u was refused here by scene %u; another move or poll runs, nothing asked",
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

}  // namespace

int on_area_move(::Ctx* c) {
    State& s = st();
    if (s.replaying || !in_session() || link::member_count() == 0) return 0;   // alone, the game's own move (and poll) is enough
    const uint64_t gm = game_state();
    if (!gm) return 0;
    const uint32_t index = static_cast<uint32_t>(c->x[1]);
    const uint32_t w2 = static_cast<uint32_t>(c->x[2]);
    const uint8_t stage = static_cast<uint8_t>(guest::call(c, base() + kIndexStage, index, 0, 0, 0, 0, scratch(c)));
    const uint8_t current = current_stage(gm);
    if (stage == 0 || stage > kMaxStage || stage == current) return 0;   // the game refuses or moves nowhere; let it decide
    if (is_host() && c->x[30] - base() == kGateExitCall) {
        // A gate's passage exit: polled at its door (on_gate_entry), and past the point of no return (see the header). The host's
        // move takes every member along.
        if (s.walk_stage != stage)
            NXLOG_W(kTag, "Co-op travel: the host walked through a gate to stage %u that had no poll at its door (entered before a "
                          "member joined); the move goes on and takes everyone, a refusal here would leave the screen black", stage);
        s.walk_stage = 0;
        return 0;
    }
    if (is_host() && passed_recently(s, stage)) return 0;                // a script's own poll for it passed: the group goes
    c->x[0] = 0;
    // Refused. A new poll only when none is open and this stage was not just asked about (a step may try every frame).
    if (passed_recently(s, stage) || busy(s, gm) || asked_recently(s, stage)) return 1;
    s.asked_stage = stage;
    s.asked_at = qpc::seconds();
    if (!is_host()) {
        // A member never moves alone: the host's move brings it, after a poll the host opens in its name.
        ask_host(stage);
        NXLOG_I(kTag, "Co-op travel: this member's move to stage %u (index %u) is held; the host is asked for a poll", stage, index);
        return 1;
    }
    hold_for_poll(c, s, gm, Held{true, Kind::Index, 0, index, w2, stage, current});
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
    // Held: the gate stays closed and nothing fades until the group said yes. 0x7b0d80 returns nothing its caller (0x7b0690) uses.
    c->x[0] = 0;
    if (busy(s, gm)) return 1;
    ask_group_gate(c, s, gm, Held{true, Kind::Gate, trigger, index, 0, stage, current});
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
    s.press = Press{Held{true, Kind::Gate, trigger, index, 0, stage, current}, qpc::seconds()};
    return 0;
}

void on_gate_refused(::Ctx* c, uint32_t scene, uint16_t event) {
    State& s = st();
    if (!in_session()) return;
    const uint64_t gm = game_state();
    if (!gm) return;
    const double now = qpc::seconds();
    const Held& gate = s.press.gate;
    if (!gate.on || now - s.press.at > kPressFresh || current_stage(gm) != gate.from) {
        NXLOG_I(kTag, "Co-op travel: a gate refusal scene %u played with no gate press just before; nothing asked", scene);
        return;
    }
    const bool alone = link::member_count() == 0;
    behalf::Run run;
    const bool known = behalf::running(&run);
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const bool readable = guest::ok(r + layout::kSaveTrainerLevel, 1) && guest::ok(r + layout::kSaveStoryFlags, 4);
    journal::Rec rec(journal::Area::Travel, "gate refused by a content");
    rec.in("trigger=0x%llx stage=%u index=%u from=%u scene=%u event=%u content entry=%d record=%d trainer=%u flags=0x%06x",
           static_cast<unsigned long long>(gate.trigger), gate.stage, gate.index, gate.from, scene, event,
           known ? static_cast<int>(run.entry) : -1, known ? static_cast<int>(run.id) : -1,
           readable ? guest::rd<uint8_t>(r + layout::kSaveTrainerLevel) : 0u,
           readable ? guest::rd<uint32_t>(r + layout::kSaveStoryFlags) & 0xffffffu : 0u);
    if (alone) {
        rec.out("scene plays; alone in the session, the game's refusal stands");
        return;
    }
    // A second scene of the same press (records 1 / 5 queue two) is the one whose end is waited for.
    s.refused = Refused{true, event == 0, gate, scene, event, now};
    rec.out("scene plays; then the game's own gate tests, and the group's poll if they pass")
        .expect("the group decides, whoever pressed");
}

void on_chain_end(::Ctx* c) {
    State& s = st();
    const uint64_t runner = c->x[0];
    if (!s.refused.on || s.refused.ended || !guest::ok(runner + kRunnerEvent, 2)) return;
    if (guest::rd<uint16_t>(runner + kRunnerEvent) == s.refused.event) s.refused.ended = true;   // asked in tick (the game thread)
}

void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r) {
    const uint8_t slot = r.u8();
    const uint8_t stage = r.u8();
    if (!r.ok() || !c) return;
    const uint64_t gm = in_session() && is_host() ? game_state() : 0;
    if (!gm || slot > kMaxSlot || stage == 0 || stage > kMaxStage || stage == current_stage(gm)) {
        NXLOG_W(kTag, "Co-op travel: node %d (player %u) asked for a poll to stage %u; not here (host %d, stage %u)", from, slot, stage,
                is_host() ? 1 : 0, gm ? current_stage(gm) : 0);
        return;
    }
    if (busy(st(), gm)) {
        NXLOG_I(kTag, "Co-op travel: player %u asked for a poll to stage %u while another runs; not opened", slot, stage);
        return;
    }
    open_poll(c, gm, slot, stage);
    if (poll_open(gm))
        NXLOG_I(kTag, "Co-op travel: player %u (node %d, origin %u) asked to go to stage %u; the poll opens in its name", slot, from, origin, stage);
    else
        NXLOG_W(kTag, "Co-op travel: player %u (node %d, origin %u) asked to go to stage %u, but the game did not open the poll: %s", slot,
                from, origin, stage, refusal_text(c, gm).c_str());
}

void on_poll_end(::Ctx* c) {
    if (static_cast<uint8_t>(c->x[2]) != kKindArea || !in_session()) return;
    const uint64_t gm = game_state();
    if (!gm || !guest::ok(c->x[3], kMaxMembers) || !guest::ok(c->x[4], kMaxMembers)) return;
    State& s = st();
    const uint8_t requester = static_cast<uint8_t>(c->x[1]);
    uint8_t yes = 0, part = 0;
    for (uint8_t i = 0; i < kMaxMembers; ++i) {
        if (guest::rd<uint8_t>(c->x[3] + i)) yes |= static_cast<uint8_t>(1u << i);
        if (guest::rd<uint8_t>(c->x[4] + i)) part |= static_cast<uint8_t>(1u << i);
    }
    // The target: the poll's own while it still names this one (it is cleared after the end), else the one seen open.
    const bool live = guest::rd<uint8_t>(gm + kPoll) == kKindArea && guest::rd<uint8_t>(gm + kPoll + 2) == requester;
    const uint8_t target = live ? guest::rd<uint8_t>(gm + kPoll + 3) : s.seen.open && s.seen.requester == requester ? s.seen.target : 0;
    if (!(s.seen.open && s.seen.requester == requester && s.seen.target == target)) {
        s.seen = Seen{};
        s.seen.open = true;
        s.seen.state = live ? guest::rd<uint8_t>(gm + kPoll + 1) : kStateResult;
        s.seen.requester = requester;
        s.seen.target = target;
    }
    if (s.seen.decided) return;
    s.seen.decided = true;
    s.seen.yes = (part & ~yes) == 0 && target && target <= kMaxStage;   // cb 0x7c's test (0x4a3ffc)
    // target 0: this process never saw the poll open (it joined while it ran) and its struct is cleared; members act on no result.
    NXLOG_I(kTag, "Co-op travel: the game's poll on player %u's move to stage %u ended (participants 0x%02x, yes 0x%02x): %s", requester,
            target, part, yes,
            s.seen.yes ? "the group goes" : !target ? "a result for a stage this player never saw asked about" : "the group did not agree; everyone stays");
    if (s.seen.yes) {
        s.passed_stage = target;   // from now: the move is the group's, nobody asks about it again
        s.passed_at = qpc::seconds();
    } else if (s.held.on && requester == own_slot()) {
        s.held = Held{};
    }
}

void on_poll_refused(::Ctx* c) {
    // The link alone: the game's online bit clear is one of the refusals this line is for (StartPoll's first test).
    if (static_cast<uint8_t>(c->x[1]) != kKindArea || !link::in_session()) return;
    const uint64_t gm = game_state();
    if (!gm) return;
    const uint64_t from = c->x[30] - base();
    NXLOG_W(kTag, "Co-op travel: the game opened no area poll for player %u (%s, from 0x%llx): %s", static_cast<uint8_t>(c->x[0]),
            from == kStartPollFail ? "a script's StartPoll" : "a SurveyCommand step (0x55aaa4)",
            static_cast<unsigned long long>(from), refusal_text(c, gm).c_str());
}

void on_member_left(int node) {
    const uint64_t gm = in_session() ? game_state() : 0;
    if (!gm || !is_host()) return;
    // By the character, not the node number (node == member index is only likely): the game's MemberDelete removes the leaver's
    // character, and until then the tally waits for it; tick sweeps again every frame.
    if (poll_open(gm))
        NXLOG_I(kTag, "Co-op travel: node %d left during a poll (kind %u); the poll goes on without its player once its character is gone",
                node, guest::rd<uint8_t>(gm + kPoll));
    drop_absent(gm);
}

void tick(::Ctx* c) {
    State& s = st();
    const uint64_t gm = in_session() ? game_state() : 0;
    if (!gm) {
        const bool replaying = s.replaying;
        s = State{};
        s.replaying = replaying;
        return;
    }
    const uint8_t kind = guest::rd<uint8_t>(gm + kPoll);
    const uint8_t state = guest::rd<uint8_t>(gm + kPoll + 1);
    const bool area = kind == kKindArea && state >= 1;
    if (area && s.seen.open && state < s.seen.state) s.seen = Seen{};   // a new poll in place of the last one
    if (area) {
        s.seen.open = true;
        s.seen.state = state;
        s.seen.requester = guest::rd<uint8_t>(gm + kPoll + 2);
        s.seen.target = guest::rd<uint8_t>(gm + kPoll + 3);
        if (state == kStateVote && !s.seen.preset && s.seen.requester != own_slot() && preset_yes(c, s.seen.requester)) {
            s.seen.preset = true;
            NXLOG_I(kTag, "Co-op travel: this player's vote on player %u's move to stage %u starts as yes (a No in the poll replaces it)",
                    s.seen.requester, s.seen.target);
        }
    }
    if (poll_open(gm) && state >= 1) drop_absent(gm);   // the host: a participant that left holds no poll open, of any kind
    if (s.seen.open && (!area || state >= kStateEnd)) {
        // Ended (or replaced): a yes is carried out now; a poll that ended with no result from the game leaves a held move off.
        if (s.seen.decided && s.seen.yes) {
            on_passed(c, s, s.seen);
        } else if (!s.seen.decided && s.held.on && s.seen.requester == own_slot()) {
            NXLOG_I(kTag, "Co-op travel: the poll on the host's %s to stage %u ended with no result (called off); %s",
                    s.held.kind == Kind::Gate ? "gate" : "move", s.held.stage, s.held.kind == Kind::Gate ? "the gate stays closed" : "the move is off");
            s.held = Held{};
        }
        s.seen = area ? Seen{true, true, false, true, state, s.seen.requester, s.seen.target} : Seen{};   // a lingering end is not re-run
    }
    if (s.walk_stage && current_stage(gm) == s.walk_stage) s.walk_stage = 0;   // arrived: the walk is over
    watch_departure(s, gm);
    make_move(c, s, gm);
    ask_refused(c, s, gm);
}

bool moving() {
    if (st().departing) return true;
    const uint64_t gm = game_state();
    return gm && guest::rd<uint32_t>(gm + kTripRecord) < kRecordReady;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::travel

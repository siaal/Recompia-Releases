// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's shared event history (pkp_coop_internal.h). When a talk or a scene ends, the game writes what it
// leaves behind (which scene was played, which conversation was seen, how far each story line got) into the save of the player
// who was in it, on that player's process only: the other members kept offering the same conversations, and the story lines that
// wait for that scene never moved on in their saves (nor in the authority's, which is the group's save). Every process shares the
// played scenes and seen conversations (EventHistory) and every member takes what any member has (a union: a member that is behind
// never takes one away). The story lines are a field of the group record (pkp_coop_group.cpp): a member's own steps go to the
// authority (StoryLines), which makes them through the bus's own step, and every member takes the authority's lines from the record.
//
// The game, 2.0.1 (modding-docs coop-v2/EVENT-END-RE.md). The event runner's state 4 (0x47e140) writes, for the scene id s (1..2998)
// and the event id e of the slot's event:
//   save root + 0x4a2cec + s / 8     m_playedContentsSkitFlag (CMNDAT): bit s & 7, set by kPlayed(s, 1), the runner its only caller.
//   save root + 0x4a4100 + row       m_storyQuestUIState (CMNDAT; a group record field, pkp_coop_group.cpp, so on a member the
//                                    authority's): kQuestUi(s) moves the rows of table slot 0x1a9 tied to s to 5
//                                    (their first time also gives the row's character its friendship) or 3. Each row only once.
//   save root + 0x73b2f8 + row       m_crossTalkV2 (CMNDAT), rows 1..300 (event id -> row, map 0xa59bc0): bit 0 at state 4 (bit 1, from
//                                    the cleanup 0x47f360 and 0x2c6bc0, is not known well enough to share). The game has no setter
//                                    (the writes are inline). The conversation pickers (0x30fa0, 0x474b00, 0x4d3820, 0x4d3bc4,
//                                    0x3abbe0, 0x955f20) offer only rows whose bit 0 (or 0 and 1) is clear: a row seen on one process
//                                    was offered again on the others.
//   save root + 0x4a4410 + b * 0x10  the story lines b = 1..0xfe (m_StoryId / m_StoryCounter / m_StoryConditionFlags, CMNDAT): +8 u8
//                                    the line's id (1..0xfe valid), +0xa s16 its step (>= 0 valid), +0xc u16 one bit per condition of
//                                    that step (the unused bits are set). The event bus 0x10d260 (GM + 0xd0) sets the bits of the
//                                    conditions "scene s ended"; once all 16 are set, kStep(entry) moves the line to its next step:
//                                    it runs that step's actions (story flags, abilities, a stage flag: no scene and no talk), sets
//                                    the new step's bits from what already holds, and moves the lines that wait for this one.
//                                    The bus entries are 3 bytes at GM + 0xd0 + 1 + k * 3: +0 the line b, +2 busy (0x10b960 sets it
//                                    around its own kStep call). kStoryOn(b) is the bus's gate (the story on, or a line that runs
//                                    always).
// Left alone: the quest flag (the story's quest states carry it), the contents notices (the contents scheduler's part), the scene's
// own end actions 0x481b40 (they queue events on the talker's slot), the replay counters (m_skitHistoryV7, no reader) and m_flags
// bit 8 of event 0xe0f (one script condition; no setter).
// Rules on a receiver, at a safe moment (in the group's world, can walk, talks to no one): a played scene that is clear here is
// played here through kPlayed and kQuestUi; a seen conversation row gets the bits it lacks. Each process reads the two areas each
// frame and shares what grew, and all of it every kAllEvery seconds and when it joins and at a member's pull.
// The story lines (the record's field 8). A member's line moves on its own process when its own scene ends (its bus sets the bits,
// kStep runs the step's actions there: story flags, abilities, a stage flag, the trainer level; the town register is the
// authority's, pkp_coop_story.cpp on_town_action). Each frame a member compares its lines with the record's copy: a line ahead of
// the record's (started here and not there, or the same id at a later step, or at the same step with bits the record's lacks) is
// held over the record (group::hold_bytes, so the record does not take the step back, also over an area load) and sent to the
// authority (StoryLines), again every kAgain while the record does not show it, the hold renewed with each ask (the authority steps
// a line only while it is in the line's area), up to kAskTries asks. The hold ends (group::let_go) once the record's line is level
// with what was asked or is another line; when it ran out first, the asked line is let go and the record's is taken. So at a
// join a member's lines that are further than the group's are asked once (the "highest wins once" of PLAN.md 3.5), and after that
// every step a member makes is made by the authority. On the authority, at a safe moment (a step runs world actions), a member's line
// with the same id that is a step behind here gets all its bits and one kStep, repeated each frame until it is level, and one at the
// same step gets the bits it lacks (kStep once all are set). A line that kStep does not move gets its own bits back, and is let go
// after kStepTries tries; the record then shows the member the authority's line.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <bitset>
#include <cstring>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::events {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kLineInvalid{"events.line_invalid", journal::Area::Quest, 30.0};

constexpr uint64_t kPlayedFlags = 0x4a2cec;   // save root +: the played-scene bits
constexpr uint32_t kSceneMax = layout::kPlaySceneMax;   // scene ids 1..2999 (it was 2998: scene 2999 was never shared)
constexpr size_t kPlayedBytes = kSceneMax / 8 + 1;
constexpr uint64_t kSeenRows = 0x73b2f8;      // save root +: the conversation rows
constexpr size_t kRowCount = 301;             // rows 0..300 (1..300 used)
constexpr uint8_t kRowBits = 0x01;   // bit 0: seen to the end (state 4)
constexpr uint64_t kLines = layout::kSaveStoryLines;   // save root + b * kLineSize
constexpr uint64_t kLineSize = layout::kStoryLineSize, kLineId = layout::kStoryLineData, kLineStep = 0xa, kLineBits = 0xc;
constexpr size_t kLineData = layout::kStoryLineDataEnd - layout::kStoryLineData;   // the bytes of a line the record holds
constexpr uint32_t kLineMax = 0xfe;
constexpr uint16_t kAllBits = 0xffff;
constexpr uint64_t kBus = 0xd0;               // GM +: the event bus
constexpr size_t kBusEntries = 255;           // GM + 0xd0 + 1 + k * 3
constexpr uint64_t kPlayed = 0x117650;        // (s, 1): the played bit
constexpr uint64_t kQuestUi = 0x1188c0;       // (s): the quest UI rows tied to s
constexpr uint64_t kStoryOn = 0x10bc94;       // (b) -> bit 0: the bus may move line b
constexpr uint64_t kStep = 0x10b580;          // (&entry): line *entry moves on while its bits are all set
constexpr double kAllEvery = 30.0;
constexpr double kAgain = 5.0;                // a member: a line asked of the authority that the record does not show, asked again
constexpr unsigned kAskTries = 24;            // and its hold renewed with each ask, this many times (2 min: the authority may be in
                                              // another area, where the line's bus entry is not loaded)
constexpr double kWantEnd = 150.0;            // the authority: a member's asked line not asked again this long is let go (census
                                              // A-190: the member lets go after kAskTries; the authority kept the want for ever);
                                              // past the trip window, so a want held over the authority's own area load stays
constexpr refuse::Reason kWantGivenUp{"events.line_want_given_up", journal::Area::Event, 0.0};
constexpr group::Domain kLinesField = group::Domain::StoryLines;
constexpr unsigned kApplyPerTick = 16;        // played scenes per frame
constexpr unsigned kStepsPerTick = 4;         // kStep calls per frame
constexpr unsigned kStepTries = 8;

struct Line {
    uint8_t id = 0;
    int16_t step = -1;
    uint16_t bits = 0;
};
bool operator==(const Line& a, const Line& b) { return a.id == b.id && a.step == b.step && a.bits == b.bits; }

struct State {
    uint8_t played_seen[kPlayedBytes] = {};   // what was last sent (or taken from a member)
    uint8_t rows_seen[kRowCount] = {};
    std::bitset<kSceneMax + 1> played_want;   // another member played it, not played here yet
    uint8_t played_origin[kSceneMax + 1] = {};
    uint8_t rows_want[kRowCount] = {};        // bits another member has, not set here yet
    // The authority: members' lines to make here.
    Line lines_want[kLineMax + 1];            // the furthest a member asked for (id 0: none)
    uint8_t line_origin[kLineMax + 1] = {};
    uint8_t line_tries[kLineMax + 1] = {};
    double line_asked[kLineMax + 1] = {};     // its last ask
    std::bitset<kLineMax + 1> line_waits;     // logged once: a line a member asked for waits here (not started, not on the bus)
    // A member: its own lines asked of the authority.
    Line asked[kLineMax + 1];                 // the line last asked for (id 0: none)
    uint8_t asked_bytes[kLineMax + 1][kLineData] = {};   // its +8..+0xd as asked, held over the record
    uint8_t asks[kLineMax + 1] = {};          // asks of that line made
    std::bitset<kLineMax + 1> asking;         // asked, the record does not show it yet, the hold still on
    double asked_at = -1e9;
    bool have_seen = false;
    bool send_all = true;
    double all_at = 0.0;
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return r && guest::ok(r + kPlayedFlags, kPlayedBytes) && guest::ok(r + kSeenRows, kRowCount) &&
                   guest::ok(r + kLines, (kLineMax + 1) * kLineSize)
               ? r
               : 0;
}
uint64_t bus() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!guest::ok(gm + kBus, 8)) return 0;
    const uint64_t b = guest::rd<uint64_t>(gm + kBus);
    return b && guest::ok(b, 1 + kBusEntries * 3) ? b : 0;
}

bool played(uint64_t root, uint32_t s) { return guest::rd<uint8_t>(root + kPlayedFlags + (s >> 3)) & (1u << (s & 7)); }
Line line(uint64_t root, uint32_t b) {
    const uint64_t at = root + kLines + b * kLineSize;
    Line l;
    l.id = guest::rd<uint8_t>(at + kLineId);
    l.step = guest::rd<int16_t>(at + kLineStep);
    l.bits = guest::rd<uint16_t>(at + kLineBits);
    return l;
}
bool valid(const Line& l) { return l.id >= 1 && l.id <= kLineMax && l.step >= 0; }
// The record's line b (its +8..+0xd bytes as the group record's copy has them); id 0 without one.
Line record_line(uint32_t b) {
    uint8_t d[kLineData];
    Line l;
    if (!group::bytes(kLinesField, b * kLineSize + kLineId, d, sizeof d)) return l;
    l.id = d[0];
    l.step = static_cast<int16_t>(d[2] | d[3] << 8);
    l.bits = static_cast<uint16_t>(d[4] | d[5] << 8);
    return l;
}
// Line a is further than line b: started where b is not, or the same line at a later step or with more of the step's bits.
bool further(const Line& a, const Line& b) {
    if (!valid(a)) return false;
    if (!valid(b)) return true;
    return a.id == b.id && (a.step > b.step || (a.step == b.step && (a.bits & ~b.bits)));
}
// The record's line is level with what was asked (or is another line now): the ask is over.
bool shows(const Line& rec, const Line& asked) {
    if (!valid(rec)) return false;
    return rec.id != asked.id || rec.step > asked.step || (rec.step == asked.step && (rec.bits & asked.bits) == asked.bits);
}

bool shared_here() { return (session_bits() & layout::kSessionOnline) && link::in_session(); }
bool safe_now(bool in_game) {
    return link::in_group_world() && session::can_walk(in_game) && !talk::talking();
}

// EventHistory: the played bits and the conversation rows, whole (they are small), when anything grew since the last send or (all)
// always. false: the send failed, and it goes again at the next read.
bool share_history(uint64_t root, bool all) {
    State& s = st();
    uint8_t played_now[kPlayedBytes], rows_now[kRowCount];
    for (size_t i = 0; i < kPlayedBytes; ++i) played_now[i] = guest::rd<uint8_t>(root + kPlayedFlags + i);
    played_now[0] &= 0xfe;   // scene 0 is no scene
    for (size_t i = 0; i < kRowCount; ++i) rows_now[i] = guest::rd<uint8_t>(root + kSeenRows + i) & kRowBits;
    rows_now[0] = 0;
    bool grew = all || !s.have_seen;
    for (size_t i = 0; i < kPlayedBytes && !grew; ++i) grew = played_now[i] & ~s.played_seen[i];
    for (size_t i = 0; i < kRowCount && !grew; ++i) grew = rows_now[i] & ~s.rows_seen[i];
    if (!grew) return true;
    wire::Writer w(link::self());
    w.u16(static_cast<uint16_t>(kPlayedBytes)).bytes(played_now, kPlayedBytes);
    w.u16(static_cast<uint16_t>(kRowCount)).bytes(rows_now, kRowCount);
    if (!link::share(wire::Type::EventHistory, w.take())) return false;
    if (s.have_seen)
        for (uint32_t id = 1; id <= kSceneMax; ++id)
            if ((played_now[id >> 3] & ~s.played_seen[id >> 3]) & (1u << (id & 7)))
                NXLOG_I(kTag, "Co-op events: scene %u played here, shared", id);
    std::memcpy(s.played_seen, played_now, kPlayedBytes);
    std::memcpy(s.rows_seen, rows_now, kRowCount);
    return true;
}

// A member: its lines ahead of the record's are held and asked of the authority (StoryLines); the asks the record shows end.
void ask_lines(uint64_t root) {
    State& s = st();
    if (link::is_authority() || !group::have(kLinesField)) return;
    std::vector<uint8_t> ask;
    const double now = qpc::seconds();
    const bool again = now - s.asked_at >= kAgain;
    for (uint32_t b = 1; b <= kLineMax; ++b) {
        const Line here = line(root, b), rec = record_line(b);
        const uint64_t at = b * kLineSize + kLineId;
        if (s.asked[b].id && shows(rec, s.asked[b])) {   // the authority made it: the record's line is the group's again
            group::let_go(kLinesField, at, kLineData);
            if (s.asking.test(b))
                journal::Rec(journal::Area::Event, "line shown")
                    .in("line=%u id=%u step=%d asked %u times", b, s.asked[b].id, s.asked[b].step, s.asks[b])
                    .out("the group's record shows id %u step %d", rec.id, rec.step)
                    .ok(true);
            s.asked[b] = Line{};
            s.asking.reset(b);
            continue;
        }
        if (further(here, rec) && !(here == s.asked[b])) {   // a step of this player's own, not asked yet
            std::memcpy(s.asked_bytes[b], reinterpret_cast<const void*>(root + kLines + at), kLineData);
            group::hold_bytes(kLinesField, at, s.asked_bytes[b], kLineData);
            const bool first = !s.asked[b].id;
            s.asked[b] = here;
            s.asks[b] = 1;
            s.asking.set(b);
            ask.push_back(static_cast<uint8_t>(b));
            journal::Rec(journal::Area::Event, "line ask")
                .in("line=%u id=%u step=%d bits=0x%04x (the record's: id %u step %d)", b, here.id, here.step, here.bits, rec.id, rec.step)
                .out("held over the group's record, asked of the authority")
                .note(first ? "this player's own step" : "a further step of a line already asked")
                .note("its end: a \"line shown\" line");
            continue;
        }
        if (!s.asking.test(b)) {
            if (s.asked[b].id && here == rec) s.asked[b] = Line{};   // given up, and the record's line taken here since
            continue;
        }
        bool held = false;   // a byte the record already had is let go on its own: the hold is on while any byte of the line is held
        for (size_t k = 0; k < kLineData; ++k) held |= group::held(kLinesField, at + k, 0xff);
        if (!held) {   // the hold ran out: the authority did not make it; the record's line is taken
            s.asking.reset(b);
            journal::Rec(journal::Area::Event, "line shown")
                .in("line=%u id=%u step=%d asked %u times", b, s.asked[b].id, s.asked[b].step, s.asks[b])
                .refused("the group's record never showed it before the hold ran out; the record's line (id %u step %d) taken here",
                         rec.id, rec.step);
            continue;
        }
        if (!again) continue;
        if (s.asks[b] >= kAskTries) {   // the authority never stepped it: the hold is left to run out, the record's line then taken
            if (s.asks[b] == kAskTries) {
                ++s.asks[b];
                NXLOG_W(kTag, "Co-op events: story line %u (id %u, step %d) asked %u times, the authority has not stepped it; no more asks",
                        b, s.asked[b].id, s.asked[b].step, kAskTries);
            }
            continue;
        }
        ++s.asks[b];
        group::hold_bytes(kLinesField, at, s.asked_bytes[b], kLineData);   // the authority may step it only when in the line's area
        ask.push_back(static_cast<uint8_t>(b));
    }
    if (ask.empty()) return;
    wire::Writer w(link::self());
    w.u8(static_cast<uint8_t>(ask.size()));
    for (uint8_t b : ask) w.u8(b).u8(s.asked[b].id).u16(static_cast<uint16_t>(s.asked[b].step)).u16(s.asked[b].bits);
    if (link::to_authority(wire::Type::StoryLines, w.take())) s.asked_at = now;
}

// The bus entry of line b (0: none in this stage).
uint64_t entry_of(uint64_t gm_bus, uint32_t b) {
    for (size_t k = 0; k < kBusEntries; ++k) {
        const uint64_t e = gm_bus + 1 + k * 3;
        if (guest::rd<uint8_t>(e) == b) return e;
    }
    return 0;
}

// Plays the waiting scenes here (their bits, then the quest UI rows), up to kApplyPerTick.
void apply_played(::Ctx* c, uint64_t root) {
    State& s = st();
    unsigned done = 0;
    for (uint32_t id = 1; id <= kSceneMax && done < kApplyPerTick; ++id) {
        if (!s.played_want.test(id)) continue;
        s.played_want.reset(id);
        if (played(root, id)) continue;   // played here meanwhile
        ++done;
        guest::call(c, base() + kPlayed, id, 1);
        guest::call(c, base() + kQuestUi, id);
        if (played(root, id)) s.played_seen[id >> 3] |= static_cast<uint8_t>(1u << (id & 7));   // ours now: not sent back as new
        NXLOG_I(kTag, "Co-op events: scene %u from node %u marked played here", id, s.played_origin[id]);
        const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
        journal::Rec(journal::Area::Event, "scene marked")
            .in("scene=%u from n%u stage=%u", id, s.played_origin[id], gm ? guest::rd<uint8_t>(gm + layout::kStateStage) : 0xffu)
            .out("marked only: played bit %s, quest UI row set", played(root, id) ? "set" : "NOT set")
            .expect("played bit set")
            .ok(played(root, id))
            .note("the scene's own commands (world effects: doors, collision, objects) did not run here");
    }
}

// Gives the conversation rows the bits another member has (the game's own write: an OR into the row byte).
void apply_rows(uint64_t root) {
    State& s = st();
    for (size_t row = 1; row < kRowCount; ++row) {
        const uint8_t want = s.rows_want[row];
        if (!want) continue;
        s.rows_want[row] = 0;
        const uint8_t now = guest::rd<uint8_t>(root + kSeenRows + row);
        if ((now & want) == want) continue;
        guest::wr<uint8_t>(root + kSeenRows + row, static_cast<uint8_t>(now | want));
        s.rows_seen[row] |= want;
        NXLOG_I(kTag, "Co-op events: conversation row %zu seen by a member, marked here (bits %u)", row, want);
    }
}

// Moves the story lines that are behind another member's, through the bus's own step, up to kStepsPerTick calls.
void apply_lines(::Ctx* c, uint64_t root) {
    State& s = st();
    const double now = qpc::seconds();
    for (uint32_t b = 1; b <= kLineMax; ++b) {
        if (!s.lines_want[b].id || now - s.line_asked[b] < kWantEnd) continue;
        refuse::say(kWantGivenUp, s.line_origin[b], "story line %u (id %u, step %d) from n%u given up: not asked again for %.0f s (the "
                    "member let it go; %s here)", b, s.lines_want[b].id, s.lines_want[b].step, s.line_origin[b], now - s.line_asked[b],
                    s.line_waits.test(b) ? "it waited, not on this stage's bus" : "not stepped");
        s.lines_want[b] = Line{};
        s.line_tries[b] = 0;
        s.line_waits.reset(b);
    }
    const uint64_t gm_bus = bus();
    if (!gm_bus) return;
    unsigned steps = 0;
    for (uint32_t b = 1; b <= kLineMax && steps < kStepsPerTick; ++b) {
        const Line want = s.lines_want[b];
        if (!want.id) continue;
        const Line here = line(root, b);
        const bool level = valid(here) && (here.step > want.step || (here.step == want.step && (here.bits & want.bits) == want.bits));
        if (level || (valid(here) && here.id != want.id)) {
            // C-31 (RE-Q10-Q19-Q20 Q19): a step action 6 (the town register) ran on the process that stepped the line, and the
            // authority's line is at or past the member's step: it stepped it itself (or loaded it from its save), so nothing runs here.
            NXLOG_I(kTag, "Co-op events: story line %u (id %u) from node %u: step %d here %s the member's %d; no step run here (a "
                    "town register of that step was made when this process stepped it)", b, want.id, s.line_origin[b], here.step,
                    level ? "is at or past" : "is another line than", want.step);
            s.lines_want[b] = Line{};
            s.line_tries[b] = 0;
            s.line_waits.reset(b);
            continue;
        }
        // A line starts at a stage start (0x10aaa8 from 0xb2f00, on every process from the same quest states): one not started here
        // yet, or not on this stage's bus, waits for that.
        const uint64_t entry = valid(here) ? entry_of(gm_bus, b) : 0;
        if (!entry) {
            if (!s.line_waits.test(b))
                NXLOG_I(kTag, "Co-op events: story line %u from node %u (step %d) waits: %s here", b, s.line_origin[b], want.step,
                        valid(here) ? "not on this stage's event bus" : "not started");
            s.line_waits.set(b);
            continue;
        }
        if (guest::rd<uint8_t>(entry + 2) || !(guest::call(c, base() + kStoryOn, b) & 1)) continue;   // not now
        s.line_waits.reset(b);
        const uint16_t bits = here.step < want.step ? kAllBits : static_cast<uint16_t>(here.bits | want.bits);
        guest::wr<uint16_t>(root + kLines + b * kLineSize + kLineBits, bits);
        if (bits == kAllBits) {
            ++steps;
            guest::wr<uint8_t>(entry + 2, 1);
            guest::call(c, base() + kStep, entry);
            guest::wr<uint8_t>(entry + 2, 0);
        }
        Line after = line(root, b);
        if (here.step < want.step && after.step == here.step) {   // it did not move: its own bits back, so nothing is faked
            guest::wr<uint16_t>(root + kLines + b * kLineSize + kLineBits, here.bits);
            after.bits = here.bits;
        }
        NXLOG_I(kTag, "Co-op events: story line %u (id %u) from node %u: step %d -> %d here (the member's %d)", b, want.id,
                s.line_origin[b], here.step, after.step, want.step);
        journal::Rec(journal::Area::Event, "line step")
            .in("line=%u id=%u from n%u: here step %d, the member's %d", b, want.id, s.line_origin[b], here.step, want.step)
            .out("step %d -> %d here (the group record shows it at the next look)", here.step, after.step)
            .expect("step %d", here.step < want.step ? here.step + 1 : want.step)
            .ok(after.step > here.step || after.step >= want.step);   // a member further ahead moves one step a call
        if (after.step == here.step && bits == kAllBits && ++s.line_tries[b] >= kStepTries) {
            journal::Rec(journal::Area::Event, "line step")
                .in("line=%u id=%u from n%u: here step %d, the member's %d", b, want.id, s.line_origin[b], here.step, want.step)
                .refused("the bus's step does not move it on here after %u tries; let go (the record shows the member this line)",
                         kStepTries);
            s.lines_want[b] = Line{};
            s.line_tries[b] = 0;
        }
    }
}

}  // namespace

void on_history_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    State& s = st();
    const uint16_t np = r.u16();
    std::vector<uint8_t> p(np);
    r.bytes(p.data(), np);
    const uint16_t nr = r.u16();
    std::vector<uint8_t> rows(nr);
    r.bytes(rows.data(), nr);
    if (!r.ok() || !shared_here()) return;
    const uint64_t root = save_root();
    if (!root) return;
    for (uint32_t id = 1; id <= kSceneMax && (id >> 3) < np; ++id) {
        if (!(p[id >> 3] & (1u << (id & 7))) || played(root, id) || s.played_want.test(id)) continue;
        s.played_want.set(id);
        s.played_origin[id] = origin;
    }
    for (size_t row = 1; row < kRowCount && row < nr; ++row) {
        const uint8_t lack = rows[row] & kRowBits & ~guest::rd<uint8_t>(root + kSeenRows + row);
        s.rows_want[row] |= lack;
    }
}

void on_lines_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    State& s = st();
    const uint8_t n = r.u8();
    if (!r.ok() || !shared_here() || !link::is_authority()) {
        refuse::say(kLineInvalid, origin, "StoryLines from node %u ignored: %s", origin,
                    !r.ok() ? "short body" : !shared_here() ? "not shared here" : "this process is not the authority");
        return;
    }
    for (uint8_t k = 0; k < n; ++k) {
        const uint8_t b = r.u8();
        Line l;
        l.id = r.u8();
        l.step = static_cast<int16_t>(r.u16());
        l.bits = r.u16();
        if (!r.ok()) return;
        if (b < 1 || b > kLineMax || !valid(l)) {
            refuse::say(kLineInvalid, origin, "a story line from node %u skipped: slot %u id %u step %d bits 0x%x", origin, b, l.id, l.step, l.bits);
            continue;
        }
        Line& want = s.lines_want[b];
        const bool further = !want.id || want.id != l.id || l.step > want.step;
        if (further) {
            want = l;
            s.line_origin[b] = origin;
            s.line_tries[b] = 0;
        } else if (l.step == want.step) {
            want.bits |= l.bits;
        }
        s.line_asked[b] = qpc::seconds();
    }
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    const uint64_t root = save_root();
    if (!root || !shared_here()) return;
    if (c && safe_now(in_game)) {
        apply_rows(root);
        apply_played(c, root);
        // A line's step runs that step's actions, some of them world ones (kind 6: the house arrival 0x9bdf50): the authority's save is
        // the group's, so only the authority moves its lines on for a member; a member's own lines move by its own scenes.
        if (link::is_authority()) apply_lines(c, root);
    }
    ask_lines(root);   // every frame, before the group record's take writes the lines (pkp_coop.cpp's order)
    const double now = qpc::seconds();
    const bool all = s.send_all || now - s.all_at >= kAllEvery;
    const bool sent = share_history(root, all);
    s.have_seen = true;
    if (!sent || !all) return;
    s.send_all = false;
    s.all_at = now;
}

void on_session_change() {
    State& s = st();
    s = State{};
}

void send_whole() { st().send_all = true; }

bool whole_due() { return st().send_all; }

bool asking_lines() { return st().asking.any(); }

// The digest's repair (pkp_coop_digest.cpp): the scenes wait in the same queue EventHistory fills, marked played at a safe moment.
size_t repair_scenes(const digest::Entries& theirs, int origin) {
    State& s = st();
    const uint64_t root = save_root();
    if (!root || !shared_here()) return 0;
    size_t queued = 0;
    for (const digest::Entry& e : theirs) {
        if (e.id < 1 || e.id > kSceneMax || !e.value || played(root, e.id) || s.played_want.test(e.id)) continue;
        s.played_want.set(e.id);
        s.played_origin[e.id] = static_cast<uint8_t>(origin);
        ++queued;
    }
    return queued;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::events

// The digests' reader (pkp_coop_digest.cpp): the scenes the save has played.
namespace nxrt::games::pkp::coop::digest {

bool scenes(Entries& out) {
    const uint64_t root = coop::events::save_root();
    if (!root) return false;
    for (uint32_t id = 1; id <= coop::events::kSceneMax; ++id)
        if (coop::events::played(root, id)) out.push_back({id, 1});
    return true;
}

}  // namespace nxrt::games::pkp::coop::digest

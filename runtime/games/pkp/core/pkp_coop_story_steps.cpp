// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's quest steps (pkp_coop_internal.h). RE: modding-docs coop-v2/sync-overhaul (PLAN.md section 6
// slice 5, RE-Q9-Q10-pump.md sections 2, 3, 5 and 6, IMPL-5-members.md).
//
// A member does not step the story (pkp_coop_memberhold.cpp: its pump, its content matcher and its stage-start contents arm are
// held). Its quests move to the states the authority shares (story::target: the StoryStates and StoryDigest messages,
// pkp_coop_story.cpp), here, on the game thread outside the trip window, when the pump itself could run (story::pump_open: the
// story bit, 0x538750() clear, the link wait, 0x1186ec(0) not busy). What a pump step writes, and who carries it on a member now
// (RE-Q9-Q10 section 2 and 3):
//   the state byte                         written here through the game's setter 0x5d865c (story::write_state), once per quest
//   the effect sets, B at the complete (3), A at the close (4)
//                                          run here through the game's own 0x11c0a4(QL, id, set) before the state, as the pump
//                                          does; its dispatcher 0x11b214 runs on a member only the kinds a member needs
//                                          (story::on_quest_effect): the personal kinds' popups and the skill switch, the quest
//                                          music, the clock override, the story bytes 0x04 0x14 0x27 0x29
//   the content post (3) and cancel (4)    the authority's (its scheduler is the group's)
//   story lines and step actions, the mission UI byte, the quest abilities (close)
//                                          group record fields (pkp_coop_group.cpp: story lines, trainer level, save flag, stage
//                                          and town flags, mission UI, abilities with their map refresh)
//   the friendship bump of the mission UI step, the markers, the autosave nudge
//                                          the authority's (friendship), local and not needed (markers, autosave)
//   the lists                              rebuilt as at a stage start (story::relist), once per pass: the ask path of
//                                          pkp_coop_quests.cpp walks lists C and B, and a quest one of whose prerequisites closed
//                                          here is listed by its own state
// Effect 0x15 closes another quest X from state 1 straight to 4 without its sets (0x1226c0 -> 0x11bf9c; quests 482 and 486): before a
// pass the crossed sets of every quest it steps are read with 0x11e520 (id, slot, set, out), and a quest a 0x15 command there
// names takes its state alone. A 0x15 that arrives in an earlier pass than the quest it closes is not seen (a pass takes what the
// authority shared until then; the two move in the same pump frame there, so in the same share).
// A step is live when this member had caught up once since its last area entry (a pass found nothing owed, after the authority's
// whole story came in a StoryDigest, so a join's backlog is never live) and it is the last step
// to the quest's target: only then do its popups and its music play. An area entry reloads the save (RE-Q1-Q2 Q1), so what its load
// lost is owed again, as replays, and a set is run again only after one. Every earlier step is a replay: the personal kinds whose bytes
// the union parts carry (moves 0x02, recipes 0x03, tips 0x30) and the music are not run, the rest are (bit sets, and the clock
// override of quests 8, 9 and 17 in id order, so a member far behind ends released as the authority is).
// A state below the member's own is never written: a member ahead keeps its own (it asks nothing; the authority's states reach it).
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::steps {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint32_t kQuestMax = layout::kQuestWordCount;
constexpr uint8_t kComplete = 3, kClosed = 4;
constexpr uint64_t kCommandOf = 0x11e520;   // (id, slot 0..3, set: 0 A / 1 B, out): the quest row's effect command (0x11c0a4's read)
constexpr unsigned kSlots = 4;
constexpr uint8_t kCloseOther = 0x15;       // effect 0x15: u16 +2 the quest it closes from state 1
constexpr size_t kCommandBytes = 0x20;      // out: u8 kind +0, u16 args +2 .. +0x11

struct State {
    bool caught_up = false;   // a pass found nothing owed after a whole story (a digest): later steps are live
    bool running = false;     // a set of ours runs (story::on_quest_effect asks)
    bool live = false;        // and it is live
    alignas(8) uint8_t command[kCommandBytes] = {};
    std::vector<uint8_t> closed_by;   // per quest: named by a 0x15 of a step in this pass
    uint8_t ran_to[kQuestMax] = {};   // per quest, this area entry: the state its sets were last run up to (a state the setter
                                      // did not take is written again at the next pass, its sets are not run again)
    uint32_t epoch = 0;               // the area entry ran_to belongs to (entry::epoch)
};
State& st() {
    static State s;
    return s;
}

// The quest (id) a 0x15 command in set `close` of quest id names, recorded in closed_by.
void note_closes(::Ctx* c, uint32_t id, bool close) {
    State& s = st();
    for (unsigned slot = 0; slot < kSlots; ++slot) {
        std::memset(s.command, 0, sizeof s.command);
        guest::call(c, base() + kCommandOf, id, slot, close ? 0 : 1, reinterpret_cast<uint64_t>(s.command));
        if (s.command[0] != kCloseOther) continue;
        uint16_t other = 0;
        std::memcpy(&other, s.command + 2, sizeof other);
        if (other - 1u < kQuestMax) s.closed_by[other - 1u] = 1;
    }
}

void run_set(::Ctx* c, uint32_t id, bool close, bool live) {
    State& s = st();
    s.running = true;
    s.live = live;
    story::run_set(c, id, close);
    s.running = false;
    s.live = false;
}

}  // namespace

void tick(::Ctx* c) {
    State& s = st();
    if (!quests::member_rules() || !story::pump_open(c)) return;
    if (s.epoch != entry::epoch()) {   // an area entry reloaded the save: what its load lost is owed again, as a replay
        s.epoch = entry::epoch();
        std::memset(s.ran_to, 0, sizeof s.ran_to);
        s.caught_up = false;
    }
    struct Owed {
        uint32_t id;
        uint8_t from, to;
    };
    std::vector<Owed> owed;
    bool targets = false;
    for (uint32_t id = 1; id <= kQuestMax; ++id) {
        const uint8_t to = story::target(id);
        if (!to) continue;
        targets = true;
        const int here = story::quest_state(id);
        if (here < 0) return;   // the save is not readable this frame
        if (to > here) owed.push_back({id, static_cast<uint8_t>(here), to});
    }
    if (owed.empty()) {
        s.caught_up |= targets && story::digest_taken();   // a single early StoryStates is not the whole story yet
        return;
    }
    s.closed_by.assign(kQuestMax, 0);
    for (const Owed& o : owed) {
        if (o.from < kComplete && o.to >= kComplete) note_closes(c, o.id, false);
        if (o.from < kClosed && o.to >= kClosed) note_closes(c, o.id, true);
    }
    unsigned completes = 0, closes = 0, alone = 0, written = 0, live_steps = 0;
    for (const Owed& o : owed) {
        const uint8_t from = std::max(o.from, s.ran_to[o.id - 1]);
        if (s.closed_by[o.id - 1]) {
            ++alone;
        } else {
            if (from < kComplete && o.to >= kComplete) {
                const bool live = s.caught_up && o.to == kComplete;
                run_set(c, o.id, false, live);
                ++completes;
                live_steps += live;
            }
            if (from < kClosed && o.to >= kClosed) {
                run_set(c, o.id, true, s.caught_up);
                ++closes;
                live_steps += s.caught_up;
            }
        }
        s.ran_to[o.id - 1] = std::max(s.ran_to[o.id - 1], o.to);
        if (story::write_state(c, o.id, o.to)) ++written;
        if (owed.size() <= 8)
            NXLOG_I(kTag, "Co-op story: quest %u moved here to the authority's state %u (from %u)%s", o.id, o.to, o.from,
                    s.closed_by[o.id - 1] ? ", closed by another quest's effect 0x15: its state alone" : "");
    }
    const bool relisted = story::relist(c);
    if (owed.size() > 8) NXLOG_I(kTag, "Co-op story: %zu quests moved here to the authority's states", owed.size());
    journal::Rec rec(journal::Area::Quest, "member steps");
    rec.in("quests=%zu %s", owed.size(), s.caught_up ? "live" : "replay (joining)")
        .out("set B %u, set A %u (%u live), state alone %u, written %u of %zu, lists %s", completes, closes, live_steps, alone, written,
             owed.size(), relisted ? "rebuilt" : "not rebuilt (their gate is closed)");
    if (written != owed.size()) rec.note("a state the setter did not take is tried again at the next pass").warn();
}

bool running() { return st().running; }

bool live() { return st().live; }

void on_session_change() {
    State& s = st();
    s.caught_up = false;
    std::memset(s.ran_to, 0, sizeof s.ran_to);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::steps

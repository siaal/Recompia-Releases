// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's quest steps (pkp_coop_internal.h). RE: modding-docs coop-v2/sync-overhaul (PLAN.md section 6
// slice 5, RE-Q9-Q10-pump.md sections 2, 3, 5 and 6, IMPL-5-members.md).
//
// A member does not step its quests (pkp_coop_memberhold.cpp: its pump and its flagged walk are held). Its quests move to the
// states the authority shares (story::target: the StoryStates and StoryDigest messages,
// pkp_coop_story.cpp), here, on the game thread outside the trip window, when the pump itself could run (story::pump_open: the
// story bit, 0x538750() clear, the link wait, 0x1186ec(0) not busy). What a pump step writes, and who carries it on a member now
// (RE-Q9-Q10 section 2 and 3):
//   the state byte                         written here through the game's setter 0x5d865c (story::write_state), once per quest
//   the effect sets, B at the complete (3), A at the close (4)
//                                          run here through the game's own 0x11c0a4(QL, id, set) before the state, as the pump
//                                          does; its dispatcher 0x11b214 runs on a member only the kinds a member needs
//                                          (story::on_quest_effect): the personal kinds' popups and the skill switch, the quest
//                                          music, the clock override, the story bytes 0x04 0x14 0x27 0x29
//   the content post (3) and cancel (4)    here too, after the set (story::post_content, story::cancel_content): every process
//                                          runs its own content records now, under the record claims (pkp_coop_claims.h); not
//                                          for a quest a 0x15 closes alone (the game's 0x1226c0 posts and cancels nothing)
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
// A state below the member's own is written only when the digests' pull says so (story::lower_due: the quests domain differed in
// three digests in a row, the authority is the truth): the authority's state through the setter alone, no sets run, the lists rebuilt.
// A state the setter does not take is tried again every kRetryGap seconds under a claim (lease kind StepWrite, one per quest): after
// kWriteTries tries it is given up (one line) until the quest's target changes or an area entry.
// Lines when the steps cannot run: the pump closed (or the save unreadable) for kWaitLine seconds while states are owed, and how long
// once it opens; no StoryDigest kNoDigestLine seconds after the first target (no step is ever live without one).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::steps {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint32_t kQuestMax = layout::kQuestWordCount;
constexpr uint8_t kComplete = 3, kClosed = 4;
constexpr uint64_t kCommandOf = 0x11e520;   // (id, slot 0..3, set: 0 A / 1 B, out): the quest row's effect command (0x11c0a4's read)
constexpr unsigned kSlots = 4;
constexpr uint8_t kCloseOther = 0x15;       // effect 0x15: u16 +2 the quest it closes from state 1. The only kind that closes another quest
                                            // (RE-Q19: no other kind reaches the state setter or the close; kind 0x02's event is a quest flag
                                            // source, not a close). It closes with the close step alone: the pump's set A effects, the
                                            // follow-up unlock 0x11c220 and the content cancel run only in the pump 0x11b660.
constexpr size_t kCommandBytes = 0x20;      // out: u8 kind +0, u16 args +2 .. +0x11
constexpr double kRetryGap = 2.0;           // a state the setter did not take: tried again this long after
constexpr uint8_t kWriteTries = 4;          // tries (the claim's looks) before the write is given up
constexpr double kWaitLine = 30.0;          // owed states waiting on a closed pump this long: one line
constexpr double kNoDigestLine = 30.0;      // targets but no StoryDigest this long after the first: one line

// The claim of a write the setter did not take (key: the quest id): a look counts (unknown) only when a try was refused since the
// last one, so a closed pump does not use up the tries; the give-up stops them.
lease::Live check_write(uint64_t key, int);
void give_up_write(uint64_t key, int, const char* why);
constexpr lease::Kind kWrite{lease::KindId::StepWrite, "step write", kRetryGap, false, &check_write, &give_up_write, kWriteTries, true};

struct State {
    bool caught_up = false;   // a pass found nothing owed after a whole story (a digest): later steps are live
    bool running = false;     // a set of ours runs (story::on_quest_effect asks)
    bool live = false;        // and it is live
    alignas(8) uint8_t command[kCommandBytes] = {};
    std::vector<uint8_t> closed_by;   // per quest: named by a 0x15 of a step in this pass
    uint8_t ran_to[kQuestMax] = {};   // per quest, this area entry: the state its sets were last run up to (a state the setter
                                      // did not take is written again at the next pass, its sets are not run again)
    uint32_t epoch = 0;               // the area entry ran_to belongs to (entry::epoch)
    double retry_at[kQuestMax] = {};      // per quest: a refused write is tried again then
    uint8_t refused_to[kQuestMax] = {};   // per quest: the target a write was refused for (its claim is held)
    uint8_t gave_up_to[kQuestMax] = {};   // per quest: the target the write was given up for (0: none)
    bool tried[kQuestMax] = {};           // per quest: a try was refused since the claim's last look
    double closed_since = 0;              // the pump closed (or the save unreadable) while states were owed (0: not waiting)
    const char* closed_why = nullptr;
    bool closed_logged = false;
    double first_target_at = 0;           // the first target this session (the no-digest line)
    bool no_digest_logged = false;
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

lease::Live check_write(uint64_t key, int) {
    State& s = st();
    if (key - 1 >= kQuestMax) return lease::Live::Unknown;
    const bool tried = s.tried[key - 1];
    s.tried[key - 1] = false;
    return tried ? lease::Live::Unknown : lease::Live::Yes;
}

void give_up_write(uint64_t key, int, const char* why) {
    State& s = st();
    if (key - 1 >= kQuestMax) return;
    const uint32_t i = static_cast<uint32_t>(key) - 1;
    s.gave_up_to[i] = s.refused_to[i];
    s.refused_to[i] = 0;
    NXLOG_W(kTag, "Co-op story: quest %u: the setter did not take state %u here after %u tries (%s): given up until its target "
            "changes or an area entry (state %d here)", i + 1, s.gave_up_to[i], kWriteTries, why, story::quest_state(i + 1));
    journal::Rec(journal::Area::Quest, "member steps")
        .in("id=%u to=%u here=%d", i + 1, s.gave_up_to[i], story::quest_state(i + 1))
        .out("write given up: %s", why)
        .warn();
}

// A write the setter did not take: its claim (the first time for this target), its next try kRetryGap from now.
void refused(uint32_t id, uint8_t to, double now) {
    State& s = st();
    s.retry_at[id - 1] = now + kRetryGap;
    s.tried[id - 1] = true;
    if (s.refused_to[id - 1] == to && lease::held(kWrite, id)) return;
    s.refused_to[id - 1] = to;
    lease::take(kWrite, id, link::self());
    NXLOG_W(kTag, "Co-op story: quest %u: the setter did not take state %u here (state %d): tried again every %.0f s, %u times at most",
            id, to, story::quest_state(id), kRetryGap, kWriteTries);
}

// The write took (or its target went): its claim ends.
void written(uint32_t id) {
    State& s = st();
    if (!s.refused_to[id - 1]) return;
    s.refused_to[id - 1] = 0;
    lease::end(lease::find(kWrite, id), "the setter took it");
}

// Why the steps wait: one line kWaitLine seconds into a wait with states owed, and one when it ends.
bool owed_now() {
    for (uint32_t id = 1; id <= kQuestMax; ++id) {
        const uint8_t to = story::target(id);
        if (to && story::quest_state(id) >= 0 && to > story::quest_state(id)) return true;
    }
    return false;
}

void wait_edge(bool waiting, const char* why) {
    State& s = st();
    const double now = qpc::seconds();
    if (!waiting) {
        if (s.closed_since && s.closed_logged)
            NXLOG_I(kTag, "Co-op story: this member's steps run again after %.0f s (%s)", now - s.closed_since, s.closed_why);
        s.closed_since = 0;
        s.closed_logged = false;
        return;
    }
    if (!s.closed_since) {
        s.closed_since = now;
        s.closed_why = why;
        return;
    }
    if (s.closed_logged || now - s.closed_since < kWaitLine) return;
    if (!owed_now()) {   // nothing owed: looked at again a kWaitLine later
        s.closed_since = now;
        return;
    }
    s.closed_logged = true;
    NXLOG_W(kTag, "Co-op story: this member's steps wait: %s for %.0f s with the authority's states owed here", why, now - s.closed_since);
    journal::Rec(journal::Area::Quest, "member steps").in("waiting %.0f s", now - s.closed_since).out("not run: %s", why).warn();
}

// The complete's content post on this member: 1 when posted; its line either way.
unsigned post(::Ctx* c, uint32_t id) {
    const char* why = "";
    const uint32_t content = story::post_content(c, id, &why);
    if (content)
        NXLOG_I(kTag, "Co-op story: quest %u complete here: its content %u posted (its records run here under the record claims)", id,
                content);
    else
        NXLOG_I(kTag, "Co-op story: quest %u complete here: no content posted (%s)", id, why);
    return content ? 1 : 0;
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
    if (!quests::member_rules()) return;
    if (!story::pump_open(c)) {
        wait_edge(true, "the pump is closed (the story bit, 0x538750, the link wait or busy)");
        return;
    }
    if (s.epoch != entry::epoch()) {   // an area entry reloaded the save: what its load lost is owed again, as a replay
        s.epoch = entry::epoch();
        std::memset(s.ran_to, 0, sizeof s.ran_to);
        std::memset(s.gave_up_to, 0, sizeof s.gave_up_to);   // a given-up write is tried again in the new area
        s.caught_up = false;
    }
    const double now = qpc::seconds();
    struct Owed {
        uint32_t id;
        uint8_t from, to;
        bool lower;   // the digests' pull: written down to the authority's state, no sets
    };
    std::vector<Owed> owed;
    bool targets = false;
    unsigned waiting = 0;
    for (uint32_t id = 1; id <= kQuestMax; ++id) {
        const uint8_t to = story::target(id);
        if (!to) {
            story::lower_done(id);
            continue;
        }
        targets = true;
        const int here = story::quest_state(id);
        if (here < 0) {   // the save is not readable this frame
            wait_edge(true, "the save is not readable");
            return;
        }
        const bool lower = story::lower_due(id) && to < here;
        if (story::lower_due(id) && !lower) story::lower_done(id);
        if (to == here) written(id);
        if (to <= here && !lower) continue;
        if (s.gave_up_to[id - 1]) {
            if (s.gave_up_to[id - 1] == to) continue;
            s.gave_up_to[id - 1] = 0;   // a new target: tried again
        }
        if (s.refused_to[id - 1] && s.refused_to[id - 1] != to) written(id);   // the target moved on: the old write's claim ends
        if (now < s.retry_at[id - 1]) {
            ++waiting;
            continue;
        }
        owed.push_back({id, static_cast<uint8_t>(here), to, lower});
    }
    wait_edge(false, nullptr);
    if (targets && !s.first_target_at) s.first_target_at = now;
    if (targets && !story::digest_taken() && !s.no_digest_logged && now - s.first_target_at >= kNoDigestLine) {
        s.no_digest_logged = true;
        NXLOG_W(kTag, "Co-op story: no StoryDigest from the authority %.0f s after its first states: this member's steps stay replays "
                "(no popups, no music) until one comes", now - s.first_target_at);
    }
    if (owed.empty()) {
        s.caught_up |= targets && !waiting && story::digest_taken();   // a single early StoryStates is not the whole story yet
        return;
    }
    s.closed_by.assign(kQuestMax, 0);
    for (const Owed& o : owed) {
        if (o.lower) continue;
        if (o.from < kComplete && o.to >= kComplete) note_closes(c, o.id, false);
        if (o.from < kClosed && o.to >= kClosed) note_closes(c, o.id, true);
    }
    unsigned completes = 0, closes = 0, alone = 0, wrote = 0, live_steps = 0, lowered = 0, refusals = 0, posts = 0, cancels = 0;
    for (const Owed& o : owed) {
        if (o.lower) {   // the authority is the truth: its lower state through the setter alone; the sets from it run again later
            ++lowered;
            s.ran_to[o.id - 1] = o.to;
            if (story::write_state(c, o.id, o.to)) {
                ++wrote;
                written(o.id);
                story::lower_done(o.id);
            } else {   // still due: tried again with the others' retries
                ++refusals;
                refused(o.id, o.to, now);
            }
            NXLOG_W(kTag, "Co-op story: quest %u lowered here to the authority's state %u (from %u): the digests' pull, no sets run", o.id,
                    o.to, o.from);
            continue;
        }
        const uint8_t from = std::max(o.from, s.ran_to[o.id - 1]);
        if (s.closed_by[o.id - 1]) {
            ++alone;
        } else {
            if (from < kComplete && o.to >= kComplete) {
                const bool live = s.caught_up && o.to == kComplete;
                run_set(c, o.id, false, live);
                ++completes;
                live_steps += live;
                if (o.to == kComplete) posts += post(c, o.id);   // a quest that closes in the same pass has its content cancelled
            }
            if (from < kClosed && o.to >= kClosed) {
                run_set(c, o.id, true, s.caught_up);
                ++closes;
                live_steps += s.caught_up;
                story::cancel_content(c, o.id);
                ++cancels;
            }
        }
        s.ran_to[o.id - 1] = std::max(s.ran_to[o.id - 1], o.to);
        if (story::write_state(c, o.id, o.to)) {
            ++wrote;
            written(o.id);
        } else {
            ++refusals;
            refused(o.id, o.to, now);
        }
        if (owed.size() <= 8)
            NXLOG_I(kTag, "Co-op story: quest %u moved here to the authority's state %u (from %u)%s", o.id, o.to, o.from,
                    s.closed_by[o.id - 1] ? ", closed by another quest's effect 0x15: its state alone" : "");
    }
    const bool relisted = story::relist(c);
    if (owed.size() > 8) NXLOG_I(kTag, "Co-op story: %zu quests moved here to the authority's states", owed.size());
    journal::Rec rec(journal::Area::Quest, "member steps");
    rec.in("quests=%zu %s", owed.size(), s.caught_up ? "live" : "replay (joining)")
        .out("set B %u, set A %u (%u live), state alone %u, lowered %u, written %u of %zu, contents posted %u cancelled %u, lists %s",
             completes, closes, live_steps, alone, lowered, wrote, owed.size(), posts, cancels,
             relisted ? "rebuilt" : "not rebuilt (their gate is closed)");
    if (refusals) rec.note("%u states the setter did not take: tried again in %.0f s (%u tries at most)", refusals, kRetryGap, kWriteTries);
}

bool running() { return st().running; }

bool live() { return st().live; }

void on_session_change() {
    State& s = st();
    s.caught_up = false;
    std::memset(s.ran_to, 0, sizeof s.ran_to);
    std::memset(s.retry_at, 0, sizeof s.retry_at);   // the claims end with the session (lease)
    std::memset(s.refused_to, 0, sizeof s.refused_to);
    std::memset(s.gave_up_to, 0, sizeof s.gave_up_to);
    std::memset(s.tried, 0, sizeof s.tried);
    s.closed_since = 0;
    s.closed_logged = false;
    s.first_target_at = 0;
    s.no_digest_logged = false;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::steps

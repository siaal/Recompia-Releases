// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, what a member's game does not run of the story (pkp_coop_internal.h). RE: modding-docs
// coop-v2/sync-overhaul (PLAN.md section 6 slice 5, RE-Q9-Q10-pump.md sections 2-4, RE-Q5-Q11-Q14-scheduler.md Q11,
// RE-Q2d-Q4-Q11.md Q11, IMPL-5-members.md).
//
// The authority alone steps the group's quests: its quest pump moves quests on, and the states reach the members
// (pkp_coop_story.cpp, pkp_coop_story_steps.cpp: a member's step posts and cancels its own contents there). A member's own pump
// stepped a quest whose flag its save still held and fought the received states. So on a member in the host's world (the game's own
// session bits: the visit role and the visitor bit, the same test as the world effects' skip, so it holds from the first entry,
// before the channel is up) two entries return at once:
//   0x11b600(QL), the quest pump: it steps a quest only on its flag (start 0x11bc60, complete 0x11bd3c with the content post
//     0x11c4a0, close 0x11bf9c with the story lines 0x10d3a0, the mission UI 0x118be0, the quest abilities 0x11a800 and the content
//     cancel 0x11c3a0). On a member no flag is set by the game (pkp_coop_quests.cpp skips or asks every set), but a flag its save
//     still holds would make the member step that quest on its own once it is listed. What a member needs of a step comes from
//     its own path now (story steps: the effects a member needs, the content post and cancel, then the state).
//   0x119f60(QL, w1), the flagged quests' walk of list C: the pump's first call (at 0x11b628, w1 0) and the stage start's (0xb2920
//     at 0xb2b78, w1 1, right before the contents arm 0x11a2c0). For a list-C quest whose flag 0x5d86e4 is set it starts the quest
//     (0x11bc60, state 2), or, when 0x11b938(id) is 1..100, completes it at once (0x11bd3c: set B, state 3, the content post
//     0x11c4a0); with w1 1 the ids 0x321..0x3e8 also need 0x11d338. A flag a member's save still holds would step that quest on the
//     member at every area entry, out of the pump. It also drops list C's closed (state 4) entries (0x11b800); on a member they
//     stay until the next list rebuild, which nothing on a member walks in between (the pump is held). Its empty-list exit returns
//     with x0 untouched, so the hold returns the same way.
// The content records are not held here any more (slice R14): a member's matcher, its stage start's contents arm and its run queue
// run, and the record claims (pkp_coop_claims.h) decide on which process each queued record runs.
// The condition list A timers (0xba660), the condition passes 0x119920 and their asks, the list rebuild and the event bus steps of
// 0xba660 run as before.
// The holds wait for a channel that never comes for at most kJoiningMax (census B-W20: a member in the host's world whose co-op
// channel never joined its session stepped no quest, and no authority stepped them for it): Joining (pkp_coop_standing.h) that
// long, the game's own pump runs again with a warning line, and it is held again as soon as the channel is in (Member). The record
// claims let go the same way (pkp_coop_claims.cpp).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_journal.h"

#include <atomic>
#include <cstdint>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::memberhold {

namespace {

constexpr double kJoiningMax = 60.0;   // Joining this long: the holds let the game's own pump run

enum Held : unsigned { kPump, kFlagSteps, kKinds };
constexpr const char* kWhat[kKinds] = {"the quest pump 0x11b600", "the flagged quests' walk 0x119f60"};

struct State {
    std::atomic<uint32_t> held[kKinds] = {};   // since the last tick (the arm and the stage start's walk run on the GmSetupSub thread)
    uint32_t total[kKinds] = {};               // this session (game thread)
    bool told[kKinds] = {};                    // this session's first hold of each kind has its line
    std::atomic<bool> let_go{false};           // Joining for kJoiningMax: nothing is held (read on the hooks' threads)
    double joining_since = 0;                  // game thread: Joining since (0: not Joining)
};
State& st() {
    static State s;
    return s;
}

// A member in the host's world (link::visiting: Joining or Member, the game's visitor bit, read live on this hook's thread): from the
// GM reset that builds the bits, before the channel is up, the quests move by the authority's states.
bool member_here() {
    return link::visiting() && !(st().let_go.load(std::memory_order_relaxed) && link::standing() == link::Standing::Joining);
}

int hold(Held k) {
    st().held[k].fetch_add(1, std::memory_order_relaxed);
    return 1;
}

}  // namespace

int on_pump(::Ctx*) { return member_here() ? hold(kPump) : 0; }

int on_flag_steps(::Ctx*) { return member_here() ? hold(kFlagSteps) : 0; }

namespace {

// Joining with no channel for kJoiningMax lets go; the channel in (or the visit over) holds again.
void joining_tick(State& s) {
    const bool joining = link::standing() == link::Standing::Joining;
    const double now = qpc::seconds();
    if (!joining) {
        s.joining_since = 0;
        if (s.let_go.exchange(false, std::memory_order_relaxed))
            journal::Rec(journal::Area::Quest, "member hold")
                .in("standing %s", link::standing_name(link::standing()))
                .out("held again: the authority steps the quests");
        return;
    }
    if (s.joining_since == 0) s.joining_since = now;
    if (s.let_go.load(std::memory_order_relaxed) || now - s.joining_since < kJoiningMax) return;
    s.let_go.store(true, std::memory_order_relaxed);
    journal::Rec(journal::Area::Quest, "member hold")
        .in("in the host's world %.0f s with no co-op channel (standing Joining)", now - s.joining_since)
        .out("let go: this game's own quest pump runs until the channel is in")
        .warn();
}

}  // namespace

void tick() {
    State& s = st();
    joining_tick(s);
    for (unsigned k = 0; k < kKinds; ++k) {
        const uint32_t n = s.held[k].exchange(0, std::memory_order_relaxed);
        if (!n) continue;
        s.total[k] += n;
        if (s.told[k]) continue;
        s.told[k] = true;
        journal::Rec(journal::Area::Quest, "member hold")
            .in("%s, role=member", kWhat[k])
            .out("held: the authority steps the quests")
            .note("logged once per kind and session; the count is in the session's last line");
    }
}

void on_session_change(bool joined) {
    State& s = st();
    tick();
    if (joined) return;   // the holds count from the first entry, before the channel is up: the session goes on
    if (s.total[kPump] || s.total[kFlagSteps])
        journal::Rec(journal::Area::Quest, "member hold")
            .in("the session's holds")
            .out("pump %u, flagged walk %u", s.total[kPump], s.total[kFlagSteps]);
    for (unsigned k = 0; k < kKinds; ++k) {
        s.total[k] = 0;
        s.told[k] = false;
    }
}

void reset() {
    State& s = st();
    for (unsigned k = 0; k < kKinds; ++k) {
        s.held[k].store(0, std::memory_order_relaxed);
        s.total[k] = 0;
        s.told[k] = false;
    }
    s.let_go.store(false, std::memory_order_relaxed);
    s.joining_since = 0;
}

}  // namespace nxrt::games::pkp::coop::memberhold

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, what a member's game does not run of the story (pkp_coop_internal.h). RE: modding-docs
// coop-v2/sync-overhaul (PLAN.md section 6 slice 5, RE-Q9-Q10-pump.md sections 2-4, RE-Q5-Q11-Q14-scheduler.md Q11,
// RE-Q2d-Q4-Q11.md Q11, IMPL-5-members.md).
//
// The authority alone steps the group's story: its quest pump moves quests on, its contents scheduler SC = GM+0xd8 arms and runs
// the content records, and what they did reaches the members (the quest states, pkp_coop_story.cpp and pkp_coop_story_steps.cpp;
// the group record, pkp_coop_group.cpp; the routed scenes, pkp_coop_scenes_route.cpp). A member's own copies of the same machines
// ran on its own copy of the world and fought that: a record ran twice (once per process), the member's pump stepped a quest whose
// flag its save still held, and a content armed on the member counted for no one. So on a member in the host's world (the game's own
// session bits: the visit role and the visitor bit, the same test as the world effects' skip, so it holds from the first entry,
// before the channel is up) five entries return at once:
//   0x133020(list, &run slot, flags), the matcher: where a new record is chosen to run (callers: the notifier 0x1353a0 at 0x135518
//     / 0x135588, the three pollers 0x134880 / 0x134980 / 0x134a80 at 0x134908 / 0x134a08 / 0x134b08, which call it only for an
//     empty slot). Its "nothing matched" end: x0 = 1 (every caller branches past its queue call 0x1350c0 on bit 0) and the list's
//     cursor +0x4200 cleared. A slot that already holds a record stays as it is.
//   0x1350c0(SC, &run slot), the queue insert, after the co-op parts that watch it (pkp_coop_feed.cpp, pkp_coop_behalf.cpp): the
//     resume 0x132a40 calls it straight (at 0x132b9c, no matcher) for a record the member's save left mid-run (0xb2d20's force
//     arm). x0 = 1, "queued", without queueing: on 0 its callers free the record and clear the slot (0x134e2c, 0x132f00), on 1
//     they go on to the next slot, so the record stays parked in its slot and never runs here.
//   The tick 0xb50a0 itself still runs: it loads and frees the entries, steps the event bus phase byte GM+0xd0 +0x688 3 -> 4
//     that the event runner's state 5 waits on, applies the player push and runs the timers (Q11.2). Nothing is queued, so
//     0x1350c0, the run 0x131200 and the actions never run here. Edge records keep their done bit (+0x2c bit 0) as it was.
//   0x11a2c0(QL), the stage start's contents arm: its only caller is 0xb2920 at 0xb2b84 (GmSetupSub thread); for each list-B quest it
//     arms the quest's content fresh (0x11c4a0(SC, cid, 0)) unless a saved slot or an active entry holds it. The authority's call
//     (and the authority's re-arm at the entry, story::entry_rearm) runs as before.
//   0x11b600(QL), the quest pump: it steps a quest only on its flag (start 0x11bc60, complete 0x11bd3c with the content post
//     0x11c4a0, close 0x11bf9c with the story lines 0x10d3a0, the mission UI 0x118be0, the quest abilities 0x11a800 and the content
//     cancel 0x11c3a0). On a member no flag is set by the game (pkp_coop_quests.cpp skips or asks every set), but a flag its save
//     still holds would make the member step that quest on its own once it is listed. What a member needs of a step comes from
//     its own path now (story steps: the effects a member needs, then the state; the extras are group record fields).
//   0x119f60(QL, w1), the flagged quests' walk of list C: the pump's first call (at 0x11b628, w1 0) and the stage start's (0xb2920
//     at 0xb2b78, w1 1, right before the arm above). For a list-C quest whose flag 0x5d86e4 is set it starts the quest (0x11bc60,
//     state 2), or, when 0x11b938(id) is 1..100, completes it at once (0x11bd3c: set B, state 3, the content post 0x11c4a0); with
//     w1 1 the ids 0x321..0x3e8 also need 0x11d338. A flag a member's save still holds would step that quest on the member at every
//     area entry, out of the pump. It also drops list C's closed (state 4) entries (0x11b800); on a member they stay until the next
//     list rebuild, which nothing on a member walks in between (the pump is held). Its empty-list exit returns with x0 untouched,
//     so the hold returns the same way.
// The condition list A timers (0xba660), the condition passes 0x119920 and their asks, the list rebuild and the event bus steps of
// 0xba660 run as before.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <atomic>
#include <cstdint>

namespace nxrt::games::pkp::coop::memberhold {

namespace {

constexpr uint64_t kListCursor = 0x4200;   // a trigger list + : the matcher's cursor (u64; 0 when nothing matched)

enum Held : unsigned { kMatch, kQueue, kArm, kPump, kFlagSteps, kKinds };
constexpr const char* kWhat[kKinds] = {"the content matcher 0x133020", "the run queue insert 0x1350c0",
                                       "the stage start's contents arm 0x11a2c0", "the quest pump 0x11b600",
                                       "the flagged quests' walk 0x119f60"};

struct State {
    std::atomic<uint32_t> held[kKinds] = {};   // since the last tick (the arm and the stage start's walk run on the GmSetupSub thread)
    uint32_t total[kKinds] = {};               // this session (game thread)
    bool told[kKinds] = {};                    // this session's first hold of each kind has its line
};
State& st() {
    static State s;
    return s;
}

// A member in the host's world, by the game's own session bits.
bool member_here() { return role() == CoopRole::Visit && (session_bits() & layout::kSessionVisitor); }

int hold(Held k) {
    st().held[k].fetch_add(1, std::memory_order_relaxed);
    return 1;
}

}  // namespace

int on_match(::Ctx* c) {
    if (!member_here()) return 0;
    const uint64_t list = c->x[0];
    if (guest::ok(list + kListCursor, 8)) guest::wr<uint64_t>(list + kListCursor, 0);
    c->x[0] = 1;   // the matcher's own "nothing matched" end
    return hold(kMatch);
}

int on_queue(::Ctx* c) {
    if (!member_here()) return 0;
    c->x[0] = 1;   // "queued": the caller goes on, the record stays in its slot
    return hold(kQueue);
}

int on_arm(::Ctx*) { return member_here() ? hold(kArm) : 0; }

int on_pump(::Ctx*) { return member_here() ? hold(kPump) : 0; }

int on_flag_steps(::Ctx*) { return member_here() ? hold(kFlagSteps) : 0; }

void tick() {
    State& s = st();
    for (unsigned k = 0; k < kKinds; ++k) {
        const uint32_t n = s.held[k].exchange(0, std::memory_order_relaxed);
        if (!n) continue;
        s.total[k] += n;
        if (s.told[k]) continue;
        s.told[k] = true;
        journal::Rec(journal::Area::Quest, "member hold")
            .in("%s, role=member", kWhat[k])
            .out("held: the authority steps the story")
            .note("logged once per kind and session; the count is in the session's last line");
    }
}

void on_session_change(bool joined) {
    State& s = st();
    tick();
    if (joined) return;   // the holds count from the first entry, before the channel is up: the session goes on
    if (s.total[kMatch] || s.total[kQueue] || s.total[kArm] || s.total[kPump] || s.total[kFlagSteps])
        journal::Rec(journal::Area::Quest, "member hold")
            .in("the session's holds")
            .out("matcher %u, queue insert %u, contents arm %u, pump %u, flagged walk %u", s.total[kMatch], s.total[kQueue],
                 s.total[kArm], s.total[kPump], s.total[kFlagSteps]);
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
}

}  // namespace nxrt::games::pkp::coop::memberhold

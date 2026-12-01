// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a newly met creature moving in (pkp_coop_internal.h). A creature no player has befriended yet (its
// 0x180-byte friend record's "parents" user id +0x8..+0x17 is null) asks at its first talk whether it may live here, and the talk's
// end makes it the town's resident. Outside Cloud Island that end lands only for the host: a member's talk leaves the creature new.
//
// The game, 2.0.1:
//   0x4c024c        the talk handler: a creature with no parents (0x285100 false, 0x4c0618) takes the online host / visitor split
//                   at 0x4c06d4 (IsHost); pkp_coop_talk.cpp's TalkKind (midhook 0x4c06d8) already gives a member the host's talk.
//   0x481e2c        the talk event's end step (event runner state 5) calls, at 0x48235c, 0x3b9674(comp, &own user id R+0x13d3a89, 0,
//                   1) (comp = the creature's component: actor vt+0x408 + 0x2ca0, or the stand-in main+0x3567db0), then the dex step
//                   0x3b88b4 (pkp_coop_discovery.cpp's part).
//   0x3b9674(comp, &uid, w2, w3)  the befriend. For a creature with no parents (0x3b990c): a visitor outside Cloud Island whose
//                   AIState (R+0x7b26e8 + chara*0x1e0) byte +0xa is 0xc returns at once; w2 == 0 with 0x3b87f4 (own record +0x173
//                   set) returns; then 0x296770(comp, &uid); then, only on the host, offline, with GM+0x11 bit 0 or on Cloud Island
//                   (0x3b996c..0x3b9998), the resident block 0x3b999c..0x3b9afc (comp +0x10 = 1, the character status
//                   0x2a680c(actor, 1), the record's met date, +0x17c, 0x3b7630, 0x3b5a14); then 0x3b9b40(comp, w3 & 1, 0).
//   0x296770(comp, &uid)  the parents: returns for a null uid or a record that has parents. The host (or offline, or GM+0x11) writes
//                   record +0x8 = uid (0x296afc) and raises GameReplication kind 0xb (0x296b44: 0x4b1d54(GM+0x3bb620, 0xb, chara, 0)),
//                   whose member reader 0x57e3d4 copies +0x8..+0x1a into each member's copy. A member writes nothing, and sends the
//                   game's RequestSetNPCParents (host handler 0x54c5bc, which only calls 0x296770) only for the special characters
//                   (idx +0x39f2 in 0x400..0x40e) on Cloud Island (w22 at 0x2968d8, the test at 0x296b4c).
//   0x3b9b40(comp, w1, w2)  the settle step (the AIState reset, the moves the creature teaches 0x5d1620 (a set bit: once), +0x17c).
//                   A visitor whose actor +0x20 +0x264 is set only marks the talk delta +0x248 bit 2 (0x3b9c78), which the talk-end
//                   forward carries to the host, whose apply 0x2197a0 runs 0x3b9b40(comp, 1, !Cloud Island) (0x21badc). That is all
//                   of a member's talk that reaches the host: the parents and the resident block never do, so the host's creature
//                   stays new (it greets the host as new again) and no member's copy ever gets the parents.
//
// Here, a member in the session outside Cloud Island (quests::member_rules()): at 0x48235c (midhook on the `bl 0x3b9674`, x0 = comp)
// in a talk this player holds, for a creature its copy has no parents for, the creature (actor handle comp +0x8, chara comp +0xc, the
// stage) becomes an intent for the authority (pkp_coop_intents.cpp: sent once the talk has ended; it waits for its area and a safe
// moment there, since the member sends it once and that first talk does not come again). The member's own call runs as before.
// The authority finds the creature (0x333f10 on the handle: its component, or the stand-in when it is not loaded here: NoTarget; the
// chara must match) and, when it still has no parents (the "once": another member's or the host's own talk got there first: done),
// makes the host's own end-step call 0x3b9674(comp, &its own user id, 0, 1). The creature is then the host's resident, as when the
// host talks to it, and its parents reach every member by kind 0xb.
// The game's own forward runs 0x3b9b40 on the host a second time (in either order); with w2 = 1 that run skips 0x1be640, and the
// rest of it sets state and once-bits (0x5d1620 returns when the bit is set already).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstddef>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::newcomer {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kSkipped{"newcomer.skipped", journal::Area::Service, 30.0};
constexpr uint64_t kComponentOf = 0x333f10;   // (&u16 handle) -> the creature's component, or main + kNoComponent
constexpr uint64_t kNoComponent = 0x3567db0;
constexpr uint64_t kHasParents = 0x285100;    // (comp) -> bit 0: its record (as this process selects it) has a parents user id
constexpr uint64_t kBefriend = 0x3b9674;      // (comp, &u8[16] user id, w2, w3): the talk end step's call
constexpr uint64_t kCompHandle = 8, kCompChara = 0xc;

struct State {
    alignas(8) uint16_t handle_arg = 0;                     // 0x333f10's argument (guest addresses are host addresses)
    alignas(8) uint8_t uid_arg[layout::kUserIdSize] = {};   // 0x3b9674's user id
};
State& st() {
    static State s;
    return s;
}

uint8_t stage() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, layout::kStateStage + 1) ? guest::rd<uint8_t>(gm + layout::kStateStage) : 0;
}

}  // namespace

int on_befriend(::Ctx* c) {
    // Midhook 0x48235c in 0x481e2c, on its `bl 0x3b9674`: x0 = the creature's component (or the stand-in), x1 = &own user id.
    if (!quests::member_rules()) return 0;
    if (stage() == layout::kStageCloudIsland) {
        refuse::say(kSkipped, -1, "a first-talk end is not sent: Cloud Island");
        return 0;
    }
    const uint64_t comp = c->x[0];
    if (comp == base() + kNoComponent || !guest::ok(comp, kCompChara + 4)) {
        refuse::say(kSkipped, -1, "a first-talk end is not sent: no creature component (0x%llx)", static_cast<unsigned long long>(comp));
        return 0;
    }
    const uint32_t chara = guest::rd<uint32_t>(comp + kCompChara);
    if (chara >= layout::kFriendCount) {
        refuse::say(kSkipped, -1, "a first-talk end is not sent: chara %u is out of range", chara);
        return 0;
    }
    if (guest::call(c, base() + kHasParents, comp) & 1) {   // befriended already: 0x3b9674 takes its other path
        refuse::say(kSkipped, -1, "a first-talk end of chara %u is not sent: it is befriended already", chara);
        return 0;
    }
    if (!talk::talking()) {   // an event this player did not start by a talk: kept out (pkp_coop_friendship.cpp sends that step's gain: its table gate limits it; this befriend has no such gate)
        NXLOG_I(kTag, "Co-op newcomer: chara %u's first-talk end ran here, but this player holds no talk: not sent", chara);
        return 0;
    }
    intents::add(intents::Kind::Newcomer, stage(), guest::rd<uint16_t>(comp + kCompHandle) | chara << 16, 0);
    return 0;   // the member's own call runs on
}

bool valid_intent(const intents::Intent& it) {
    return (it.a >> 16) < layout::kFriendCount && it.b == 0 && it.stage != layout::kStageCloudIsland;
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    using intents::Verdict;
    State& s = st();
    const uint32_t chara = it.a >> 16;
    s.handle_arg = static_cast<uint16_t>(it.a);
    const uint64_t comp = guest::call(c, base() + kComponentOf, reinterpret_cast<uint64_t>(&s.handle_arg));
    if (!comp || comp == base() + kNoComponent || !guest::ok(comp, kCompChara + 4) || guest::rd<uint32_t>(comp + kCompChara) != chara)
        return {Verdict::NoTarget, 0, "the creature is not loaded here"};
    if (guest::call(c, base() + kHasParents, comp) & 1) return {Verdict::Done, 0, "it lives here already"};
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (!r || !guest::ok(r + layout::kOwnUserId, layout::kUserIdSize)) return {Verdict::Wait, 0, "no save here"};
    for (size_t i = 0; i < layout::kUserIdSize; ++i) s.uid_arg[i] = guest::rd<uint8_t>(r + layout::kOwnUserId + i);
    guest::call(c, base() + kBefriend, comp, reinterpret_cast<uint64_t>(s.uid_arg), 0, 1);
    return (guest::call(c, base() + kHasParents, comp) & 1) ? intents::Result{Verdict::Applied, 0, "befriended here: it has parents now"}
                                                            : intents::Result{Verdict::Applied, 0, "befriend made here, still no parents"};
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::newcomer

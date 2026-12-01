// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's escorts at the game's leave paths (pkp_coop_internal.h follow, the record in pkp_coop_follow.cpp):
// which leave an escort lets through, the story's releases, and a member's party leave on the authority. RE: modding-docs
// coop-v2/TANGROWTH-FOLLOW-RE.md sections 2 and 6, coop-v2/robustness/RE-Q7-Q9.md Q7.4, coop-v2/PARTY-CHECKS-RE.md section 13.
//
//   0x659588 (entry hook), the leave every path ends in. For a creature in the escort record it is decided by who called and the
//   call's own flags (w4: a scripted release, through 0x2a1dc0's x2; w5: x3, the busy refusal is not asked), not by a list of
//   callers (census A-210). In this order:
//     - this module's own calls run (own_call);
//     - the session's own teardown of a player that leaves (0x65a100, return 0x65a278) runs; the escort is attached to its new
//       leader;
//     - the escort end of a handed-in request (0x617d98, return 0x617e94, w4 = w5 = 0; it calls 0x659bf8 only after): the story
//       releases it, as the story's own leave does (RE-Q7-Q9 Q7.4: refused, the escort of requests 69, 84, 107, 108, 110, 114, 131,
//       134 and 140 would never end);
//     - its leader's own word, Part Ways (0x2df220, return 0x2df514; it passes w4 = 1, so it is told apart by its return first) or
//       the talk's "stop following" (0x551b40, return 0x551e60): released when no live story step owns it (no owner, its quest not
//       at 3); else refused with the player's line "This NPC is with you for the story." (#1034 and #991: a save mark nobody owns
//       is dismissed by its player). Any player can lead (on a member the authority is asked);
//     - 0x2a1dc0's call (return 0x2a1ea8) with w4 = 1: the scripted releases (0x11690c, 0x117b18, 0x117c28, ... each after 0x2a1f44):
//       the story releases it;
//     - 0x2a1dc0's call with w5 = 1 (our own leave, the trip filers' 0xbd254 / 0xbd788, the island trip's 0x99f0xx..0x99f7f4):
//       runs, and the escort stays in the record (the next look attaches it again where its creature is);
//     - every other leave (an AI or trip state's 0x2a1dc0 with w4 = w5 = 0, the player down 0x2d9258, unknown callers): refused,
//       logged by caller (the caller of 0x2a1dc0 is its frame's return [[x29]+8] at 0x659588's entry).
//   0x659bf8 (entry hook), the story's own leave, called by every scripted release right before the invited leave (0x2a1f44) and by
//   the escort end (0x617d98, after its leave): the story releases the creature. On the authority it is taken out of the record and
//   leaves; on the member that leads it, the release is asked of the authority, which does the same. A release on a member that
//   does not lead it changes nothing: a teammate who reaches a scene or a stage late does not end another player's escort.
//   0x2a1f44 (entry hook), the scripted release: it calls 0x659bf8 only for a creature that names a valid leader. An escort that
//   follows nobody at that moment (not attached yet in a stage just entered, its leader's places full) is released there instead,
//   or the next look would attach a creature the story has just placed (a contents `dc3` puts a creature on its spot this way).
//   The game clears the story mark there only for a creature in its story list (0x659d80), which an escort is not; so outside a
//   session this hook clears it in a host's save (and forgets its owner), or a creature that was an escort when the session closed
//   would come back as a story follower after the story released it.
//   Not here yet (TANGROWTH-FOLLOW-RE 6 D, the batch re-lift): a scripted release whose creature is not in this process's actor table
//   (0x123384, 0x117b18, 0x117d44, 0x12344c, 0x12cfb0, 0x12d09c return before 0x2a1f44): the owner's check ends such an escort when
//   its quest closes.
// A member's party leave (RequestPartyNPC +0x38 = 0, sent by 0x659588 on a visitor) carries the creature (+0x36) and the leader
// as the member sees it (+0x34), not who asks; the host's handler 0x5519bc detaches it from whoever leads it. The rule: a leave
// only ever takes a creature from the player who asked.
//   0x5519bc (entry hook), on the authority in the session: called only by the receive entry 0x547980 (return 0x547ab8), whose w21
//   is the sender's member index. The asker's player is the session player character (player manager +0x30..+0x48) whose member
//   index (u8 +0x5a38) is that; the leader's is the one whose actor id (+0x27fe) leads the creature. Both found and different:
//   refused, as handled (returns 0, so it is not sent again) and logged. Anything that cannot be told apart is the game's own.
#include "core/pkp_coop_follow_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::follow {

namespace {

constexpr uint64_t kLeaveNpc = 3;           // 0x659588: x3 = &u16 the creature's actor id
constexpr uint64_t kStoryLeaveNpc = 2;      // 0x659bf8: x2 = &u16 the creature's actor id
constexpr uint64_t kTeardownLeave = 0x65a278;   // 0x659588's return into 0x65a100, the teardown of a leaving player's party
constexpr uint64_t kEscortEnd = 0x617e94;   // 0x659588's return into 0x617d98, the escort end of a handed-in request
constexpr uint64_t kTalkLeave = 0x551e60;   // 0x659588's return into 0x551b40, the leave a talk asks for (talk commands 0x21 / 0x3c
                                            // through 0x45596c -> 0x472460): the player tells the creature to stop following
constexpr uint64_t kPartWays = 0x2df514;    // 0x659588's return from the Part Ways action (the player holds the follow key)
constexpr uint64_t kLeaveCall = 0x2a1ea8;   // 0x659588's return into 0x2a1dc0 (w4 = its x2 & 1, w5 = its x3 & 1)
constexpr uint64_t kDown = 0x2d9258;        // 0x659588's return into 0x2d90c0: the player is down, every follower leaves
constexpr uint64_t kPartyCall = 0x547ab8;   // the receive entry's return from a handler (blr at 0x547ab4)
constexpr int kSenderReg = 21;              // there: w21 = the sender's member index
constexpr uint64_t kMsgNpc = 0x36, kMsgJoin = 0x38, kMsgHome = 0x3a;   // RequestPartyNPC + : u16 creature, u8 join, u8 home-navi

// The caller of 0x2a1dc0 (TANGROWTH-FOLLOW-RE 2), by its return.
const char* leave_caller(uint64_t ret) {
    switch (ret) {
    case 0xbd814: case 0xbdc38: case 0xd01f0: case 0xd073c: return "a trip filer";
    case 0x31c380: case 0x32bc6c: case 0x349b8c: case 0x379bdc: case 0x39b61c: return "an AI state";
    case 0x7b0aa8: return "the area gate's walk";
    case 0xbd254: case 0xbd788: return "a trip filer (busy test off)";
    }
    return "another caller";
}

// What reached 0x659588, for the lines.
std::string leave_name(uint64_t from, bool w4, bool w5, uint64_t caller) {
    switch (from) {
    case kTeardownLeave: return "the teardown of a leaving player";
    case kEscortEnd: return "the escort end of a handed-in request";
    case kTalkLeave: return "a talk's stop following";
    case kPartWays: return "Part Ways";
    case kDown: return "the player down";
    case kLeaveCall:
        return journal::fmt("%s (0x2a1dc0 from main+0x%llx, %s)", leave_caller(caller), static_cast<unsigned long long>(caller),
                            w4 ? "scripted release" : w5 ? "busy test off" : "an AI or trip leave");
    }
    return journal::fmt("main+0x%llx", static_cast<unsigned long long>(from));
}

// The leave does not run (an escort's leave decided here): x0 = 0, handled.
int swallow(::Ctx* c) {
    c->x[0] = 0;
    return 1;
}

}  // namespace

int on_leave(::Ctx* c) {
    State& s = st();
    if (s.own_call || s.escorts.empty() || !link::in_session()) return 0;
    const uint64_t npc = c->x[kLeaveNpc];
    if (!guest::ok(npc, 2) || !valid_id(guest::rd<uint16_t>(npc))) return 0;
    const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, npc));
    const Escort* e = escort_of(data);
    if (!e) return 0;
    const uint64_t from = c->x[30] - base();
    const bool w4 = c->x[4] & 1, w5 = c->x[5] & 1;
    const uint64_t caller = c->x[29] && guest::ok(c->x[29] + 8, 8) ? guest::rd<uint64_t>(c->x[29] + 8) - base() : 0;
    const std::string what = leave_name(from, w4, w5, caller);
    if (from == kTeardownLeave) return 0;
    if (from == kEscortEnd || (from == kLeaveCall && w4)) {
        // The story releases it (the authority: out of the record, and release() made the leave; a member: the authority is asked).
        // A release the "again" rule keeps, or a member's that waits for the record, leaves nothing to run here.
        NXLOG_I(kTag, "Co-op follow: character %u: %s (w4 %u, w5 %u): the story releases it", data, what.c_str(), w4, w5);
        story_released(c, data);
        return swallow(c);
    }
    if (from == kPartWays || from == kTalkLeave) {
        dismissed(c, data, what.c_str());   // released when no live story step owns it, else refused with the player's line
        return swallow(c);
    }
    double& line_at = s.kept[uint64_t{data} << 32 | ((from ^ caller) & 0xffffffff)];
    const double now = qpc::seconds();
    const bool line = line_at == 0.0 || now - line_at >= kRefusedLineGap;
    if (line) line_at = now;
    if (from == kLeaveCall && w5) {   // not the story's word: the record keeps it, the next look attaches it again
        if (line)
            NXLOG_I(kTag, "Co-op follow: character %u: %s runs; it stays in the record as player %u's escort and is attached again",
                    data, what.c_str(), e->slot);
        return 0;
    }
    if (line)
        NXLOG_I(kTag, "Co-op follow: character %u stays the escort of player %u: a leave from %s (w4 %u, w5 %u) is not the story's "
                "release; owner %s, %s%s, node %u, save index %u, %s", data, e->slot, what.c_str(), w4, w5,
                owner::text(e->owner).c_str(), e->from_save ? "from the save's mark" : "asked for by a story",
                e->by_default ? " (led by default)" : "", e->node, e->index, link::is_authority() ? "here (the authority)" : "on a member");
    return swallow(c);
}

int on_story_leave(::Ctx* c) {
    if (st().own_call) return 0;
    const uint64_t npc = c->x[kStoryLeaveNpc];
    const uint16_t data = data_of(c, npc);
    if (!data) return 0;
    if (!link::in_session()) {
        // The story released it: in a host's save no mark stays behind for a creature that is not in the story's list, and the
        // group-state file keeps no owner for it.
        if (role() == CoopRole::Host) {
            const uint32_t index = save_index(c, npc);
            marks::put(index, false, false);
            owner::forget(static_cast<uint16_t>(index));
        }
        return 0;
    }
    story_released(c, data);
    return 0;   // the story's own leave runs on (its list holds no escort)
}

int on_story_release(::Ctx* c) {
    if (st().own_call || !link::in_session()) return 0;
    const uint64_t npc = c->x[0];
    const uint16_t data = data_of(c, npc);
    // A creature with a leader goes on to the story's own leave 0x659bf8, which answers for it (on_story_leave).
    if (data && !leader_here(c, npc)) story_released(c, data);
    return 0;
}

int on_party_request(::Ctx* c) {
    if (!link::in_session() || !link::is_authority() || c->x[30] != base() + kPartyCall) return 0;
    const uint64_t msg = c->x[0];
    if (!guest::ok(msg + kMsgNpc, kMsgHome - kMsgNpc + 1)) return 0;
    if (guest::rd<uint8_t>(msg + kMsgHome) || guest::rd<uint8_t>(msg + kMsgJoin)) return 0;   // a home-navi or a join: the game's
    const uint64_t npc = msg + kMsgNpc;
    const uint16_t leader = leader_here(c, npc);
    if (!leader) return 0;   // it follows nobody here: the handler's own leader test returns
    const uint32_t asker = static_cast<uint32_t>(c->x[kSenderReg]);
    const Players p = players(asker, leader);
    const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, npc));
    if (asker > kIndexMax || !p.of_index || p.index_of < 0) {
        NXLOG_I(kTag, "Co-op follow: member %u's party leave of character %u (actor 0x%x, led by player 0x%x): %s; the game's own leave "
                "runs", asker, data, guest::rd<uint16_t>(npc), leader,
                asker > kIndexMax || !p.of_index ? "the asker's player is not here" : "its leader is no player here");
        return 0;
    }
    if (p.of_index == leader) return 0;   // the asker's own follower: the game's leave (an escort is kept at the leave itself)
    c->x[0] = 0;   // handled: the sender does not send it again
    const uint16_t actor = guest::rd<uint16_t>(npc);
    Refused& r = st().refused[uint64_t{asker} << 32 | uint64_t{actor} << 16 | leader];
    const double now = qpc::seconds();
    if (r.line_at != 0.0 && now - r.line_at < kRefusedLineGap) {
        ++r.repeats;
        return 1;
    }
    NXLOG_I(kTag, "Co-op follow: member %u (player 0x%x) asked to take character %u (actor 0x%x) out of the party of member %d (player "
            "0x%x); refused, a leave only takes a creature from the player who asked (%u more refused since the last line)", asker,
            p.of_index, data, actor, p.index_of, leader, r.repeats);
    r.repeats = 0;
    r.line_at = now;
    return 1;
}

}  // namespace nxrt::games::pkp::coop::follow

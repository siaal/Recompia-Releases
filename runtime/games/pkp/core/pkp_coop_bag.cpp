// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the game's own bag writers that fight the records (pkp_coop_internal.h; RE: modding-docs coop-v2/P0-RE.md
// P0RE-11, coop/SAVE-BAG-RE.md, REJOIN-BAG-2-RE.md). In co-op each member's bag is a record of ours (pkp_coop_bags.cpp, PROJECT.md 6.7).
// Vanilla Link Play instead treats a visitor's bag as the host's to keep: the host holds a working copy of it (the mirror, fed from
// the records now), stores it in a per-user table S of its own save and hands it back at the next join; on top of that, stage loads,
// host saves and refused requests move or reset whole bags. Each such path is switched off here, on the side it runs on:
//   0x5728b4 (midhook, the host): in the join sync's bag piece 0x5727c0, the writer's `ldr x0, [x19, #8]` right before the stream
//     writes the one-byte found flag [x29 + 0x1c]. The flag is set to 0 there, so the host sends "no stored bag" and nothing more (a
//     first join's shape); the joiner keeps its own bag.
//   0x5afee0 (entry, every process): the end of every stage load clears the online bag on Cloud Island, and on a visitor in a session
//     (the visitor's bag emptied at each load while visiting). Skipped.
//   0x5affe0 (entry, every process) and 0x5b0d60 (entry): the stage load's step, and the end of a GameShare session, that move the bag
//     into the PC's storage and clear the online bag while the common block's share bit is set. Skipped; the bit is cleared, as the
//     game does after the move. (The GameShare start 0x5b0e00 is not hooked: no guest ever joins GameShare here, matchmaking ends as
//     cancelled, and split screen runs a process per window, so its start state never runs.)
//   0x5b0a60 (entry, the host): on Cloud Island, the host's own S entry written over its bag (overflow into the PC). Skipped.
//   0x5af6a0 (entry, the host): before a host save, each visitor's mirror (and on Cloud Island the host's own bag) stored into S.
//     Skipped: S is never read back into a bag in co-op, and the records are kept by pkp_coop_bags.cpp.
//   Six midhooks (a member): the member's handler of the host's answer to a request (0x226280) resets the whole selected bag to the
//     host's mirror when the host refused one of these request kinds ("Your items have been reset"). Each `cbz x0` right after the
//     bag selector 0x2ecc04 gets x0 = 0, so the game's own "no bag" path runs. Kind 0xb's null path also skips its wait release
//     0x46aa6c, which the hook calls itself. Kinds 0xf (PC storage), 0x19 and 0x1a (container), 0x1d (drop) and 0x1f took items out of the bag
//     before the request went: the record, which is not taken while a request is unanswered (pkp_coop_bags.cpp), still holds them
//     and is written back instead of the mirror. Kind 0xb (a talk's items, added) keeps the bag as it is. Kind 0x1e (a stand trade)
//     keeps the game's reset: its payment leaves the bag while the bag screen is still open, so the record can already lack it
//     (bug 10), and the host sets that member's mirror to the bag before the trade instead (bags::on_stand_trade), which the
//     reset then writes back, payment included.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstdint>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::bag {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kFoundFlag = 0x1c;   // 0x5727c0's frame: u8 at x29 + 0x1c, 1 when S holds the joiner's bag
constexpr int kFpReg = 29;
constexpr int kMemberReg = 20;          // w20: the member the join snapshot is for (low byte)
constexpr int kOutcomeReg = 19;         // kind 0xb's reply: w19 bit 0, the host's answer (the reset runs on 0, a refusal)
constexpr double kResetLogEvery = 1.0;

double& reset_logged_at() {
    static double at = -1e9;
    return at;
}

}  // namespace

int on_join_bag_send(::Ctx* c) {
    const uint64_t flag = c->x[kFpReg] + kFoundFlag;
    if (!guest::ok(flag, 1)) return 0;
    const uint8_t found = guest::rd<uint8_t>(flag);
    if (found) {
        guest::wr<uint8_t>(flag, 0);
        NXLOG_I(kTag, "Co-op bag: member %u joins with its own bag (this host's stored copy of it is not sent)",
                static_cast<unsigned>(c->x[kMemberReg] & 0xff));
    }
    return 0;
}

int on_stage_bag_clear(::Ctx*) { return 1; }

int on_bag_to_storage(::Ctx* c) {
    const uint64_t flags = c->x[0] + layout::kCommonFlags;
    if (guest::ok(flags, 1)) guest::wr<uint8_t>(flags, guest::rd<uint8_t>(flags) & ~layout::kCommonFlagShare);
    return 1;
}

int on_host_bag_store(::Ctx*) { return link::acting_authority() ? 1 : 0; }

// The reply's refusal resets are found, not listed: every `bl 0x2ecc04` (the bag selector) followed by `cbz x0` in 0x226280's handlers
// (RE-Q14-Q16-Q23.md Q16: seven in 2.0.1a). A midhook can only sit where the lift has a site, so the scan checks instead of installing:
// each one found is logged with whether a site hooks it, and one that no site hooks (a game update, a kind the table missed) is a
// warning, because there the game's own reset still wipes a member's bag.
void verify_refusal_sites(const uint64_t* hooked, size_t count) {
    constexpr uint64_t kFrom = 0x226280, kTo = 0x22b4a0, kSelector = 0x2ecc04, kKept = 0x226684;   // kKept: the stand trade, on purpose
    if (!guest::ok(base() + kFrom, kTo - kFrom)) return;
    unsigned found = 0, covered = 0, missing = 0;
    for (uint64_t at = kFrom; at + 8 <= kTo; at += 4) {
        const uint32_t bl = guest::rd<uint32_t>(base() + at), next = guest::rd<uint32_t>(base() + at + 4);
        if ((bl & 0xfc000000u) != 0x94000000u || (next & 0xff00001fu) != 0xb4000000u) continue;   // bl ..., then cbz x0
        int64_t imm = bl & 0x03ffffffu;
        if (imm & 0x02000000) imm -= 0x04000000;
        if (static_cast<uint64_t>(static_cast<int64_t>(at) + imm * 4) != kSelector) continue;
        const uint64_t site = at + 4;
        ++found;
        bool hooked_here = false;
        for (size_t i = 0; i < count; ++i) hooked_here = hooked_here || hooked[i] == site;
        if (hooked_here) {
            ++covered;
            NXLOG_I(kTag, "Co-op bag: refusal reset skipped at main+0x%llx", static_cast<unsigned long long>(site));
        } else if (site == kKept) {
            NXLOG_I(kTag, "Co-op bag: refusal reset at main+0x%llx kept on purpose (a stand trade: the host sets the mirror first)",
                    static_cast<unsigned long long>(site));
        } else {
            ++missing;
            NXLOG_W(kTag, "Co-op bag: refusal reset at main+0x%llx has no hook site: the game's own reset runs there (a refused request "
                          "wipes a member's bag to the host's copy)", static_cast<unsigned long long>(site));
        }
    }
    NXLOG_I(kTag, "Co-op bag: %u refusal resets found in the reply handlers, %u skipped, %u not hooked", found, covered, missing);
}

int on_refusal_reset(::Ctx* c, bool releases_wait) {
    if (!link::visiting() || !c->x[0]) return 0;
    c->x[0] = 0;
    if (releases_wait) guest::call(c, base() + layout::kResourceWaitEnd, c->x[kOutcomeReg] & 1);
    else bags::on_request_refused();
    const double now = qpc::seconds();
    if (now - reset_logged_at() >= kResetLogEvery) {
        reset_logged_at() = now;
        NXLOG_I(kTag, "Co-op bag: the host refused a request; its bag reset to the host's copy is skipped (%s)",
                releases_wait ? "a talk's items: the bag keeps them" : "the record is written back");
    }
    return 0;
}

}  // namespace nxrt::games::pkp::coop::bag

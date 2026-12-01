// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's warps and pushes of a record the authority runs for a member (co-op robustness plan R12, A-042; RE:
// modding-docs coop-v2/robustness/RE-Q7-Q9.md Q9). Three content actions move this process's own player: 0x4a6 "warp to a cell"
// 0x12af00(&cmd: +4 x, +8 y, +0xc z, +0x10 yaw), 0x4ab "warp to a stage point" 0x12b108(point id, second arg, yaw) and 0xe74 "push"
// 0x12dbb8(&cmd: +4 mode). Their arguments are plain stage data, so any process with that stage loaded can make them.
//
// On the authority, while a record runs for a member (actor::member_now(): a relayed notice, a chain, a credit), the action does not
// run (the entry hook returns 1: the handlers return nothing the interpreter reads, it steps by the action's own length) and is sent
// to that member (Warp). The member makes the same call, in the same stage only: a record belongs to a stage. Today only content 126
// record 2 (0x4ab, after scene 2699 ends) is ever relayed; the rule is generic. Nobody is reached (the member is gone, or in another
// stage): a line, the warp is not made. Not this part's: the ten stage-entry warps and the three box pushes are records of the
// player's own stage; a member runs no record until R14 (pkp_coop_memberhold.cpp), so those wait for it.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::warp {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kNotSent{"warp.not_sent", journal::Area::Event, 30.0};
constexpr refuse::Reason kNotMade{"warp.not_made", journal::Area::Event, 30.0};

enum class Kind : uint8_t { Cell = 1, Point = 2, Push = 3 };
// The handlers (main +) and the command words each reads.
constexpr uint64_t kCellFn = 0x12af00, kPointFn = 0x12b108, kPushFn = 0x12dbb8;
constexpr uint64_t kWord1 = 4, kWord2 = 8, kWord3 = 0xc, kWord4 = 0x10;   // a command's words after the action id

const char* kind_name(Kind k) {
    switch (k) {
    case Kind::Cell: return "warp to a cell";
    case Kind::Point: return "warp to a stage point";
    case Kind::Push: return "push";
    }
    return "?";
}

bool kind_of(uint64_t site, Kind* k) {
    switch (site) {
    case kCellFn: *k = Kind::Cell; return true;
    case kPointFn: *k = Kind::Point; return true;
    case kPushFn: *k = Kind::Push; return true;
    }
    return false;
}

}  // namespace

int on_action(::Ctx* c, uint64_t site) {
    Kind kind = Kind::Cell;
    if (!link::in_session() || !link::is_authority() || !kind_of(site, &kind)) return 0;
    actor::Cause cause;
    if (!actor::member_now(&cause)) return 0;
    uint32_t w[4] = {};
    if (kind == Kind::Point) {   // arguments in registers: the point id, its second arg, the yaw
        w[0] = static_cast<uint32_t>(c->x[0]);
        w[1] = static_cast<uint32_t>(c->x[1]);
        w[2] = static_cast<uint32_t>(c->x[2]);
    } else {   // x0 = the command: its words after the id
        const uint64_t at = c->x[0], n = kind == Kind::Cell ? kWord4 + 4 : kWord1 + 4;
        if (!guest::ok(at, n)) return 1;
        w[0] = guest::rd<uint32_t>(at + kWord1);
        if (kind == Kind::Cell) {
            w[1] = guest::rd<uint32_t>(at + kWord2);
            w[2] = guest::rd<uint32_t>(at + kWord3);
            w[3] = guest::rd<uint32_t>(at + kWord4);
        }
    }
    actor::Record rec;
    const bool have = actor::running(&rec);
    const bool sent = link::to_node(cause.node, wire::Type::Warp,
                                    wire::Writer(link::self()).u8(static_cast<uint8_t>(kind)).u8(stage_here()).u32(w[0]).u32(w[1])
                                        .u32(w[2]).u32(w[3]).take());
    if (sent) {
        NXLOG_I(kTag, "Co-op warp: content %u record %u ran here for %s: its %s (words %d, %d, %d, %d) is sent to node %d, not made here",
                have ? rec.content : 0, have ? rec.id : 0, actor::name(cause).c_str(), kind_name(kind), static_cast<int32_t>(w[0]),
                static_cast<int32_t>(w[1]), static_cast<int32_t>(w[2]), static_cast<int32_t>(w[3]), cause.node);
    } else {
        refuse::say(kNotSent, cause.node, "content %u record %u runs here for %s: its %s cannot be sent (no channel to that node); not "
                    "made here either", have ? rec.content : 0, have ? rec.id : 0, actor::name(cause).c_str(), kind_name(kind));
    }
    return 1;
}

void on_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r) {
    const auto kind = static_cast<Kind>(r.u8());
    const uint8_t stage = r.u8();
    uint32_t w[4];
    for (uint32_t& v : w) v = r.u32();
    if (!r.ok() || link::is_authority() || !link::in_session()) return;
    if (kind != Kind::Cell && kind != Kind::Point && kind != Kind::Push) return;
    if (stage != stage_here()) {
        refuse::say(kNotMade, from, "node %u's %s is for area %u; this player is in area %u: not made", origin, kind_name(kind), stage, stage_here());
        return;
    }
    // The command in the scratch below the game thread's stack (free inside a message handler), as contents::play makes one.
    const uint64_t sp = guest::scratch(c), cmd = sp + 0x10;
    uint64_t fn = kCellFn, a0 = cmd;
    guest::wr<uint32_t>(cmd, 0);   // the action id: the handlers do not read it
    for (uint64_t i = 0; i < 4; ++i) guest::wr<uint32_t>(cmd + kWord1 + 4 * i, w[i]);
    if (kind == Kind::Point) {
        fn = kPointFn;
        a0 = w[0];
    } else if (kind == Kind::Push) {
        fn = kPushFn;
    }
    guest::call(c, base() + fn, a0, w[1], w[2], 0, 0, sp);
    NXLOG_I(kTag, "Co-op warp: this player's %s made here for node %u's record (words %d, %d, %d, %d)", kind_name(kind), origin,
            static_cast<int32_t>(w[0]), static_cast<int32_t>(w[1]), static_cast<int32_t>(w[2]), static_cast<int32_t>(w[3]));
}

}  // namespace nxrt::games::pkp::coop::warp

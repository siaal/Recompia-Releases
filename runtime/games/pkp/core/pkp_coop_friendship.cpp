// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, friendship with the group's creatures (pkp_coop_internal.h). A creature's friendship is the group's: it
// lives in the creature's 0x180-byte record in the authority's world (layout::kFriend*), and a member's play adds to it there.
//
// The game, 2.0.1:
//   0x3a89fc(comp, s16 amount, w2 flag)  every friendship gain (comp = the creature's component, u16 +8 its actor handle, u32 +0xc its
//                     chara): points = 0x31fb00(comp) + amount x a comfort factor, then 0x3bb660(comp, points, flag). Returns at once for
//                     amount < 1. Its callers (calls.tsv, all bl), each with the record byte it tests before the gain and sets after it
//                     (0x3b7e48 / 0x3b7708: the record this process selects; a member: its copy):
//                       0xcc258, 0xd5ec0, 0xdca78, 0xde1ac, 0x499018, script callback slot 174 0x4aae54   +0x177 (return addresses
//                       0xcc388, 0xd6050, 0xdcb40, 0xde294, 0x4992a4, 0x4ab17c)
//                       the gift 0x46e308 (after its +0x178 / +0x175 tests)                                  +0x175 (0x46e7c4)
//                       0x3a83a0 (0x3a8954 reads +0x17d, 0x3a8d44(comp, 1) sets it)                         +0x17d (0x3a8714)
//                       the talk event step 0x481e2c (event runner state 5; online non-host: +0x178 set)     none   (0x48224c)
//                         (a member in a session gets the host's answer at its IsHost, role row 0x482218: no +0x178 test)
//                       the request completion 0x619410 (two calls)                                          none
//   0x3bb660(comp, points, flag)  the store: clamps to the row's cap (+0x26), returns when unchanged, and on a visitor outside Cloud
//                     Island (0x376c4 true, 0x77ecb0 false: 0x3bb838..0x3bb844) returns before any store. Else +0x2c = points; on a
//                     level-up (0x3380bc before / after) the meter 0x3bc034(comp, tuning +0x218) and, with flag, 0x3e8dec marks per local
//                     player. The host marks the actor dirty only on Cloud Island (0x3bb93c), so no replication carries +0x2c elsewhere;
//                     GameReplication kind 0xb's reader 0x57e3d4 takes +0x8..+0x1a, +0x178 and +0x17b of the record.
//   The game's own forward to the host is Cloud Island's only: there 0x3bb660 / 0x3bc034 also stash the value in the actor (+0x20
//   object +0x1ac / +0x1b0, the only writers 0x3bb874 / 0x3bc1b0), the talk-end walk 0x480b60 copies both into its entries and the
//   host's apply 0x2197a0 runs 0x3bb660 / 0x3bc034 with them (0x21ba5c, 0x21ba8c; 0 skips). The host's apply also re-runs a member's
//   gift 0x46e308 (0x21c484), but with w3 = 0x77ecb0's answer, which skips its friendship (0x46e610) outside Cloud Island.
//   A gift made in a talk (talk callback slot 27 0x49101c, fed by the give event of 0x45f580) never calls 0x46e308 on a visitor: its
//   visitor arm (0x491200) only writes the talk record that the host's apply reads, so that re-run is the gift's only friendship. Only
//   the other caller 0x4b7540 runs 0x46e308 (w3 = 1) on a member itself.
// So outside Cloud Island a member's gains change nothing anywhere: the player report "friendship grows only for the host".
//
// Here, a member in the session, outside Cloud Island:
//   - a gain from any caller (entry hook 0x3a89fc) is the authority's to make: an intent (intents::Kind::FriendGain: handle, chara,
//     amount, the mask of once-gate bytes), which pkp_coop_intents.cpp sends, acknowledges, waits with and retires, so a gain is not
//     lost on the way (census A-235). The member's own call still runs (it stores nothing). There is no caller list: the once-gate
//     is derived. At
//     the hook the four flag bytes (+0x175 +0x177 +0x17a +0x17d) of the record the game selects (0x3b7708) are noted; at the next
//     member tick they are read again and the mask is the gate bytes (0x175, 0x177, 0x17d) that went 0 -> 1 (the caller sets its
//     byte after 0x3a89fc returns). A caller that sets none sends mask 0 (no dedupe). Not sent, the two exclusions: the request
//     completion 0x619410 (return 0x6194b0; pkp_coop_outcomes.cpp applies a unique request's friendship once for the group; a
//     general one is run on the host by the game, 0x2197a0 -> 0x62e0a4 -> 0x6218e0, likely; a request bound to one player and
//     0x118b04's call stay as the game has them), and the talk event step's gain (return 0x48224c) for a creature whose talk another
//     player holds (two presses in one message's time: that player's talk is the group's). The rest of that step is sent: it gains
//     only for the events of table slot 0x4f (#79 row u16 +2: 0x11b, 0x1dd..0x1ee; map [main+0x35616e0]+0x790, 0xa599e0; its sub-id
//     map +0x778 is empty). The game gains there on a non-host only for a creature whose record +0x178 is set (0x28538c: no parents
//     but acquainted, 0x296770 on Cloud / 0x3b83c4; kind 0xb's reader 0x57e3d4 copies it), which a resident likely lacks;
//     a member in a session gets the host's answer at that IsHost (pkp_coop_role_table.inc row 0x482218: the host's arm is the
//     offline one), so its gain reaches this hook for any creature. The event runs on this process's runner only;
//   - script callback slot 175 (0x4ab268) sets +0x17a in the member's copy only (0x4ab37c..0x4ab3c0): an intent likewise (FriendFlag).
//   - a gift made in a talk: the authority's apply of the member's talk record re-runs 0x46e308 with w3 = 1 (midhook 0x21c46c), as on
//     Cloud Island, so its friendship part runs there once. That part tests the gift once-gate +0x175 of the record the authority
//     selects (its own, 0x46e68c) and sets it after the gain (0x46e824); the intent path for 0x46e7c4 tests and sets the same byte
//     of the same record (apply_gain), so a gift never counts twice, whichever way it arrives.
// The authority finds the creature (0x333f10 on the handle: its component, or the static stand-in main+0x3567db0 when the actor is not
// loaded here, which 0x3bb660 would dereference unchecked at 0x3bb7a4). A gain waits for the member's area and then for its creature
// (intents rule 4: NoTarget, retired with a refusal 30 s after the authority's area entry; census A-232: it was dropped at once). When
// none of the mask's bytes is set in its own record it makes the game's own gain 0x3a89fc(comp, amount, 0) (w2 = 0 as the game's apply
// 0x21ba5c passes) and sets the masked bytes, as the caller does for its own player. A set masked byte means the group already had
// that once-gain: retired as done, so a member's stale copy never counts it twice. FriendFlag sets the byte in the authority's own
// record, as the game's host write does.
// What the members see: the authority sends the records' friendship fields (FriendState: +0x2c, +0x2e, +0x175, +0x177, +0x17a,
// +0x17d) to every member when they change (polled every kScanEvery seconds) and all of them to a member that pulls; a member writes
// them into its copy of the host's records (R + kFriendHostCopy), which its game reads for the creature (kind 0xb's reader 0x57e3d4
// does not carry these fields; what the join copies into the records was not read). The name tag's friendship test 0x3b7bd8 (caller 0xead130) answers false at once on a visitor outside Cloud
// Island (0x3b7cd0) and reads the points from the own records (0x3b7d44, no visitor select): a member in the session takes the host's
// path there with the copy's points instead (midhook 0x3b7cd0).
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstring>
#include <deque>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::friendship {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kComponentOf = 0x333f10;   // (&u16 handle) -> the creature's component, or main + kNoComponent
constexpr uint64_t kNoComponent = 0x3567db0;
constexpr uint64_t kRecordOf = 0x3b7708;      // (comp) -> its 0x180 record as this process selects it
constexpr uint64_t kAddPoints = 0x3a89fc;     // (comp, s16 amount, w2 flag)
constexpr uint64_t kStage11 = 0x77ecb0;       // () -> bit 0: Cloud Island
constexpr uint64_t kCompHandle = 8, kCompChara = 0xc;
constexpr uint64_t kGiftReturn = 0x46e7c4;   // the gift 0x46e308's bl 0x3a89fc returns here
constexpr uint64_t kCompletionReturn = 0x6194b0;   // the request completion 0x619410's bl 0x3a89fc returns here: never sent
constexpr uint64_t kTalkEventReturn = 0x48224c;    // the talk event step 0x481e2c's: dropped when another player holds the talk
constexpr uint64_t kGiftActorAt = 0x1fc;           // 0x2197a0 at midhook 0x21c46c: sp + : the gift's u16 actor id (0x46e308's x0)
// Event runner (ER + slot * 0x2010): u16 +0x1a86 the subject, u16 +0x10 the event, u8 +0x2000 the slot. At 0x48224c x19 is
// &runner+0x1a86: 0x481e2c's x2, moved to x19 before its first call (0x481e94) and callee-saved to this bl.
constexpr uint64_t kRunnerSubject = 0x1a86, kRunnerEvent = 0x10, kRunnerSlot = 0x2000;

constexpr size_t kQueueMax = 32;
constexpr double kScanEvery = 1.0;

// The record bytes FriendState carries (index k = bit k of a gain's once-gate mask). A gain's mask holds +0x175 gift, +0x177 daily and
// +0x17d once; +0x17a is set by script callback slot 175 and travels as its own kind-2 ask.
constexpr uint64_t kFlagAt[4] = {layout::kFriendGift, layout::kFriendDaily, layout::kFriendFlag17a, layout::kFriendOnce17d};
constexpr uint16_t kGateMask = 0x1 | 0x2 | 0x8;

// A member's gain, until its once-gate mask is derived at the next tick (then it is an intent).
struct Gain {
    uint16_t handle;
    uint32_t chara;
    int16_t amount;
    uint8_t stage;       // this player's stage at the gain (the intent waits for the authority there)
    uint64_t rec = 0;    // the record the game selected, and its flag bytes at the hook
    uint8_t before[4] = {};
    uint64_t from = 0;   // the caller's return address (main offset), for the log
};

// The friendship fields of one record, as FriendState carries them.
struct Fields {
    uint16_t points = 0, meter = 0;
    uint8_t flag[4] = {};
    bool operator==(const Fields& o) const { return points == o.points && meter == o.meter && std::memcmp(flag, o.flag, 4) == 0; }
};

struct State {
    std::deque<Gain> gains;              // a member: gains whose mask is derived at the next tick, in order
    bool have_snapshot = false;          // the authority: the fields last sent
    Fields snapshot[layout::kFriendCount];
    double next_scan = 0;
    alignas(8) uint16_t handle_arg = 0;  // 0x333f10's argument (guest addresses are host addresses)
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

uint64_t record(uint64_t table, uint32_t chara) {
    const uint64_t r = save_root();
    const uint64_t at = r + table + static_cast<uint64_t>(chara) * layout::kFriendSize;
    return r && chara < layout::kFriendCount && guest::ok(at, layout::kFriendSize) ? at : 0;
}

bool member_here() { return link::standing() == link::Standing::Member; }

bool authority_here() { return link::standing() == link::Standing::Authority; }

void queue(const Gain& g) {
    State& s = st();
    if (s.gains.size() >= kQueueMax) {   // one frame's gains: a caller that loops
        NXLOG_W(kTag, "Co-op friendship: %zu gains in one frame; the oldest (chara %u, %d) is dropped", s.gains.size(),
                s.gains.front().chara, s.gains.front().amount);
        s.gains.pop_front();
    }
    s.gains.push_back(g);
}

Fields read_fields(uint64_t rec) {
    Fields f;
    f.points = guest::rd<uint16_t>(rec + layout::kFriendPoints);
    f.meter = guest::rd<uint16_t>(rec + layout::kFriendMeter);
    for (size_t k = 0; k < 4; ++k) f.flag[k] = guest::rd<uint8_t>(rec + kFlagAt[k]);
    return f;
}

void put(wire::Writer& w, uint32_t chara, const Fields& f) {
    w.u16(static_cast<uint16_t>(chara)).u16(f.points).u16(f.meter);
    for (uint8_t b : f.flag) w.u8(b);
}

// The authority: FriendState with every record whose fields are not all 0 (node >= 0: to that node), or with the records that
// changed since the last scan (node < 0: to every member).
void send_state(int node) {
    State& s = st();
    std::vector<uint32_t> charas;
    std::vector<Fields> fields;
    for (uint32_t chara = 0; chara < layout::kFriendCount; ++chara) {
        const uint64_t rec = record(layout::kFriendOwn, chara);
        if (!rec) return;
        const Fields f = read_fields(rec);
        const bool send = node >= 0 ? !(f == Fields{}) : !(f == s.snapshot[chara]);
        if (node < 0) s.snapshot[chara] = f;
        if (!send) continue;
        charas.push_back(chara);
        fields.push_back(f);
    }
    if (charas.empty()) return;
    wire::Writer w(link::self());
    w.u16(static_cast<uint16_t>(charas.size()));
    for (size_t i = 0; i < charas.size(); ++i) put(w, charas[i], fields[i]);
    if (node >= 0) link::to_node(node, wire::Type::FriendState, w.take());
    else link::to_members(wire::Type::FriendState, w.take());
}

// The authority, a member's gain (FriendGain: a = handle | chara << 16, b = amount | mask << 16).
intents::Result apply_gain(::Ctx* c, const intents::Intent& it) {
    State& s = st();
    const uint16_t handle = static_cast<uint16_t>(it.a);
    const uint32_t chara = it.a >> 16;
    const int16_t amount = static_cast<int16_t>(it.b & 0xffff);
    const uint16_t mask = static_cast<uint16_t>(it.b >> 16);
    s.handle_arg = handle;
    const uint64_t comp = guest::call(c, base() + kComponentOf, reinterpret_cast<uint64_t>(&s.handle_arg));
    if (!comp || comp == base() + kNoComponent || !guest::ok(comp, kCompChara + 4) || guest::rd<uint32_t>(comp + kCompChara) != chara)
        return {intents::Verdict::NoTarget, 0, "the creature is not loaded here"};
    const uint64_t rec = guest::call(c, base() + kRecordOf, comp);
    if (!guest::ok(rec, layout::kFriendSize)) return {intents::Verdict::Refused, 0, "the creature has no friend record here"};
    for (size_t k = 0; k < 4; ++k)
        if ((mask >> k & 1) && guest::rd<uint8_t>(rec + kFlagAt[k])) return {intents::Verdict::Done, 0, "the group had that once-gain already"};
    const uint16_t before = guest::rd<uint16_t>(rec + layout::kFriendPoints);
    guest::call(c, base() + kAddPoints, comp, static_cast<uint64_t>(static_cast<int64_t>(amount)), 0);
    for (size_t k = 0; k < 4; ++k)
        if (mask >> k & 1) guest::wr<uint8_t>(rec + kFlagAt[k], 1);
    NXLOG_I(kTag, "Co-op friendship: node %u's player gained %d with chara %u (once-gate mask 0x%x): points %u -> %u", it.origin, amount,
            chara, mask, before, guest::rd<uint16_t>(rec + layout::kFriendPoints));
    return {intents::Verdict::Applied, 0, "the gain is the group's"};
}

// A member's gain: the once-gate is the gate bytes that went 0 -> 1 in the record since the hook (the caller sets its byte after
// 0x3a89fc returns, so the next tick sees it); then it is an intent.
void send_gain(const Gain& g) {
    uint16_t mask = 0;
    uint8_t now[4] = {};
    if (guest::ok(g.rec, layout::kFriendSize)) {
        for (size_t k = 0; k < 4; ++k) {
            now[k] = guest::rd<uint8_t>(g.rec + kFlagAt[k]);
            if (!g.before[k] && now[k]) mask |= static_cast<uint16_t>(1u << k);
        }
    }
    mask &= kGateMask;
    NXLOG_I(kTag, "Co-op friendship: a gain of %d with chara %u (from main+0x%llx) is the group's: once-gate mask 0x%x derived (flag bytes "
            "+0x175 +0x177 +0x17a +0x17d: %u%u%u%u -> %u%u%u%u); an intent for the authority",
            g.amount, g.chara, static_cast<unsigned long long>(g.from), mask, g.before[0], g.before[1], g.before[2], g.before[3],
            now[0], now[1], now[2], now[3]);
    intents::add(intents::Kind::FriendGain, g.stage, g.handle | g.chara << 16,
                 static_cast<uint16_t>(g.amount) | static_cast<uint32_t>(mask) << 16);
}

}  // namespace

int on_add_points(::Ctx* c) {
    if (authority_here() && link::in_session() && c->x[30] == base() + kGiftReturn) {
        // A gift's gain on the authority (its own talk gift, or a member's re-run by on_gift_apply): logged with the points before it.
        const uint64_t comp = c->x[0];
        const bool real = comp != base() + kNoComponent && guest::ok(comp, kCompChara + 4);
        const uint32_t chara = real ? guest::rd<uint32_t>(comp + kCompChara) : 0;
        const uint64_t rec = real ? record(layout::kFriendOwn, chara) : 0;
        if (rec)
            NXLOG_I(kTag, "Co-op friendship: a gift's gain of %d with chara %u here (points %u before)", static_cast<int16_t>(c->x[1]),
                    chara, guest::rd<uint16_t>(rec + layout::kFriendPoints));
        return 0;
    }
    if (!member_here()) return 0;
    const int16_t amount = static_cast<int16_t>(c->x[1]);
    const uint64_t comp = c->x[0];
    if (amount < 1 || comp == base() + kNoComponent || !guest::ok(comp, kCompChara + 4)) return 0;   // the game's own early return
    const uint32_t chara = guest::rd<uint32_t>(comp + kCompChara);
    if (chara >= layout::kFriendCount) return 0;
    if (guest::call(c, base() + kStage11, 0) & 1) return 0;   // Cloud Island: the game forwards it itself
    const uint64_t from = c->x[30] - base();
    if (from == kCompletionReturn) {
        NXLOG_I(kTag, "Co-op friendship: the request completion's gain of %d with chara %u is not sent (the outcomes apply it)", amount,
                chara);
        return 0;
    }
    if (from == kTalkEventReturn) {
        const uint64_t runner = c->x[19] - kRunnerSubject;
        const bool known = guest::ok(runner, kRunnerSlot + 1);
        const unsigned event = known ? guest::rd<uint16_t>(runner + kRunnerEvent) : 0;
        const unsigned slot = known ? guest::rd<uint8_t>(runner + kRunnerSlot) : 0xff;
        const uint32_t key = known ? talk::character_key(c, c->x[19]) : 0;
        const int talk_other = talk::holder_elsewhere(key), scene_other = key ? scenes::holder_elsewhere(key) : -1;
        const int other = talk_other >= 0 ? talk_other : scene_other;
        const bool in_talk = talk::talking();
        if (other >= 0 || (!key && !in_talk)) {
            NXLOG_I(kTag, "Co-op friendship: the talk event's gain of %d with chara %u (event %u, slot %u, character 0x%08x, held by node "
                    "%d) is not sent: %s", amount, chara, event, slot, key, other,
                    other < 0                ? "its character is not known and this player holds no talk"
                    : talk_other >= 0        ? "another player holds its talk"
                                             : "another player's running scene holds it");
            return 0;
        }
        NXLOG_I(kTag, "Co-op friendship: the talk event's gain of %d with chara %u (event %u, slot %u, character 0x%08x) is the group's: "
                "%s", amount, chara, event, slot, key, in_talk ? "in this player's talk" : "no talk held (an event of this process's runner)");
    }
    const uint64_t rec = guest::call(c, base() + kRecordOf, comp);
    if (!guest::ok(rec, layout::kFriendSize)) {
        NXLOG_W(kTag, "Co-op friendship: a gain of %d with chara %u (from main+0x%llx) has no record here; not sent", amount, chara,
                static_cast<unsigned long long>(from));
        return 0;
    }
    if (from == kTalkEventReturn) {   // the record 0x28538c tests on a member (its copy), the test role row 0x482218 skips
        const unsigned acquainted = guest::rd<uint8_t>(rec + layout::kFriendAcquainted);
        NXLOG_I(kTag, "Co-op friendship: the talk event's gain of %d with chara %u: record +0x178 is %u (%s)", amount, chara, acquainted,
                acquainted ? "the game's own non-host test passes too" : "the game's own non-host test would refuse it");
    }
    Gain g{guest::rd<uint16_t>(comp + kCompHandle), chara, amount, stage_here()};
    g.rec = rec;
    g.from = from;
    for (size_t k = 0; k < 4; ++k) g.before[k] = guest::rd<uint8_t>(rec + kFlagAt[k]);
    queue(g);
    return 0;   // the member's own call runs too (it stores nothing here); the caller sets its once-gate after this returns
}

int on_flag_17a(::Ctx* c) {
    // Midhook 0x4ab358 in 0x4ab268: `tbz w0, #0` after 0x77ecb0 (w0 bit 0 = Cloud Island), w19 = the chara (0x4ab350).
    if (!member_here() || (c->x[0] & 1)) return 0;
    const uint32_t chara = static_cast<uint32_t>(c->x[19]);
    if (chara >= layout::kFriendCount) return 0;
    intents::add(intents::Kind::FriendFlag, stage_here(), chara, static_cast<uint32_t>(layout::kFriendFlag17a));
    NXLOG_I(kTag, "Co-op friendship: chara %u's flag +0x%x set here: an intent for the authority", chara,
            static_cast<unsigned>(layout::kFriendFlag17a));
    return 0;
}

int on_name_tag(::Ctx* c) {
    // Midhook 0x3b7cd0 in 0x3b7bd8: `tbz w0, #0, 0x3b7d78` after 0x77ecb0 (reached on a visitor only; w0 bit 0 = Cloud Island, clear
    // returns false). x22 = the save root, read once at 0x3b7d44 as x22 + (chara + 4) * 0x180 + 0x14c (= the own record's +0x2c).
    if (!member_here() || (c->x[0] & 1)) return 0;
    c->x[0] = 1;
    c->x[22] += layout::kFriendHostCopy - layout::kFriendOwn;
    return 0;
}

int on_gift_apply(::Ctx* c) {
    // Midhook 0x21c46c in the host's talk-end apply 0x2197a0 (reached only from the host receive step 0x216860, case 0xa / 0xb: another
    // player's talk record): `and w3, w0, #0x1` after 0x77ecb0, which becomes 0x46e308's w3 at 0x21c484. x0 bit 0 = Cloud Island; x0 is
    // overwritten right after (0x21c470), so nothing else reads the changed value. w23 = the gift's item (0x21c458) and w20 its count
    // (0x21c464), both written to the context at the call 0x77ecb0 just before (callee-saved, unchanged by it).
    // The story waits on this gain: quest 9's contents (#7136 record 0x47, condition 0x884 op 2: +0x2c >= n) need the points of data
    // id 13 >= 10 or of data id 28 >= 15 before record 0x49 gives data id 44 the scene 103, whose end closes quest 9.
    // The once-gates are logged with it (2026-12-03 report: a favourite food gave no heart "sometimes"): +0x175 set makes 0x46e308
    // skip the gain (the creature had a gift's friendship today, from any player: the record is the group's), +0x176 was tested
    // by the eat step 0x333be0 that ran just before (0x21c440) and set by it when it added the meter. The actor id is at sp+0x1fc
    // (stored at 0x21c450 from sp+0x240 for this call's x0).
    if (!authority_here() || !link::in_session() || (c->x[0] & 1)) return 0;
    c->x[0] = 1;
    State& s = st();
    const uint64_t id_at = c->x[31] + kGiftActorAt;
    uint64_t rec = 0;
    uint32_t chara = 0;
    if (guest::ok(id_at, 2)) {
        s.handle_arg = guest::rd<uint16_t>(id_at);
        const uint64_t comp = guest::call(c, base() + kComponentOf, reinterpret_cast<uint64_t>(&s.handle_arg));
        if (comp && comp != base() + kNoComponent && guest::ok(comp, kCompChara + 4)) {
            chara = guest::rd<uint32_t>(comp + kCompChara);
            rec = guest::call(c, base() + kRecordOf, comp);
        }
    }
    if (guest::ok(rec, layout::kFriendSize))
        NXLOG_I(kTag, "Co-op friendship: a member's talk gift (item %u x%u) to actor 0x%04x (chara %u) is re-run here with its friendship "
                "part: gift gate +0x175 %u (%s), eat gate +0x176 %u after the eat step, points %u", static_cast<unsigned>(c->x[23] & 0xffff),
                static_cast<unsigned>(c->x[20] & 0xff), s.handle_arg, chara, guest::rd<uint8_t>(rec + layout::kFriendGift),
                guest::rd<uint8_t>(rec + layout::kFriendGift) ? "set: no gain, the group had a gift's friendship with it today" : "clear: it gains",
                guest::rd<uint8_t>(rec + layout::kFriendEatGate), guest::rd<uint16_t>(rec + layout::kFriendPoints));
    else
        NXLOG_I(kTag, "Co-op friendship: a member's talk gift (item %u x%u) is re-run here with its friendship part (its creature's "
                "record not found here: gates not read)", static_cast<unsigned>(c->x[23] & 0xffff), static_cast<unsigned>(c->x[20] & 0xff));
    return 0;
}

bool valid_intent(const intents::Intent& it) {
    if (it.kind == intents::Kind::FriendGain) {
        const int16_t amount = static_cast<int16_t>(it.b & 0xffff);
        return (it.a >> 16) < layout::kFriendCount && amount >= 1 && !((it.b >> 16) & ~uint32_t{kGateMask});
    }
    return it.kind == intents::Kind::FriendFlag && it.a < layout::kFriendCount && it.b == layout::kFriendFlag17a;
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    if (it.kind == intents::Kind::FriendGain) return apply_gain(c, it);
    const uint64_t rec = record(layout::kFriendOwn, it.a);
    if (!rec) return {intents::Verdict::Wait, 0, "no save data here yet"};
    if (guest::rd<uint8_t>(rec + it.b)) return {intents::Verdict::Done, 0, "the group's record has that flag already"};
    guest::wr<uint8_t>(rec + it.b, 1);
    NXLOG_I(kTag, "Co-op friendship: node %u set chara %u's flag +0x%x in the group's record", it.origin, it.a, it.b);
    return {intents::Verdict::Applied, 0, "set in the group's record"};
}

void on_state_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    const uint16_t n = r.u16();
    if (!r.ok() || link::is_authority()) return;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t chara = r.u16();
        Fields f;
        f.points = r.u16();
        f.meter = r.u16();
        for (uint8_t& b : f.flag) b = r.u8();
        if (!r.ok()) return;
        const uint64_t rec = record(layout::kFriendHostCopy, chara);
        if (!rec) continue;
        guest::wr<uint16_t>(rec + layout::kFriendPoints, f.points);
        guest::wr<uint16_t>(rec + layout::kFriendMeter, f.meter);
        for (size_t k = 0; k < 4; ++k) guest::wr<uint8_t>(rec + kFlagAt[k], f.flag[k]);
    }
}

void send_whole(int node) {
    if (authority_here()) send_state(node);
}

void tick(::Ctx*) {
    State& s = st();
    if (member_here()) {
        for (const Gain& g : s.gains) send_gain(g);
        s.gains.clear();
        return;
    }
    if (!authority_here() || !save_root()) return;
    const double now = qpc::seconds();
    if (now < s.next_scan) return;
    s.next_scan = now + kScanEvery;
    if (!s.have_snapshot) {   // the first scan only takes the fields: a member gets all of them when it pulls
        for (uint32_t chara = 0; chara < layout::kFriendCount; ++chara) {
            const uint64_t rec = record(layout::kFriendOwn, chara);
            if (!rec) return;
            s.snapshot[chara] = read_fields(rec);
        }
        s.have_snapshot = true;
        return;
    }
    send_state(-1);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::friendship

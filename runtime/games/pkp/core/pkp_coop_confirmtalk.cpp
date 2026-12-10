// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the build confirm talk offered to every player (pkp_coop_internal.h, confirmtalk). RE: modding-docs
// building/BUILDING-RE.md section 6 (the confirm event, Q2), coop-v2/CORRECTIONS.md C65 / C66.
//
// The game's split: a building at build state 9 (built, waits for its confirm) gets its confirm talk from the worker's talk balloon.
// The host's AI handler 0x356d9c puts it up with 0x3a0180(comp, 0xe20 or 0xf7d, w2 0x78 = the talk callback, w3 0 = kind 0, w4 1)
// in the worker's talk component (resident vt+0x408 + 0x29c0, 0x2c4894): list +0x98 (what the talk selector 0x4c5554 reads) and
// the replicated list +0x178, with the dirty mark 0x282dc4(&actor id, 0xd) for the talk component's writer 0x2ac320 (dirty byte +1
// bit 5). A member's reader 0x2ad820 adds +0x178's new entries to its own lists. The selector has no per-player, host or story gate
// on 0xe20 (#18 row 84, kind 0 -> straight claim 0x4c5ddc), so a member that lacks the entry never gets the talk: its press falls to
// the last stage 0x4c8ba0. The mark is spent by the writer's next send, so a member that entered the area after it never hears the
// balloon (the likely cause; a record dropped by the receive 0x289700 is the other). The talk's end (callback 0x78, 0x4a3b60) queues
// event 0xe1f on the talker for a state-9 building, whose command 0x4e is made on the authority (pkp_coop_worldaction.cpp).
//
// Here, with no new hook site:
//   F1, the authority: at a member's area entry (its EntryPull, as a part's whole send) and at a member's talk ask for a worker of a
//       state-9 building, the worker's talk component is marked dirty again (0x282dc4, code 0xd) when its +0x178 carries the confirm
//       balloon, so the game's own writer sends it to the members in the area.
//   F2, a member whose authority takes world actions (caps::kWorldAction): at its talk start (0x3180e0, a press) on a worker whose
//       building is at state 9 here (0x3c2cd0, the claim's own test) with no 0xe20 / 0xf7d in +0x98, the entry is added locally
//       (0x3a0180 as 0x11530 calls it, w4 0: not replicated, the host stays the one that sends it), so the selector offers the talk.
// The busy diversion: the claim sets req+0x22 = 0x4073f8() && 0x3c2cd0(part), and 0x4bf7c0 then plays event 0x106f (one command,
// 0x1e(0x190), the busy message) instead of the confirm talk. 0x4073f8 = connected && !0x533a74(1): not every member's session
// State is 1. The talk start logs it with every member's State (0x533924(NM, index), -1 for an empty slot).
//
// Lines (tag "Co-op confirm talk:"): at each talk start on a state-9 worker, this process's +0x98 / +0x178 entries, the building and
// what was done (nothing, F2's add with the lists after, or why not); every F1 mark (member, worker, building, the host's lists) and
// a worker the host carries no balloon for; every busy diversion with the members that are not at State 1.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <array>
#include <string>
#include <vector>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::confirmtalk {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kActors = 0x3483bd0;             // main + : -> the actor manager 0x281360 reads
constexpr uint64_t kActorOf = 0x281360;             // (actors, &u16 actor id): the actor, or 0
constexpr uint64_t kIsResident = 0x1d8, kResident = 0x410;   // actor vtable +: resident test, its resident part
constexpr uint64_t kCraftBuild = 0x2cc8;            // resident part +: the CraftBuild part (+0xc its work row index)
constexpr uint64_t kCraftRow = 0xc;
constexpr uint64_t kWorkRows = 0x741a38, kWorkRowSize = 0x48, kWorkRowKey = 8;   // CharacterStatus data +: row, +8 the 6-byte key
constexpr uint32_t kWorkRowCount = 0x41a;
constexpr uint64_t kTalkComp = 0x2c4894;            // (&u16 actor id) -> its talk component (or the stand-in)
constexpr uint64_t kAtState9 = 0x3c2cd0;            // (CraftBuild part) -> its work row's building is at build state 9
constexpr uint64_t kAddBalloon = 0x3a0180;          // (comp, w1 scene, w2 callback, w3 kind, w4 replicated, x5 &id, x6 target)
constexpr uint64_t kInvalidId = 0x3482ef8;          // main + : GOT -> the u16 invalid id 0x11530's callers pass as x5
constexpr uint64_t kMark = 0x282dc4;                // (&u16 actor id, w1 code): the host's dirty mark of a resident's component
constexpr uint32_t kMarkTalkList = 0xd;             // code 0xd: dirty byte +1 bit 5, the talk component's +0x178
constexpr uint64_t kCharaOf = 0x28cc60;             // (player manager, w1 chara id) -> the character, +0x27fe its u16 actor id
constexpr uint64_t kCharaActorId = 0x27fe;
constexpr uint64_t kNetBusy = 0x4073f8;             // () -> connected && not every member at session State 1
constexpr uint64_t kMemberState = 0x533924;         // (NM, member index 0..3) -> its session State, -1 for an empty slot
constexpr uint64_t kList = 0x98, kListEntries = 0x9c, kListStride = 0x14;        // comp +: what the selector reads
constexpr uint64_t kSent = 0x178, kSentEntries = 0x17c, kSentStride = 0x18;      // comp +: the replicated list
constexpr uint32_t kListCap = 5;
constexpr uint16_t kSceneConfirm = 0xe20, kSceneConfirmAlt = 0xf7d;   // the confirm talk (0xf7d when the AI's vt+0x278 is true)
constexpr uint32_t kTalkCallback = 0x78;            // callback slot 0x85, 0x4a3b60: queues 0xe1f on the talker at state 9
constexpr uint64_t kRecWorker = 0x08;               // build record (layout::kBuildRecords) +: u16 the worker's chara id
constexpr int kStateBuilt = 9;

struct State {
    std::vector<int> pulls;   // the authority: members whose area entry asked for the marks, not run yet
};
State& st() {
    static State s;
    return s;
}

uint64_t status_data() { return guest::deref(guest::deref(base() + layout::kCharaStatusRoot)); }

bool confirm_scene(uint16_t scene) { return scene == kSceneConfirm || scene == kSceneConfirmAlt; }

// A list's entries (count clamped to its room); the scene is u16 +2, the callback u32 +4, the kind u32 +8.
struct Lists {
    bool ok = false;
    uint32_t list = 0, sent = 0;           // raw counts
    uint16_t list_confirm = 0, sent_confirm = 0;   // the confirm scene found in each, or 0
    std::string text;
};

Lists lists_of(uint64_t comp) {
    Lists l;
    if (!comp || !guest::ok(comp, kSentEntries + kListCap * kSentStride)) return l;
    l.ok = true;
    l.list = guest::rd<uint32_t>(comp + kList);
    l.sent = guest::rd<uint32_t>(comp + kSent);
    l.text = journal::fmt("+0x98 %u [", l.list);
    for (uint32_t i = 0; i < l.list && i < kListCap; ++i) {
        const uint64_t e = comp + kListEntries + i * kListStride;
        const uint16_t scene = guest::rd<uint16_t>(e + 2);
        if (confirm_scene(scene)) l.list_confirm = scene;
        l.text += journal::fmt("%s0x%x cb 0x%x kind %u flag %u", i ? ", " : "", scene, guest::rd<uint32_t>(e + 4),
                               guest::rd<uint32_t>(e + 8), guest::rd<uint8_t>(e + 0x10));
    }
    l.text += journal::fmt("], +0x178 %u [", l.sent);
    for (uint32_t i = 0; i < l.sent && i < kListCap; ++i) {
        const uint64_t e = comp + kSentEntries + i * kSentStride;
        const uint16_t scene = guest::rd<uint16_t>(e + 2);
        if (confirm_scene(scene)) l.sent_confirm = scene;
        l.text += journal::fmt("%s0x%x cb 0x%x", i ? ", " : "", scene, guest::rd<uint32_t>(e + 4));
    }
    l.text += "]";
    return l;
}

// The worker the u16 actor id at id names, as the claim and 0x48e0f4 read it: its CraftBuild part, its work row's building key,
// that building and its build state.
struct Worker {
    uint64_t craft = 0;
    uint16_t key[3] = {};
    uint64_t building = 0;
    int state = -1;
    int type = -1;
    bool at9 = false;   // 0x3c2cd0, the claim's own test
};

Worker worker_of(::Ctx* c, uint64_t id, uint64_t sp) {
    Worker w;
    const uint64_t actors = guest::deref(guest::rd<uint64_t>(base() + kActors));
    if (!actors || !guest::ok(id, 2)) return w;
    const uint64_t actor = guest::call(c, base() + kActorOf, actors, id, 0, 0, 0, sp);
    if (!actor || !guest::ok(actor, 8)) return w;
    const uint64_t vt = guest::rd<uint64_t>(actor);
    if (!guest::ok(vt + kResident, 8) || !(guest::call(c, guest::rd<uint64_t>(vt + kIsResident), actor, 0, 0, 0, 0, sp) & 1)) return w;
    const uint64_t part = guest::call(c, guest::rd<uint64_t>(vt + kResident), actor, 0, 0, 0, 0, sp);
    if (!part || !guest::ok(part + kCraftBuild + kCraftRow, 4)) return w;
    w.craft = part + kCraftBuild;
    const uint32_t row = guest::rd<uint32_t>(w.craft + kCraftRow);
    const uint64_t data = status_data();
    if (row >= kWorkRowCount || !data || !guest::ok(data + kWorkRows + row * kWorkRowSize + kWorkRowKey, 6)) return w;
    const uint64_t key = data + kWorkRows + row * kWorkRowSize + kWorkRowKey;
    for (int i = 0; i < 3; ++i) w.key[i] = guest::rd<uint16_t>(key + 2ull * i);
    w.building = guest::call(c, base() + layout::kPlacedObjectByKey, key, 0, 0, 0, 0, sp);
    if (w.building && guest::ok(w.building, layout::kBuildSlot + 1)) {
        w.state = guest::rd<int8_t>(w.building + layout::kBuildState);
        const uint64_t bvt = guest::rd<uint64_t>(w.building);
        const uint64_t fn = guest::ok(bvt + layout::kBuildTypeSlot, 8) ? guest::rd<uint64_t>(bvt + layout::kBuildTypeSlot) : 0;
        if (fn) w.type = static_cast<int8_t>(guest::call(c, fn, w.building, 0, 0, 0, 0, sp));
    } else {
        w.building = 0;
    }
    w.at9 = (guest::call(c, base() + kAtState9, w.craft, 0, 0, 0, 0, sp) & 1) != 0;
    return w;
}

std::string worker_text(const Worker& w) {
    return journal::fmt("building key %04x %04x %04x, type %d, build state %d", w.key[0], w.key[1], w.key[2], w.type, w.state);
}

// Every member's session State, and those not at State 1 (what makes 0x4073f8 true).
std::string member_states(::Ctx* c, uint64_t sp, std::string& not_idle) {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    if (!nm || !guest::ok(nm, layout::kOwnMemberIndex + 1)) return "no network manager";
    const unsigned own = guest::rd<uint8_t>(nm + layout::kOwnMemberIndex);
    std::string text;
    for (uint32_t i = 0; i < layout::kMemberCount; ++i) {
        const int state = static_cast<int32_t>(guest::call(c, base() + kMemberState, nm, i, 0, 0, 0, sp));
        text += journal::fmt("%s%u%s %d", i ? ", " : "", i, i == own ? " (this player)" : "", state);
        if (state >= 0 && state != 1) not_idle += journal::fmt("%s%u%s at State %d", not_idle.empty() ? "" : ", ", i,
                                                               i == own ? " (this player)" : "", state);
    }
    return text;
}

// The authority: the worker of each state-9 building gets its talk component marked dirty again (0x282dc4, code 0xd) when its
// +0x178 carries the confirm balloon. why: what asked for it (a member's entry or talk ask), for the lines.
size_t mark_workers(::Ctx* c, const std::string& why) {
    const uint64_t data = status_data();
    const uint64_t pm = guest::deref(base() + layout::kPlayerManager);
    if (!data || !pm || !guest::ok(data + layout::kBuildRecords, layout::kBuildRecordCount * layout::kBuildRecordSize)) {
        NXLOG_W(kTag, "Co-op confirm talk: %s: no stage data or player manager: no worker marked", why.c_str());
        return 0;
    }
    const uint64_t sp = guest::scratch(c, 0x100);
    size_t marked = 0, built = 0;
    for (uint32_t slot = 0; slot < layout::kBuildRecordCount; ++slot) {
        const uint64_t rec = data + layout::kBuildRecords + slot * layout::kBuildRecordSize;
        if (!(guest::rd<uint8_t>(rec + layout::kBuildRecordActive) & 1)) continue;
        const uint64_t obj = guest::call(c, base() + layout::kPlacedObjectByKey, rec, 0, 0, 0, 0, sp);
        if (!guest::ok(obj, layout::kBuildSlot + 1) || guest::rd<int8_t>(obj + layout::kBuildState) != kStateBuilt) continue;
        ++built;
        const uint16_t chara = guest::rd<uint16_t>(rec + kRecWorker);
        const uint64_t ch = chara ? guest::call(c, base() + kCharaOf, pm, chara, 0, 0, 0, sp) : 0;
        if (!ch || !guest::ok(ch + kCharaActorId, 2)) {
            NXLOG_W(kTag, "Co-op confirm talk: %s: building slot %u at state 9, worker chara %u has no character here: not marked",
                    why.c_str(), slot, chara);
            continue;
        }
        const uint16_t actor = guest::rd<uint16_t>(ch + kCharaActorId);
        guest::wr<uint16_t>(sp + 0x10, actor);
        const Lists l = lists_of(guest::call(c, base() + kTalkComp, sp + 0x10, 0, 0, 0, 0, sp));
        if (!l.sent_confirm) {
            NXLOG_W(kTag, "Co-op confirm talk: %s: building slot %u at state 9, worker chara %u actor 0x%04x: the host's +0x178 has no "
                    "confirm balloon (%s): nothing to send (its AI handler 0x356d9c has not put it up)", why.c_str(), slot, chara, actor,
                    l.ok ? l.text.c_str() : "no talk component");
            continue;
        }
        guest::wr<uint16_t>(sp + 0x10, actor);
        guest::call(c, base() + kMark, sp + 0x10, kMarkTalkList, 0, 0, 0, sp);
        ++marked;
        NXLOG_I(kTag, "Co-op confirm talk: %s: building slot %u at state 9, worker chara %u actor 0x%04x: talk list marked for sending "
                "(0x282dc4 code 0xd; the host's %s)", why.c_str(), slot, chara, actor, l.text.c_str());
    }
    if (!built) NXLOG_I(kTag, "Co-op confirm talk: %s: no building at state 9 here: nothing to mark", why.c_str());
    return marked;
}

}  // namespace

void on_talk_start(::Ctx* c, uint64_t id) {
    const uint64_t sp = guest::scratch(c, 0x100);
    const Worker w = worker_of(c, id, sp);
    if (!w.craft || !w.at9) return;   // not a worker of a building waiting for its confirm: nothing of this talk is ours
    const uint16_t actor = guest::rd<uint16_t>(id);
    const uint64_t comp = guest::call(c, base() + kTalkComp, id, 0, 0, 0, 0, sp);
    const Lists before = lists_of(comp);
    const bool authority = link::is_authority();
    NXLOG_I(kTag, "Co-op confirm talk: %s talks to worker actor 0x%04x of a building waiting for its confirm (%s); its talk lists here: "
            "%s", authority ? "this authority's player" : "this member", actor, worker_text(w).c_str(),
            before.ok ? before.text.c_str() : "no talk component");
    if (guest::call(c, base() + kNetBusy, 0, 0, 0, 0, 0, sp) & 1) {
        std::string not_idle;
        const std::string states = member_states(c, sp, not_idle);
        NXLOG_W(kTag, "Co-op confirm talk: worker actor 0x%04x: the network is busy (0x4073f8: not every member at State 1; not at 1: "
                "%s): the claim plays the busy event 0x106f instead of the confirm talk (member States: %s)", actor,
                not_idle.empty() ? "none read" : not_idle.c_str(), states.c_str());
    }
    if (!before.ok) return;
    if (before.list_confirm) {
        NXLOG_I(kTag, "Co-op confirm talk: worker actor 0x%04x carries the confirm balloon 0x%x here: the selector offers the talk",
                actor, before.list_confirm);
        return;
    }
    if (authority) {
        NXLOG_W(kTag, "Co-op confirm talk: worker actor 0x%04x has no confirm balloon on the authority itself (its AI handler 0x356d9c "
                "has not put it up): no talk, nothing added", actor);
        return;
    }
    const uint32_t theirs = caps::authority();
    if (!(theirs & caps::kWorldAction)) {
        NXLOG_W(kTag, "Co-op confirm talk: worker actor 0x%04x has no confirm balloon here; not added: the authority advertises no world "
                "actions (caps 0x%x), so a confirm here would run the visitor arm", actor, theirs);
        return;
    }
    const uint16_t scene = before.sent_confirm ? before.sent_confirm : kSceneConfirm;
    const uint64_t invalid = guest::deref(base() + kInvalidId);
    guest::wr<uint16_t>(sp + 0x10, invalid && guest::ok(invalid, 2) ? guest::rd<uint16_t>(invalid) : 0);
    guest::call_n<7>(c, base() + kAddBalloon, {comp, scene, kTalkCallback, 0, 0, sp + 0x10, 0}, sp);
    const Lists after = lists_of(comp);
    NXLOG_I(kTag, "Co-op confirm talk: worker actor 0x%04x: the confirm balloon 0x%x %s here (0x3a0180, local, not replicated; the host's "
            "send never reached this member); after: %s", actor, scene,
            after.list_confirm ? "added" : "NOT added (0x3a0180 refused it)", after.text.c_str());
}

void on_member_ask(::Ctx* c, int node, uint16_t actor) {
    if (!link::is_authority() || !actor || entry::in_trip()) return;   // the ask is not held in the window: the world may be loading
    const uint64_t sp = guest::scratch(c, 0x100);
    const uint64_t id = sp + 0x20;   // apart from the slot the calls below write (sp + 0x10)
    guest::wr<uint16_t>(id, actor);
    const Worker w = worker_of(c, id, sp);
    if (!w.craft || !w.at9) return;
    const Lists l = lists_of(guest::call(c, base() + kTalkComp, id, 0, 0, 0, 0, sp));
    NXLOG_I(kTag, "Co-op confirm talk: n%d talks to worker actor 0x%04x of a building waiting for its confirm (%s); the host's lists: %s",
            node, actor, worker_text(w).c_str(), l.ok ? l.text.c_str() : "no talk component");
    if (!l.sent_confirm) return;
    guest::call(c, base() + kMark, id, kMarkTalkList, 0, 0, 0, sp);
    NXLOG_I(kTag, "Co-op confirm talk: n%d, worker actor 0x%04x: talk list marked for sending again (0x282dc4 code 0xd)", node, actor);
}

void send_whole(int node) {
    if (!link::is_authority()) return;
    st().pulls.push_back(node);
}

bool whole_due() { return !st().pulls.empty(); }

std::string pending(::Ctx* c, uint16_t chara) {
    if (talk::talking()) return "this authority's player is in a talk";
    if (!st().pulls.empty()) return journal::fmt("%zu member area entries' balloon marks are not sent yet", st().pulls.size());
    const uint64_t pm = guest::deref(base() + layout::kPlayerManager);
    if (!chara || !pm) return {};
    const uint64_t sp = guest::scratch(c, 0x100);
    const uint64_t ch = guest::call(c, base() + kCharaOf, pm, chara, 0, 0, 0, sp);
    if (!ch || !guest::ok(ch + kCharaActorId, 2)) return {};
    guest::wr<uint16_t>(sp + 0x10, guest::rd<uint16_t>(ch + kCharaActorId));
    const int holder = talk::holder_elsewhere(talk::character_key(c, sp + 0x10, sp));
    return holder >= 0 ? journal::fmt("node %d holds the worker's talk (character %u)", holder, static_cast<unsigned>(chara)) : std::string();
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!link::is_authority()) s.pulls.clear();   // no longer the authority: the marks are not this process's to make
    if (s.pulls.empty() || !in_game) return;
    std::string nodes;
    for (int n : s.pulls) nodes += journal::fmt("%sn%d", nodes.empty() ? "" : ", ", n);
    s.pulls.clear();
    mark_workers(c, journal::fmt("area entry of %s", nodes.c_str()));
}

void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::confirmtalk

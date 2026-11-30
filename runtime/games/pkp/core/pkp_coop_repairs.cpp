// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, old saves' stuck story states repaired on the authority (pkp_coop_internal.h repairs; RE: modding-docs
// coop-v2/sync-overhaul/RE-6c-repairs.md, PLAN.md section 6 slice 6, IMPL-6c-repairs.md). Saves of older builds kept states the game
// reaches only through a write that ran on another process, was refused or lost with an unsaved session. Each repair below runs
// only on its stuck combination, writes one "save repair" journal line with what it found and what it wrote, and finds nothing to
// do once it has run (or on a healthy save). The authority: in a session the session's, outside one the launch's host.
//
// At loader state 0xc (0xb2874, after group::on_stage_data applied the record; no character or world exists yet), bytes only:
//   The walking character's town presence (data id 0x2c). Its readers 0x49f40 / 0x4a180 / 0x1b0100 answer "not in this town" for
//   the current stage when that stage's flag byte R+0x4a26cc + stage * 8 has bit 2 set and bit 3 clear, else town flag bit 3 of
//   R+0x4a27cc + 0x2c. Bit 2's only writer is quest effect 0x2d (0x11b4a0, the running process's stage GM+0x18) with arg 1, in
//   quests 128 (stage 1, set A: runs at state 4), 274 (stage 2, set B: runs at state 3), 418 (stage 3, A) and 567 (stage 4, A)
//   (questfx data); nothing clears it. A member that ran one of those effects in another stage, or a lost write, left the bit out of
//   step with its quest: stage s's bit 2 is set to (its quest's state >= the state its effect runs at). The stage flags are group
//   record field 3: the record's next look takes the write and sends it.
//
// Once per area entry (and again after the session opened or closed), kAfter seconds after the area settled (session::area_settled's
// edge; the resident spawner 0x1c8fe0 and the contents' arming ran at the stage start), at a safe moment (can walk, no talk, no
// group move, no event, no stage-change request):
//   1. The area-1 rebuilding kit (shop entry 525, item 326) never offered. Its row needs row 51 of LINKDATA #74: AND{shop entry
//      512 (the den kit) bought, kind-6 group (1, 1)}. A den a member bought in an older build has no bought bit in the authority's
//      save (R+0x6ae708 + 512 * 8, +1 bit 1). When the authority's purchase log holds entry 512 and the bit is clear: the game's
//      0x5bdc5c(512). (A den placed in the world is not tested: its cabinet type is not known.) Not on Cloud Island (0x5bdc5c writes
//      Cloud's record there). Only in a session: the log is read at the authority's first purchases tick there.
//      The area-1 kit bought and lost (RE-6c case 1 A) is not repaired here: no test tells a lost kit from a placed one yet (the
//      kit's cabinet type and an un-started kit's build record are open, IMPL-6b-kits.md section 2), and a false "lost" would put
//      a second kit on sale at every entry.
//   2. The walking character missing: not in this world (0x28cc60), the readers above say it is in this town, and its home stage
//      (0x284b10 of its chara index 0x282f18(0x2c)) is this stage: the game's 0x1c9dfc(0, 0x2c, 0, 0), as effect 0x38 creates it
//      (0x1c9dfc tests presence and the home stage itself; a home outside 0..31 would create it in any stage, so it is required
//      here).
//   3. Its walk to a town's point stuck (the three town chains: content 125 / quest 96, 345 / 276, 515 / 406): the quest at 3 in
//      its own stage, record 1 (`dc3 2c <point> <arg> <dir> <mode>`, the walk) spent and record 2 (`AND{d52 the character at the
//      point, ran 1} -> 7da` the talk) still waiting in the polled list SC + 0x786b8. A walk issued while the character was held as
//      an escort, or ended by a talk on the way, leaves record 2 waiting for good. The walk is issued again with record 1's own
//      arguments through the command's handler 0x11a544(id, point, arg, dir, mode) (the contents action 0x12cb40 reads them from
//      the command's u32 words +4..+0x10, mode = (+0x14 == 1); 0x122450 is the quest-effect form with u16 words), which first
//      releases the character from any follow (0x117d44 -> 0x2a1f44 / 0x659bf8: co-op's escort record lets it go there,
//      pkp_coop_follow.cpp). Record 1 is spent when none of the three polled lists holds it. Each area entry while record 2 waits.
//      The fourth town's chain (file #7599, quest 566) is not in the table: its content id is not known.
// The lost "scene ended" notice that comes before record 1 is pkp_coop_contents.cpp's (When::Ended).
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::repairs {

namespace {

constexpr double kAfter = 8.0;   // seconds after the area settled: the stage start's spawns and the contents' records had their turn

// The walking character.
constexpr uint16_t kWalker = 0x2c;
constexpr uint64_t kFirstOf = 0x28cc60;     // (player manager, data id) -> the first live character of that data id, or 0
constexpr uint64_t kCharaOf = 0x282f18;     // (data id) -> its chara index
constexpr uint64_t kHomeOf = 0x284b10;      // (chara index) -> u8 its home stage
constexpr uint64_t kCreate = 0x1c9dfc;      // (0, data id, 0, 0): the walking character's create (effect 0x38's call)
constexpr uint64_t kWalkTo = 0x11a544;      // (data id, point, arg, dir, mode): contents command 0xdc3, walk to a block point
constexpr uint8_t kAwayBit = 4, kAwayKeep = 8;   // stage flag bits 2 / 3: (f & 0xc) == 4 reads "not in this town"
constexpr uint8_t kTownHere = 8;                 // town flag bit 3: in town
constexpr uint8_t kStageMax = 0x1f;
constexpr uint64_t kPolledLists = 3;

// Stage s's bit 2: set by effect 0x2d of `quest`, which runs when the quest reaches `at`.
struct Away {
    uint8_t stage;
    uint32_t quest;
    uint8_t at;
};
constexpr Away kAway[] = {{1, 128, 4}, {2, 274, 3}, {3, 418, 4}, {4, 567, 4}};

// The town chains' walk: record `walk` of `content` (quest `quest`) runs `dc3 2c point arg dir mode`; record `wait` waits on it.
struct Walk {
    uint32_t quest;
    uint16_t content;
    uint32_t walk, wait;
    uint16_t point;
    int16_t arg, dir;
    uint8_t mode;
};
constexpr Walk kWalks[] = {
    {96, 125, 1, 2, 6, 0x1d, 0x10e, 1},     // #7223
    {276, 345, 1, 2, 0xe7, 2, 0x5a, 1},     // #7406
    {406, 515, 1, 2, 0x1ba, 1, 0, 1},       // #7499
};

// The area-1 den kit.
constexpr uint64_t kShopRecords = 0x6ae708;   // save root + entry * 8: +1 bit 1 bought
constexpr uint64_t kShopFlags = 1;
constexpr uint8_t kShopBought = 2;
constexpr uint64_t kBought = 0x5bdc5c;        // (entry): the bought bit
constexpr uint16_t kDenEntry = 512;

struct State {
    bool settled = false;   // session::area_settled at the last frame
    bool due = false;       // this area entry's repairs have not run yet
    uint8_t due_stage = 0;
    double due_at = 0.0;
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

uint8_t quest_state(uint64_t root, uint32_t quest) {
    const uint64_t at = root + layout::quest_word(quest);
    return guest::ok(at, 2) ? static_cast<uint8_t>(guest::rd<uint16_t>(at)) : 0;
}

uint8_t stage_flags(uint64_t root, uint8_t stage) {
    const uint64_t at = root + layout::kSaveStageFlags + stage * 8u;
    return guest::ok(at, 1) ? guest::rd<uint8_t>(at) : 0;
}

uint8_t town_flags(uint64_t root, uint16_t data) {
    const uint64_t at = root + layout::kSaveTownFlags + data;
    return guest::ok(at, 1) ? guest::rd<uint8_t>(at) : 0;
}

// The walking character in this world (0: none).
uint64_t walker(::Ctx* c) {
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    return pm ? guest::call(c, base() + kFirstOf, pm, kWalker) : 0;
}

// Why this is not the moment (a repair calls the game's story code), or nullptr when it is.
const char* busy(::Ctx* c, bool in_game) {
    if (talk::talking()) return "a talk";
    if (travel::moving()) return "a group move";
    if (contents::current_event(c)) return "an event";
    uint32_t phase = 0, kind = 0;
    if (contents::stage_request(&phase, &kind)) return "a stage-change request";
    return session::walk_block(in_game);
}

// 1: the den's bought bit from the purchase log.
void den_bought(::Ctx* c, uint64_t root, uint8_t here) {
    const uint64_t rec = root + kShopRecords + kDenEntry * 8u;
    if (here == layout::kCloudStage || !guest::ok(rec, 8)) return;
    const uint8_t flags = guest::rd<uint8_t>(rec + kShopFlags);
    if ((flags & kShopBought) || !purchases::logged(kDenEntry)) return;
    guest::call(c, base() + kBought, kDenEntry);
    journal::Rec(journal::Area::Sync, "save repair")
        .in("shop entry %u (the area-1 den kit) is in the purchase log, its record's bought bit clear (flags 0x%02x)", kDenEntry,
            flags)
        .out("set the bought bit (0x5bdc5c): the area-1 kit row's condition can hold")
        .expect("the bit is set")
        .ok((guest::rd<uint8_t>(rec + kShopFlags) & kShopBought) != 0);
}

// 2: the walking character missing from a town it should be in.
void walker_missing(::Ctx* c, uint64_t root, uint8_t here) {
    if (here == 0 || here > kStageMax || walker(c)) return;
    const uint8_t f = stage_flags(root, here), town = town_flags(root, kWalker);
    if ((f & (kAwayBit | kAwayKeep)) == kAwayBit || !(town & kTownHere)) return;   // the game's readers: not in this town
    const uint64_t chara = guest::call(c, base() + kCharaOf, kWalker) & 0xffff;
    const uint8_t home = static_cast<uint8_t>(guest::call(c, base() + kHomeOf, chara));
    if (home != here) return;
    guest::call(c, base() + kCreate, 0, kWalker, 0, 0);
    journal::Rec(journal::Area::Sync, "save repair")
        .in("character 0x%x not in stage %u: stage flags 0x%02x, town flags 0x%02x (in town), home stage %u", kWalker, here, f, town,
            home)
        .out("created it (0x1c9dfc)")
        .expect("it is in the world")
        .ok(walker(c) != 0);
}

// The record waits in one of the scheduler's three polled lists (SC + 0x786b8, lists 0..2).
bool polled(uint16_t content, uint32_t record) {
    for (uint64_t k = 0; k < kPolledLists; ++k)
        if (contents::listed(layout::kContentsLists + k * layout::kContentsListSize, content, record)) return true;
    return false;
}

// 3: the town chains' walk that never arrived.
void walk_stuck(::Ctx* c, uint64_t root, uint8_t here) {
    for (const Walk& w : kWalks) {
        if (quest_state(root, w.quest) != 3 || (guest::call(c, base() + layout::kQuestStage, w.quest) & 0xff) != here) continue;
        if (!contents::listed(layout::kContentsPolled, w.content, w.wait) || polled(w.content, w.walk))
            continue;   // not armed here, or its walk has not run yet: the record's own way
        if (!walker(c)) continue;   // repair 2 ran first; not in this world: nothing to walk
        const bool escort = follow::is_escort(kWalker);
        // 0x11a544 answers 0 when the point has no row or its cell does not resolve, else 0x117d44's result & 1.
        const bool walked = (guest::call(c, base() + kWalkTo, kWalker, w.point, static_cast<uint64_t>(static_cast<int64_t>(w.arg)),
                                         static_cast<uint64_t>(static_cast<int64_t>(w.dir)), w.mode) &
                             1) != 0;
        journal::Rec(journal::Area::Sync, "save repair")
            .in("quest %u=3 stage %u: content %u record %u (the walk) spent, record %u still waits; character 0x%x escort=%d", w.quest,
                here, static_cast<unsigned>(w.content), w.walk, w.wait, kWalker, escort ? 1 : 0)
            .out("walked it again (0x11a544 point 0x%x arg %d dir %d mode %u): %s", static_cast<unsigned>(w.point), w.arg, w.dir,
                 static_cast<unsigned>(w.mode), walked ? "taken" : "refused")
            .expect("the walk taken, released from any follow")
            .ok(walked && !follow::is_escort(kWalker));
    }
}

}  // namespace

void on_stage_data() {
    const uint64_t root = save_root();
    if (!root || !link::acting_authority()) return;
    char found[192] = {}, wrote[192] = {};
    size_t nf = 0, nw = 0, changed = 0, held = 0;
    for (const Away& a : kAway) {
        const uint64_t at = root + layout::kSaveStageFlags + a.stage * 8u;
        if (!guest::ok(at, 1)) continue;
        const uint8_t was = guest::rd<uint8_t>(at), state = quest_state(root, a.quest);
        const bool want = state >= a.at;
        if (((was & kAwayBit) != 0) == want) continue;
        const uint8_t now = static_cast<uint8_t>(want ? was | kAwayBit : was & ~kAwayBit);
        guest::wr<uint8_t>(at, now);
        ++changed;
        held += guest::rd<uint8_t>(at) == now;
        if (nf < sizeof found)
            nf += static_cast<size_t>(std::snprintf(found + nf, sizeof found - nf, "%sstage %u 0x%02x quest %u=%u", nf ? ", " : "",
                                                    a.stage, was, a.quest, state));
        if (nw < sizeof wrote)
            nw += static_cast<size_t>(std::snprintf(wrote + nw, sizeof wrote - nw, "%sstage %u 0x%02x", nw ? ", " : "", a.stage, now));
    }
    if (!changed) return;
    journal::Rec(journal::Area::Sync, "save repair")
        .in("the walking character's stage flags out of step with their quests: %s", found)
        .out("stage flag bit 2 written: %s (the group record's next look takes it)", wrote)
        .expect("every written byte reads back")
        .ok(held == changed);
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c) return;
    const uint8_t here = session::area_stage();
    const bool settled = session::area_settled(in_game);
    if (settled && !s.settled) {
        s.due = true;
        s.due_stage = here;
        s.due_at = qpc::seconds() + kAfter;
    }
    s.settled = settled;
    if (s.due && (!settled || here != s.due_stage)) s.due = false;   // the next entry checks again
    if (!s.due || qpc::seconds() < s.due_at || entry::in_trip() || !local_player() || !link::acting_authority() || busy(c, in_game))
        return;
    const uint64_t root = save_root();
    if (!root) return;
    s.due = false;
    den_bought(c, root, here);
    walker_missing(c, root, here);
    walk_stuck(c, root, here);
}

// The session opened or closed: the next frame's settled area is a new edge, so the session-only repair (the den) runs too.
void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::repairs

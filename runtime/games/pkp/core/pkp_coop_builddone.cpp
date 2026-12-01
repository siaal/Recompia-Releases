// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's building completion, made the host's "building completed" notice on the authority
// (pkp_coop_internal.h; RE: modding-docs coop-v2/sync-overhaul/RE-Q3-Q4-Q6-scenes.md Q3 and its verification, PLAN.md section 4).
//
// The game, 2.0.1a. A building's completion is state 0xc of its build state +0x51. On a non-visitor the two completers, building
// vt+0x6b8 = 0x863d48 (a script's command 0x4e, all three building classes) and vt+0x4b8 = 0x85ec8c (class 0x327d8d8 only), write
// it (SetBuildState vt+0x778(obj, 0xc, 0xff, 0)) and then raise the contents notice kind 23, 0x136308(SC, s8 type): kind 0x17 at
// SC+0x11aae0, the type at SC+0x11ab10, 0x1353a0(SC, SC+0xdb778, 0, 0), cleared. Its only two callers are those two; it has no
// visitor test, its callers do. The type is building vt+0x5a8 (class 0x327e248: +0x5a, 0x327d8d8: +0x5b, 0x327cf68: vt+0x260 then
// 0x788340), a building id 1..0x7f. On a member (a visitor) 0x863d48 writes state 0xb and sends SyncGimmickParam with 0xc, and
// 0x85ec8c writes 0xb and tail-calls vt+0x4f8 = 0x85d708 with 0xc. The host's handler 0x54d7e4 finds the object (0x766780) and calls
// vt+0x428 = 0x862ee0(obj, 0xc, force 0, the member's index): there, on the host (IsHost 0xa40bc), state 0xc and a sender other than
// this process's index (0x25a480) reach 0x863148 (the type vt+0x5a8, sign-extended into x28; its building row's byte +0x40 == 7:
// vt+0x6c0) and then, as 0xc >= any +0x51, the commit SetBuildState(obj, 0xc, sender, 0) at 0x86322c. Nothing there raises kind
// 23, so a content record waiting on "building n completed" never ran for a member's completion: the story stopped at a building
// the member finished (content 1021 record 3: `AND{ record 4 ran, 0x5eb(78) } -> 2000 scene 2230`, the scene quest 821 closes on).
//   0x86322c (midhook, buildstart's commit site too; pkp_coop.cpp dispatches here first): on the authority in a session, every
//   commit with a sender (w2 != 0xff) is journalled; one of state 0xc over a build not yet at 0xc is queued with the type x28
//   holds there (no guest call at the hook, no object read later). The frame tick drops one this process sent itself (x28 is the
//   type only on the other-sender path) and posts the game's own 0x136308(SC, type) when the contents scheduler can take a notice
//   (intents::post_block: its gate open, as 0x1353a0 drops a notice silently when it is closed; no stage-change request; no
//   autosave; never in this process's trip window), whatever this player does. A wait ends at the stage change, with a refusal
//   line. List SC+0xdb778's record count (+0x24) is read before and after the post (a one-shot record that
//   ran is unlinked); most completions have no record waiting, so the counts are shown, not judged.
// Saves where the notice was lost already (the stuck chain, content 1021 record 3 waiting on building 78) are not repaired here: the
// reconcile (pkp_coop_reconcile.cpp, shape E) finds a record listed in the "building completed" list whose building stands finished
// here (finished(), below) and posts this same game notice again.
// A queued notice still waiting kWaitLog after its commit gets one line naming what holds it, and is given up kWaitMax after it
// (refuse "builddone.notice_given_up"; census A-048: it was bounded only by a stage change).
#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::builddone {

namespace {

constexpr uint8_t kDone = 0xc, kNoSender = 0xff, kTypeMax = 0x7f;
constexpr int kInWorkFirst = 7;   // build states kInWorkFirst..kDone - 1: under construction (0xb81 tests 7..9)
constexpr int kNone = -1;   // building_state: no active build record holds a building of that type
constexpr size_t kQueue = 16;
constexpr double kWaitLog = 120.0;   // a queued notice waiting this long gets a line
constexpr double kWaitMax = 600.0;   // and is given up this long after its commit
constexpr refuse::Reason kLongWait{"builddone.notice_wait", journal::Area::Sync, 0.0};
constexpr refuse::Reason kGivenUp{"builddone.notice_given_up", journal::Area::Sync, 0.0};

struct Done {
    int8_t type;
    uint8_t from, stage;
    double at;
    bool told = false;   // its kWaitLog line was written
};
struct State {
    std::vector<Done> commits;     // seen at the commit site, the sender not checked yet
    std::vector<Done> waiting;     // a member's, waiting until intents::post_block clears
};
State& st() {
    static State s;
    return s;
}

bool authority() { return link::in_session() && link::is_authority(); }

uint64_t scheduler() { return contentslists::scheduler(base()); }

uint32_t record_count(uint64_t sc) {
    const uint64_t at = sc + layout::kBuildListDone + layout::kContentsListCount;
    return guest::ok(at, 4) ? guest::rd<uint32_t>(at) : 0;
}

// The game's own "building completed" notice; the kind 23 list's record count before (a) and after (b).
void notify(::Ctx* c, uint64_t sc, int8_t type, uint32_t& a, uint32_t& b) {
    a = record_count(sc);
    guest::call(c, base() + layout::kBuildDoneNotice, sc, static_cast<uint64_t>(static_cast<uint8_t>(type)));
    b = record_count(sc);
}

// The build state +0x51 of this world's building of that type, found as 0x129b40 finds it: kDone when one is finished, else an
// unfinished one's (kInWorkFirst..kDone - 1), else any one's, else kNone.
int building_state(::Ctx* c, uint8_t building) {
    const uint64_t data = guest::deref(guest::deref(base() + layout::kCharaStatusRoot));
    if (!data || !guest::ok(data + layout::kBuildRecords, layout::kBuildRecordCount * layout::kBuildRecordSize)) return kNone;
    int found = kNone;
    for (uint32_t slot = 0; slot < layout::kBuildRecordCount; ++slot) {
        const uint64_t rec = data + layout::kBuildRecords + slot * layout::kBuildRecordSize;
        if (!(guest::rd<uint8_t>(rec + layout::kBuildRecordActive) & 1)) continue;
        const uint64_t obj = guest::call(c, base() + layout::kPlacedObjectByKey, rec);
        if (!guest::ok(obj, layout::kBuildSlot + 1)) continue;
        const uint64_t vt = guest::rd<uint64_t>(obj);
        if (!guest::ok(vt + layout::kBuildTypeSlot, 8)) continue;
        const uint64_t fn = guest::rd<uint64_t>(vt + layout::kBuildTypeSlot);
        if (!fn || static_cast<uint8_t>(guest::call(c, fn, obj)) != building) continue;
        const int state = guest::rd<int8_t>(obj + layout::kBuildState);
        if (state == kDone) return state;
        if (found == kNone || (state >= kInWorkFirst && state < kDone)) found = state;
    }
    return found;
}

// The commits of the last frame: a member's are queued for the notice.
void resolve(::Ctx* c) {
    State& s = st();
    if (s.commits.empty()) return;
    const uint8_t own = static_cast<uint8_t>(guest::call(c, base() + layout::kOwnIndexOf, 0));
    for (const Done& d : s.commits) {
        if (d.from == own) continue;   // this process's own: the game's own completer raises the notice
        journal::Rec r(journal::Area::Sync, "build done");
        r.in("m%u type %d", static_cast<unsigned>(d.from), d.type);
        if (d.type < 1 || d.type > kTypeMax) {
            r.refused("not a building id: no notice");
            continue;
        }
        if (s.waiting.size() >= kQueue) {
            r.refused("the queue of completed notices is full (%zu)", kQueue);
            continue;
        }
        s.waiting.push_back(d);
        r.out("queued the completed notice");
    }
    s.commits.clear();
}

// The queued notices: dropped at a stage change, posted one a frame when the scheduler can take one (a trip window only holds them).
void post(::Ctx* c, uint8_t here) {
    State& s = st();
    const double now = qpc::seconds();
    if (s.waiting.empty()) return;
    const bool blocked = entry::in_trip() || intents::post_block(c);
    for (size_t i = 0; i < s.waiting.size();) {
        Done& d = s.waiting[i];
        if (d.stage == here && now - d.at >= kWaitMax) {
            refuse::say(kGivenUp, d.from, "build notice type %d from m%u given up: not posted %.0f s after its commit (%s)", d.type,
                        static_cast<unsigned>(d.from), now - d.at, blocked ? "the scheduler's gate stayed closed" : "no scheduler");
            s.waiting.erase(s.waiting.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (d.stage == here) {
            if (!d.told && now - d.at >= kWaitLog) {
                d.told = true;
                refuse::say(kLongWait, d.from, "build notice type %d from m%u still waits after %.0f s (%s); given up at %.0f s", d.type,
                            static_cast<unsigned>(d.from), now - d.at,
                            entry::in_trip() ? "a trip window" : blocked ? "the scheduler's gate is closed" : "no scheduler", kWaitMax);
            }
            ++i;
            continue;
        }
        journal::Rec(journal::Area::Sync, "build notice")
            .refused("type %d: the stage changed before the scheduler could take it", d.type);
        s.waiting.erase(s.waiting.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (s.waiting.empty() || blocked) return;   // a post in the trip window is reloaded away
    const uint64_t sc = scheduler();
    if (!sc) return;
    const Done d = s.waiting.front();
    s.waiting.erase(s.waiting.begin());
    uint32_t a = 0, b = 0;
    notify(c, sc, d.type, a, b);
    journal::Rec r(journal::Area::Sync, "build notice");
    r.in("type %d from m%u waited %.1f s", d.type, static_cast<unsigned>(d.from), qpc::seconds() - d.at);
    r.out("posted 0x136308; kind 23 list: %u -> %u records", a, b);
}

}  // namespace

bool completed(::Ctx* c, uint8_t building) {
    if (building < 1 || building > kTypeMax || !unlocks::building_built(building)) return false;
    const int state = building_state(c, building);
    return state < kInWorkFirst || state >= kDone;   // not standing unfinished here (what a finished building's record holds later is not read)
}

int on_commit(::Ctx* c) {
    if (!authority()) return 0;
    const uint8_t from = static_cast<uint8_t>(c->x[2]);
    const uint64_t obj = c->x[0];
    if (from == kNoSender || !guest::ok(obj, layout::kBuildSlot + 1)) return 0;
    const uint8_t state = static_cast<uint8_t>(c->x[1]);
    const int8_t before = guest::rd<int8_t>(obj + layout::kBuildState);
    journal::Rec(journal::Area::Sync, "build commit")
        .in("m%u slot %u state %d -> %u", static_cast<unsigned>(from),
            static_cast<unsigned>(guest::rd<uint8_t>(obj + layout::kBuildSlot)), before, static_cast<unsigned>(state));
    State& s = st();
    if (state == kDone && before != static_cast<int8_t>(kDone) && s.commits.size() < kQueue)
        s.commits.push_back(Done{static_cast<int8_t>(c->x[28]), from, session::area_stage(), qpc::seconds()});
    return 0;   // the game's own commit runs
}

void tick(::Ctx* c, bool) {
    State& s = st();
    if (!c) return;
    if (!authority()) {
        s = State{};
        return;
    }
    const uint8_t here = session::area_stage();
    resolve(c);
    post(c, here);
}

void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::builddone

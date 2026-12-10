// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's world actions made on the authority (pkp_coop_internal.h; design: the co-op authority
// rework, part 1). RE: modding-docs building/BUILDING-RE.md section 6, script/SCRIPT-COMMANDS-RE.md section 4.
//
// The game's split: a visitor runs a script command or contents action whose world write it then skips or sends half-made (its own
// arm of the handler), so the world part of what a member's player did is lost or made the visitor's way. Here such an action is
// captured on the member and made on the authority by the game's own code: one table, one row per action. A member, in a session
// with an authority that advertises caps::kWorldAction, does not run the row's handler; the row's capture reads the target and its
// words go to the authority as one intent (intents::Kind::WorldAction; queue, resend, waits and verdicts are the intents'). The
// authority looks the target up, checks the state the action needs, and runs the game's own routine on the game thread in the
// member's actor scope. The member learns the result through the replication that already carries that state. With an authority
// that does not advertise the bit (an older build), and outside a session, every row runs as the game's own (today's behaviour).
// The story orders (pkp_coop_orders.cpp, intents::Kind::StoryOrder) are the same shape and stay there for now: their wire kind is
// what older members send, and their apply has its own waits and AIState lines. They are not rows yet: an order is sent after the
// member's talk ends and applied in the record-run actor scope (intents' StoryOrder row), a world action at once in the notice scope,
// and the intents keep those per kind; a row of each kind needs the intents to take them per intent (the row's) first.
//
// Row 1, the build confirm: script command 0x4e (table 0x34c1230 index 78, handler 0x43e7d8, always returns 0), in the confirm
// events (group 103 and 0xf7d). It reads the building key, 3 x u16 from the script work (ctx +0x38) +0x15dc / +0x15e0 / +0x15e4
// (written by callback 0x48e0f4 from the worker's CraftBuild row), finds the building with 0x7716c0 and calls its vt+0x6b8, the
// completer 0x863d48 (it does not check the state; the caller must check +0x51 == 9). The completer is the event's only world
// effect: every other command of those events is presentation or runner-local. Host arm: SetBuildState(obj, 0xc, 0xff, 0), notice
// 0x136308(SC, type), obj +0x61 = 1. Visitor arm: state 0xb here and 0xc sent (0x2cb584), with no notice on the host (builddone
// copies one). Here the member's call does not run (the visitor arm is switched off), and the authority runs the host arm.
//
// Row 2, the other completer: building vt+0x4b8 of class 0x327d8d8, 0x85ec8c (entry hook; layout::kBuildComplete). No script
// command: what calls it is not settled statically (no 1-argument vt+0x4b8 call site in the lift); the census (pkp_coop_census.cpp,
// the same entry site, first) logs its caller, and the lines here name it too. Same two arms as 0x863d48 and no state test either. A member with a capable authority does not run
// it (no local 0xb, nothing sent through SyncGimmickParam); its words are the building's 6-byte key, read from its build record
// (+0x59 the slot, record +0 the key, checked back through 0x7716c0). The authority runs the building's own vt+0x4b8 when it is
// 0x85ec8c there and the build is under construction (+0x51 7..0xb): the host arm, so the notice 0x136308 is the game's own and
// builddone makes no copy (sender 0xff). While the member's intent for that building is open a repeat run is not sent again
// (counted). 0x8739f8 (the same slot's body of the other two classes, state 0xa) has no row: the census logs it and the authority's
// apply 0x862ee0 of a member's 0xa, so a log shows whether a member's 0xa is ever refused.
//
// Lines (tag "Co-op world:"): a member's capture (op, key, the building here, the intent's seq) or why it runs as the game's own;
// the authority's own confirm; the authority's apply with the building's state and +0x61 before and after, or its wait / refusal;
// each 0x85ec8c run in a session with its caller (a repeat of the same building and state within kQuiet counted, not lined).
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <iterator>
#include <string>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::worldaction {

namespace {

constexpr const char* kTag = "pkp";

// ---- row 1: the build confirm (script command 0x4e) ----
constexpr uint32_t kOpBuildConfirm = 0x4e;
constexpr uint64_t kScriptWork = 0x38;                    // script context +: the script work
constexpr uint64_t kWorkBuildKey = 0x15dc;                // work +: 3 x u32, each the low u16 of the building key (stride 4)
constexpr uint64_t kBuildConfirmed = 0x61;                // building +: u8 set to 1 by the completer's host arm
constexpr int kStateBuilt = 9, kStateDone = 0xc;          // build state +0x51: built, waits for its confirm; completed

struct Building {
    uint64_t obj = 0;
    int state = -1;
    int slot = -1;
    int type = -1;
    int confirmed = -1;   // +0x61
};

// The placed object of this 6-byte key here (0x7716c0), with its build state, record slot, type and +0x61.
Building building_of(::Ctx* c, const uint16_t key[3]) {
    Building b;
    const uint64_t sp = guest::scratch(c, 0x100);
    for (int i = 0; i < 3; ++i) guest::wr<uint16_t>(sp + 0x10 + 2ull * i, key[i]);
    b.obj = guest::call(c, base() + layout::kPlacedObjectByKey, sp + 0x10, 0, 0, 0, 0, sp);
    if (!b.obj || !guest::ok(b.obj, kBuildConfirmed + 1)) {
        b.obj = 0;
        return b;
    }
    b.state = guest::rd<int8_t>(b.obj + layout::kBuildState);
    b.slot = guest::rd<uint8_t>(b.obj + layout::kBuildSlot);
    b.confirmed = guest::rd<uint8_t>(b.obj + kBuildConfirmed);
    const uint64_t vt = guest::rd<uint64_t>(b.obj);
    const uint64_t fn = guest::ok(vt + layout::kBuildTypeSlot, 8) ? guest::rd<uint64_t>(vt + layout::kBuildTypeSlot) : 0;
    if (fn) b.type = static_cast<int8_t>(guest::call(c, fn, b.obj));
    return b;
}

std::string building_text(const Building& b) {
    if (!b.obj) return "no building of that key here";
    return journal::fmt("building slot %d type %d, build state %d, +0x61 %d", b.slot, b.type, b.state, b.confirmed);
}

intents::Result apply_build_confirm(::Ctx* c, const intents::Intent& it) {
    const uint16_t key[3] = {static_cast<uint16_t>(it.words[1]), static_cast<uint16_t>(it.words[2]),
                             static_cast<uint16_t>(it.words[3])};
    const int sent_slot = static_cast<int>(it.b & 0xff), sent_type = static_cast<int8_t>((it.b >> 8) & 0xff);
    const Building before = building_of(c, key);
    const std::string who = journal::fmt("n%u's build confirm (seq %u, key %04x %04x %04x; on the member slot %d type %d state %d)",
                                         it.origin, it.seq, key[0], key[1], key[2], sent_slot, sent_type,
                                         static_cast<int8_t>((it.b >> 16) & 0xff));
    if (!before.obj) {
        NXLOG_I(kTag, "Co-op world: %s waits: no building of that key in this stage here", who.c_str());
        return {intents::Verdict::NoTarget, 0, "the building is not in this stage here"};
    }
    if (before.type != sent_type || before.slot != sent_slot)
        NXLOG_W(kTag, "Co-op world: %s: the key finds a different building here (%s); its state decides", who.c_str(),
                building_text(before).c_str());
    if (before.state == kStateDone) {
        NXLOG_I(kTag, "Co-op world: %s: done already here (%s): nothing run", who.c_str(), building_text(before).c_str());
        return {intents::Verdict::Done, 0, "the building is completed here already"};
    }
    if (before.state != kStateBuilt) {
        NXLOG_W(kTag, "Co-op world: %s refused: %s; the completer runs only on state 9 (built, waiting for its confirm)", who.c_str(),
                building_text(before).c_str());
        return {intents::Verdict::Refused, 0, "the building is not at state 9 here"};
    }
    const uint64_t sp = guest::scratch(c, 0x100);
    guest::call(c, base() + layout::kBuildConfirm, before.obj, 0, 0, 0, 0, sp);
    const Building after = building_of(c, key);
    NXLOG_I(kTag, "Co-op world: %s applied: the game's completer 0x863d48 ran here: state %d -> %d, +0x61 %d -> %d (%s)", who.c_str(),
            before.state, after.state, before.confirmed, after.confirmed,
            after.state == kStateDone ? "completed; its notice 0x136308 posted by the completer, the state replicates to every member"
                                      : "the state did not move: the completer returned early (no type row?)");
    if (after.state != kStateDone) return {intents::Verdict::Refused, 0, "the completer ran and did not complete the building"};
    return {intents::Verdict::Applied, 0, "completed here by the game's own completer"};
}

// ---- row 2: the other completer (building vt+0x4b8, 0x85ec8c) ----
constexpr uint32_t kOpComplete = static_cast<uint32_t>(layout::kBuildVtComplete);
constexpr int kInWorkFirst = 7, kInWorkLast = 0xb;        // +0x51 under construction (7..0xb; 9 built, waits for its confirm)
constexpr double kQuiet = 5.0;                            // a repeat run of the same building and state this soon: counted

struct Seen {
    uint64_t obj = 0;
    int state = -1;
    double at = -1e9;
    uint32_t quiet = 0;   // repeats not lined since its last line
};
struct Flight {
    uint16_t key[3] = {};
    uint32_t seq = 0;
};
struct State {
    Seen complete;
    Flight flight[4];
    size_t next = 0;
};
State& st() {
    static State s;
    return s;
}

// A line for this run, or false when it repeats the last one within kQuiet (counted; n: the repeats left out before this line).
bool line_due(Seen& s, uint64_t obj, int state, uint32_t* n) {
    const double now = qpc::seconds();
    if (s.obj == obj && s.state == state && now - s.at < kQuiet) {
        ++s.quiet;
        return false;
    }
    *n = s.quiet;
    s = Seen{obj, state, now, 0};
    return true;
}

// The building's 6-byte key from its build record (slot +0x59), checked back through 0x7716c0.
bool key_of(::Ctx* c, uint64_t obj, uint16_t key[3]) {
    if (!guest::ok(obj, layout::kBuildSlot + 1)) return false;
    const uint32_t slot = guest::rd<uint8_t>(obj + layout::kBuildSlot);
    const uint64_t data = guest::deref(guest::deref(base() + layout::kCharaStatusRoot));
    if (slot >= layout::kBuildRecordCount || !data) return false;
    const uint64_t rec = data + layout::kBuildRecords + slot * layout::kBuildRecordSize;
    if (!guest::ok(rec, 6)) return false;
    for (int i = 0; i < 3; ++i) key[i] = guest::rd<uint16_t>(rec + 2ull * i);
    return building_of(c, key).obj == obj;
}

uint64_t vt_complete(uint64_t obj) {
    const uint64_t vt = guest::ok(obj, 8) ? guest::rd<uint64_t>(obj) : 0;
    return vt && guest::ok(vt + layout::kBuildVtComplete, 8) ? guest::rd<uint64_t>(vt + layout::kBuildVtComplete) : 0;
}

intents::Result apply_build_complete(::Ctx* c, const intents::Intent& it) {
    const uint16_t key[3] = {static_cast<uint16_t>(it.words[1]), static_cast<uint16_t>(it.words[2]),
                             static_cast<uint16_t>(it.words[3])};
    const Building before = building_of(c, key);
    const std::string who = journal::fmt("n%u's building completion 0x85ec8c (seq %u, key %04x %04x %04x; on the member slot %d type %d "
                                         "state %d)", it.origin, it.seq, key[0], key[1], key[2], static_cast<int>(it.b & 0xff),
                                         static_cast<int8_t>((it.b >> 8) & 0xff), static_cast<int8_t>((it.b >> 16) & 0xff));
    if (!before.obj) {
        NXLOG_I(kTag, "Co-op world: %s waits: no building of that key in this stage here", who.c_str());
        return {intents::Verdict::NoTarget, 0, "the building is not in this stage here"};
    }
    if (before.state == kStateDone) {
        NXLOG_I(kTag, "Co-op world: %s: done already here (%s): nothing run", who.c_str(), building_text(before).c_str());
        return {intents::Verdict::Done, 0, "the building is completed here already"};
    }
    const uint64_t fn = vt_complete(before.obj);
    if (fn != base() + layout::kBuildComplete) {
        NXLOG_W(kTag, "Co-op world: %s refused: %s; its vt+0x4b8 here is main+0x%llx, not the completer 0x85ec8c (another building "
                "class under that key)", who.c_str(), building_text(before).c_str(), static_cast<unsigned long long>(fn - base()));
        return {intents::Verdict::Refused, 0, "the building here is not of the completer's class"};
    }
    if (before.state < kInWorkFirst || before.state > kInWorkLast) {
        NXLOG_W(kTag, "Co-op world: %s refused: %s; the completer runs here only under construction (state 7..0xb)", who.c_str(),
                building_text(before).c_str());
        return {intents::Verdict::Refused, 0, "the building is not under construction here"};
    }
    const uint64_t sp = guest::scratch(c, 0x100);
    guest::call(c, fn, before.obj, 0, 0, 0, 0, sp);
    const Building after = building_of(c, key);
    NXLOG_I(kTag, "Co-op world: %s applied: the game's completer 0x85ec8c ran here: state %d -> %d, +0x61 %d -> %d (%s)", who.c_str(),
            before.state, after.state, before.confirmed, after.confirmed,
            after.state == kStateDone ? "completed; its notice 0x136308 posted by the completer, the state replicates to every member"
                                      : "the state did not move: the completer returned early (type < 1)");
    if (after.state != kStateDone) return {intents::Verdict::Refused, 0, "the completer ran and did not complete the building"};
    return {intents::Verdict::Applied, 0, "completed here by the game's own completer"};
}

// The table: one row per action. words: the payload's word count (op first).
struct Row {
    Source source;
    uint32_t op;
    uint8_t words;
    const char* name;
    intents::Result (*apply)(::Ctx*, const intents::Intent&);
};
constexpr Row kRows[] = {
    {Source::Script, kOpBuildConfirm, 4, "build confirm (script command 0x4e)", &apply_build_confirm},
    {Source::Building, kOpComplete, 4, "building completion (vt+0x4b8, 0x85ec8c)", &apply_build_complete},
};

const Row* row_of(Source source, uint32_t op) {
    for (const Row& r : kRows)
        if (r.source == source && r.op == op) return &r;
    return nullptr;
}

}  // namespace

int on_build_confirm(::Ctx* c) {
    if (!link::in_session()) return 0;   // single player: the game's own
    const uint64_t ctx = c->x[0];
    const uint64_t work = guest::ok(ctx + kScriptWork, 8) ? guest::rd<uint64_t>(ctx + kScriptWork) : 0;
    if (!work || !guest::ok(work + kWorkBuildKey, 12)) {
        NXLOG_W(kTag, "Co-op world: build confirm (script command 0x4e) with no readable script work (context 0x%llx): runs as the "
                "game's own", static_cast<unsigned long long>(ctx));
        return 0;
    }
    uint16_t key[3];
    for (int i = 0; i < 3; ++i) key[i] = static_cast<uint16_t>(guest::rd<uint32_t>(work + kWorkBuildKey + 4ull * i));
    const Building b = building_of(c, key);
    if (link::is_authority()) {
        NXLOG_I(kTag, "Co-op world: build confirm (script command 0x4e) of this authority's own player, key %04x %04x %04x: %s; the "
                "game's completer runs here%s", key[0], key[1], key[2], building_text(b).c_str(),
                b.obj && b.state != kStateBuilt ? " (not at state 9: the completer does not check it)" : "");
        return 0;
    }
    const uint32_t theirs = caps::authority();
    if (!(theirs & caps::kWorldAction)) {
        NXLOG_I(kTag, "Co-op world: build confirm (script command 0x4e), key %04x %04x %04x: %s; runs as the game's own (the visitor "
                "arm: state 0xb here, 0xc sent): the authority advertises no world actions (caps 0x%x, an older build or not heard yet)",
                key[0], key[1], key[2], building_text(b).c_str(), theirs);
        return 0;
    }
    const uint32_t words[4] = {kOpBuildConfirm, key[0], key[1], key[2]};
    const uint32_t a = kOpBuildConfirm | static_cast<uint32_t>(Source::Script) << 16;
    const uint32_t bb = static_cast<uint32_t>(static_cast<uint8_t>(b.slot)) | static_cast<uint32_t>(static_cast<uint8_t>(b.type)) << 8 |
                        static_cast<uint32_t>(static_cast<uint8_t>(b.state)) << 16;
    const uint32_t seq = intents::add_words(intents::Kind::WorldAction, stage_here(), a, bb, words, 4);
    if (!seq) {
        NXLOG_W(kTag, "Co-op world: build confirm (script command 0x4e), key %04x %04x %04x: %s; no intent could be made (not a "
                "member now): runs as the game's own", key[0], key[1], key[2], building_text(b).c_str());
        return 0;
    }
    NXLOG_I(kTag, "Co-op world: build confirm (script command 0x4e), key %04x %04x %04x: %s; captured, not run here (the visitor arm "
            "is off): intent seq %u for the authority, which runs the game's completer; the state comes back by its replication",
            key[0], key[1], key[2], building_text(b).c_str(), seq);
    c->x[0] = 0;   // 0x43e7d8's own result
    return 1;
}

int on_build_complete(::Ctx* c) {
    if (!link::in_session()) return 0;   // single player: the game's own
    const uint64_t obj = c->x[0];
    const unsigned long long lr = c->x[30] - base();
    uint16_t key[3] = {};
    const bool keyed = key_of(c, obj, key);
    const Building b = keyed ? building_of(c, key) : Building{};
    const int state = guest::ok(obj, layout::kBuildState + 1) ? guest::rd<int8_t>(obj + layout::kBuildState) : -1;
    State& s = st();
    uint32_t left = 0;
    const bool line = line_due(s.complete, obj, state, &left);
    const std::string where = keyed ? journal::fmt("key %04x %04x %04x, %s", key[0], key[1], key[2], building_text(b).c_str())
                                    : journal::fmt("building 0x%llx state %d, no build record key", static_cast<unsigned long long>(obj),
                                                   state);
    const std::string also = left ? journal::fmt(" (%u repeats of the last one not lined)", left) : std::string();
    if (link::is_authority()) {
        if (line)
            NXLOG_I(kTag, "Co-op world: building completion 0x85ec8c (vt+0x4b8) on this authority, caller main+0x%llx: %s; the game's "
                    "host arm runs here%s", lr, where.c_str(), also.c_str());
        return 0;
    }
    const uint32_t theirs = caps::authority();
    if (!(theirs & caps::kWorldAction) || !keyed) {
        if (line)
            NXLOG_I(kTag, "Co-op world: building completion 0x85ec8c (vt+0x4b8), caller main+0x%llx: %s; runs as the game's own (the "
                    "visitor arm: state 0xb here, 0xc sent): %s%s", lr, where.c_str(),
                    keyed ? journal::fmt("the authority advertises no world actions (caps 0x%x)", theirs).c_str()
                          : "its key could not be read here", also.c_str());
        return 0;
    }
    for (const Flight& f : s.flight)
        if (f.seq && f.key[0] == key[0] && f.key[1] == key[1] && f.key[2] == key[2] && intents::open(f.seq)) {
            if (line)
                NXLOG_I(kTag, "Co-op world: building completion 0x85ec8c, caller main+0x%llx: %s; not run here and not sent again: "
                        "intent seq %u for it is still open%s", lr, where.c_str(), f.seq, also.c_str());
            return 1;
        }
    const uint32_t words[4] = {kOpComplete, key[0], key[1], key[2]};
    const uint32_t a = kOpComplete | static_cast<uint32_t>(Source::Building) << 16;
    const uint32_t bb = static_cast<uint32_t>(static_cast<uint8_t>(b.slot)) | static_cast<uint32_t>(static_cast<uint8_t>(b.type)) << 8 |
                        static_cast<uint32_t>(static_cast<uint8_t>(b.state)) << 16;
    const uint32_t seq = intents::add_words(intents::Kind::WorldAction, stage_here(), a, bb, words, 4);
    if (!seq) {
        NXLOG_W(kTag, "Co-op world: building completion 0x85ec8c, caller main+0x%llx: %s; no intent could be made (not a member "
                "now): runs as the game's own", lr, where.c_str());
        return 0;
    }
    Flight& f = s.flight[s.next++ % std::size(s.flight)];
    f = Flight{{key[0], key[1], key[2]}, seq};
    NXLOG_I(kTag, "Co-op world: building completion 0x85ec8c (vt+0x4b8), caller main+0x%llx: %s; captured, not run here (the visitor "
            "arm is off): intent seq %u for the authority, which runs the game's completer; the state comes back by its "
            "replication%s", lr, where.c_str(), seq, also.c_str());
    return 1;   // void: nothing else to set
}

void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

bool valid_intent(const intents::Intent& it) {
    const Row* r = row_of(static_cast<Source>(it.a >> 16), it.a & 0xffffu);
    return r && it.nwords == r->words && it.words[0] == r->op;
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    const Row* r = row_of(static_cast<Source>(it.a >> 16), it.a & 0xffffu);
    if (!r) return {intents::Verdict::Refused, 0, "not a world action this build knows"};
    return r->apply(c, it);
}

}  // namespace nxrt::games::pkp::coop::worldaction

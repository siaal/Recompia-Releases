// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the area entry and the trip window (pkp_coop_internal.h). An area move is, on every process, a save
// (maybe), a reset of the save block and a reload: so nothing shared is applied while a process loads, and a member asks for the
// group's state once its own load is done. RE: modding-docs coop-v2/sync-overhaul (RE-Q1-Q2-stage-entry.md, PLAN.md 3.2 and 5.1).
//
// The game, 2.0.1:
//   trip act step 0xbcde0(record)   the record's act step (only caller 0xbb22c): files every trip of a record by its u32 kind
//                  (+4: 0 offline move, 1 host move, 2 member move, 5 planned trip, ...). For every kind it stores GM+0x4c / +0x50 =
//                  0x1ffffffff, so the loader posts a CMNDAT read on every entry; the pre-trip save at GM+0x78 needs mask bit 28 and
//                  its result is not looked at. A member's join trip 0xe7cec0 does not pass here.
//   stage loader 0x241f00           entry 0x241968 copies the trip into GM+0x18.. (GM+0x24 = the load kind: 1 the own stage file,
//                  2 a visitor), runs the entry initialiser 0xb0d74 (the mask builder: our 0xb0f74 hook), posts the CMNDAT read in
//                  state 1, waits for it, runs the join sync on a visitor (7-8), the stage start 0xb2920 on the GmSetupSub thread
//                  (0xd) and the carry-over restore 0xb3378 (0xe); state 0x13 calls the stage play start 0xb4240 (its one caller).
//   stage play start 0xb4240(GM)    game thread, once per stage entry on every process, no early return: after every load and the
//                  join sync, before its own quest command re-run 0xb4b60, the first contents notice 0x1353a0 and tick 0xb50a0.
//
// The trip window of a process runs from its trip filing (entry of 0xbcde0) to its next entry of 0xb4240; a member's join of a
// session opens one too (its join trip files nothing here) that its first entry closes. Inside it the channel keeps every held
// route's message (pkp_coop_link.cpp) and the held ticks (the parts that share state, pkp_coop.cpp game_frame) do not run. At the
// entry the window closes, the kept messages run in arrival order, and a member sends EntryPull. The authority asks every part for
// its whole state (parts::full_send; inside its own window it does so at its own entry) and answers EntryDone once all of it has gone
// out (parts::whole_due() empty, one tick more), or with a warning after kAnswerMax seconds outside its window; a re-pull of the
// same epoch meanwhile asks nothing again. So EntryDone is sent after the whole state. A member without an answer pulls again after
// kPullAgain seconds. The pull is never asked for good (census A-170: a lost EntryDone kept synced() false, so the digest, the fields
// and the other parts that wait for it stayed muted all session): it is a claim (pkp_coop_lease.h, `entry.pull`) looked at every
// kPullAgain and given up after kPullLooks looks, past the authority's longest legitimate answer (its own window, kWindowMax, then
// kAnswerMax). Given up, the member takes synced() with what it has (refuse "entry.pull_unanswered"); the next digest repairs what is
// stale. kPullWarn asks without an answer are a warning first. An EntryDone after the give-up is ignored as any late one is.
// A window never stays open for good: it closes with a warning after kWindowMax seconds, and a join window once the area has been
// settled for kJoinSettled seconds (the channel joined after the entry). Every close runs the same tail; only reset() and leaving
// the session drop what was kept. A member that leaves takes its pending answer with it.
// A joining member's first pull (or its wait for the authority's window), the whole send it causes and its EntryDone are steps of
// its join (pkp_coop_join.h); it is placed when its pull's stage is the authority's when EntryDone goes.
// The contents re-arm (RE-Q2d-Q4-Q11.md fix design 1, pkp_coop_story.cpp entry_rearm): the stage start 0xb2920 armed this area's
// contents (0x11a2c0) from the quest states it loaded, before 0xb4240. Whatever the entry applies on top (the held messages now, the
// group record later) can move a quest into or out of state 3 after that arm. So the quest states are marked when this hook starts
// and compared after the tail; on the authority a change re-arms (0x11a2c0 again, idempotent) and cancels what left state 3
// (0x11c3a0), before the hook returns, so before 0xb4240's own 0xb4b60, the first contents notice 0x1353a0 and tick 0xb50a0.
// Nothing the entry applies today writes a quest state inside the hook (held story messages only raise the targets; the authority's
// pump steps them later through the game's own step, which arms itself, and a member's steps run outside the hook and arm nothing),
// so the re-arm runs only if a later writer takes quest states at the entry.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_join.h"
#include "core/pkp_coop_parts.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::entry {

namespace {

constexpr double kChainMax = 240.0;    // a chain of re-filed trips closes this long after its first filing (each filing restarts kWindowMax)
constexpr double kWindowMax = 120.0;   // a window open this long closes: one aborted trip must not mute the session for good
constexpr double kJoinSettled = 2.0;   // a join window closes once the area has been settled this long (the entry came first)
constexpr double kPullAgain = 5.0;     // a member's pull with no EntryDone this long is sent again (same epoch)
constexpr uint8_t kPullLooks = 30;     // ... and given up after this many looks (150 s: above kWindowMax + kAnswerMax)
constexpr uint32_t kPullWarn = 6;      // asks without an answer before the warning line
constexpr double kAnswerMax = 20.0;    // the authority answers after this long outside its window even with parts still due (the
                                       // slowest: shop rows wait for a settled area, then a pass of about a second)
constexpr double kTickMax = 0.25;      // the answers' clock takes at most this from one tick (a load hitch is not waiting)

enum class Why : uint8_t { None = 0, Trip = 1, Joined = 2 };

// A member's pull the authority answers at its own entry (it was in its window when the pull came).
struct Deferred {
    int node;
    uint32_t epoch;
    uint8_t stage;   // the member's stage at its entry
};
// A pull whose parts were asked for their whole state: EntryDone goes out once all of it has.
struct Answer {
    int node;
    uint32_t epoch;
    uint8_t stage;   // the member's stage its pull came from (a joiner is placed when it is the group's at EntryDone)
    int parts;
    double waited;   // seconds outside the authority's window since the parts were asked
    bool sent_seen;  // the parts had all sent at the last tick: EntryDone goes now, after the drain forwarded what they shared
};

struct State {
    bool open = false;            // inside a trip window
    double opened_at = 0;
    double chain_at = 0;          // when the first trip of the open chain was filed
    uint32_t chain_n = 0;         // trips filed in that chain
    Why why = Why::None;
    double settled_since = 0;     // a join window: since when the area has been settled (0: not now)
    uint32_t epoch = 0;           // area entries seen this launch
    uint32_t pulled = 0;          // member: the epoch its last EntryPull carried
    uint32_t done = 0;            // member: the epoch the last EntryDone answered
    bool pull_wanted = false;     // member: the pull of `pulled` is not answered yet
    double pull_first_at = 0;     // member: when that pull was first sent (0: not sent yet)
    double pull_sent_at = 0;      // member: when it was last sent
    uint32_t pull_asks = 0;       // member: how often that pull was sent
    std::vector<Deferred> deferred;   // authority: the pulls to answer at its own entry, one per node
    std::vector<Answer> answering;    // authority: the pulls whose whole state is going out, one per node
    double tick_at = 0;               // the last tick (the answers' clock)
};
State& st() {
    static State s;
    return s;
}

constexpr refuse::Reason kPullUnanswered{"entry.pull_unanswered", journal::Area::Sync, 0.0};

// The pull's claim given up: this member takes the group's state as synced with what it has.
void pull_given_up(uint64_t key, int, const char* why) {
    State& s = st();
    if (!s.pull_wanted || s.pulled != static_cast<uint32_t>(key)) return;
    s.done = s.pulled;
    s.pull_wanted = false;
    refuse::say(kPullUnanswered, -1, "epoch %u: no EntryDone after %u asks (%s): synced with what this member has", s.pulled,
                s.pull_asks, why);
}
constexpr lease::Kind kPull{lease::KindId::EntryPull, "entry.pull", kPullAgain, false, nullptr, &pull_given_up, kPullLooks, true};

uint64_t game_state() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, layout::kStateLoadKind + 4) ? gm : 0;
}

uint8_t stage_of(uint64_t gm) { return gm ? guest::rd<uint8_t>(gm + layout::kStateStage) : 0; }

const char* role_name() {
    if (!link::in_session()) return "solo";
    return link::is_authority() ? "host" : "member";
}

bool member_here() { return link::in_session() && !link::is_authority(); }

// The authority: the parts are asked for node's whole state; EntryDone follows from tick(). The re-pull of a pull under way (the
// same epoch) asks nothing again (returns false); a newer entry's pull asks again and takes over the answer.
bool answer(int node, uint32_t epoch, uint8_t stage) {
    State& s = st();
    Answer* a = nullptr;
    for (Answer& have : s.answering)
        if (have.node == node) {
            if (have.epoch == epoch) return false;
            a = &have;
        }
    const Answer next{node, epoch, stage, parts::full_send(node), 0, false};
    if (a) *a = next;
    else s.answering.push_back(next);
    join::report(node, join::Step::FullSend, join::Mark::Ok, "%d parts asked for their whole state (epoch %u)", next.parts, epoch);
    return true;
}

void log_pull(int node, uint32_t epoch, uint8_t stage, bool deferred, bool asked) {
    journal::Rec r(journal::Area::Sync, "entry pull");
    if (deferred) r.in("from n%d epoch=%u (deferred)", node, epoch);
    else r.in("from n%d epoch=%u stage=%u", node, epoch, stage);
    r.out(asked ? "the parts send their whole state, then EntryDone" : "asked again: the answer is already under way");
}

size_t words(const std::string& names) {
    if (names.empty()) return 0;
    size_t n = 1;
    for (char ch : names) n += ch == ' ';
    return n;
}

// The authority, once a frame before the channel's drain: EntryDone to every pull whose whole state went out, or that waited
// kAnswerMax. A part's share on the authority loops back through its own inbox and is passed on to the members at the next drain,
// so EntryDone waits one tick more after the parts are done.
void finish_answers(double dt) {
    State& s = st();
    if (s.answering.empty()) return;
    if (s.open) return;   // the held parts do not run: the clock stops
    const std::string due = parts::whole_due();
    for (size_t i = 0; i < s.answering.size();) {
        Answer& a = s.answering[i];
        a.waited += dt;
        const bool done = due.empty() && a.sent_seen;
        a.sent_seen = due.empty();
        if (!done && a.waited < kAnswerMax) {
            ++i;
            continue;
        }
        const int sent = a.parts - static_cast<int>(words(due));
        const bool ok = link::to_node(a.node, wire::Type::EntryDone, wire::Writer(link::self())
                                                                         .u32(a.epoch)
                                                                         .u8(stage_of(game_state()))
                                                                         .u16(static_cast<uint16_t>(sent))
                                                                         .u32(epoch::world())
                                                                         .take());
        journal::Rec r(journal::Area::Sync, "entry pull");
        r.in("from n%d epoch=%u", a.node, a.epoch);
        if (!ok) r.refused("EntryDone could not be sent to n%d", a.node);
        else if (due.empty()) r.out("answered after %.1f s, %d parts", a.waited, sent);
        else r.out("answered after %.0f s, %d of %d parts sent", a.waited, sent, a.parts).note("still due: %s", due.c_str()).warn();
        if (ok) fields::on_entry_done();   // the field audit's round follows the whole state
        if (!ok) join::report(a.node, join::Step::Done, join::Mark::Failed, "EntryDone could not be sent (epoch %u)", a.epoch);
        else if (due.empty()) join::report(a.node, join::Step::Done, join::Mark::Ok, "EntryDone after %.1f s, %d parts", a.waited, sent);
        else
            join::report(a.node, join::Step::Done, join::Mark::Failed, "EntryDone after %.0f s with %d of %d parts sent; still due: %s",
                         a.waited, sent, a.parts, due.c_str());
        if (const uint8_t here = stage_of(game_state()); ok && a.stage == here)
            join::report(a.node, join::Step::Placed, join::Mark::Ok, "at the group's area (stage %u)", here);
        else if (ok)
            join::report(a.node, join::Step::Placed, join::Mark::Failed, "its pull came from stage %u, the group is at stage %u", a.stage, here);
        s.answering.erase(s.answering.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// A member: the pull of the current epoch (again), while the channel can take it.
void send_pull() {
    State& s = st();
    const double now = qpc::seconds();
    const uint8_t stage = stage_of(game_state());
    if (!link::to_authority(wire::Type::EntryPull, wire::Writer(link::self()).u32(s.pulled).u8(stage).take())) return;
    if (s.pull_first_at == 0) s.pull_first_at = now;
    const bool again = s.pull_sent_at != 0;
    s.pull_sent_at = now;
    ++s.pull_asks;
    journal::Rec rec(journal::Area::Sync, "entry pull");
    rec.in("epoch=%u stage=%u", s.pulled, stage).out("sent");
    if (again) rec.note("no EntryDone after %.0f s: asked again (ask %u)", kPullAgain, s.pull_asks);
    if (s.pull_asks == kPullWarn) rec.note("%u asks unanswered: given up after %u s", kPullWarn, unsigned(kPullAgain * kPullLooks)).warn();
}

// Every close of the window, in two halves so the close's own line comes before anything the kept messages log. First: the window
// closes (returns how many messages it kept).
size_t close_window() {
    State& s = st();
    s.open = false;
    if (s.chain_at > 0)
        NXLOG_I("pkp", "Co-op entry: trip chain of %u filings closed after %.1f s", s.chain_n, qpc::seconds() - s.chain_at);
    s.chain_at = 0;
    s.chain_n = 0;
    s.why = Why::None;
    s.settled_since = 0;
    return link::held_count();
}

// Then: what it kept runs, a member pulls the group's state, the authority answers the pulls it deferred.
void after_close(::Ctx* c) {
    State& s = st();
    link::replay_held(c);
    if (member_here()) {
        s.pulled = s.epoch;
        s.pull_wanted = true;
        s.pull_first_at = 0;
        s.pull_sent_at = 0;
        s.pull_asks = 0;
        for (const lease::Entry& e : lease::list(kPull)) lease::end(lease::find(kPull, e.key), "a newer area entry");
        lease::take(kPull, s.pulled, link::self());
        send_pull();
    } else if (link::is_authority()) {
        std::vector<Deferred> due = std::move(s.deferred);
        s.deferred.clear();
        for (const Deferred& d : due) {
            join::report(d.node, join::Step::Pull, join::Mark::Ok, "epoch %u from stage %u, answered at the group's own entry", d.epoch, d.stage);
            log_pull(d.node, d.epoch, d.stage, true, answer(d.node, d.epoch, d.stage));
        }
    }
}

// The contents re-arm after what the entry applied (story::entry_rearm), with its line when a quest state changed.
void rearm(::Ctx* c, uint8_t stage) {
    const story::Rearm a = story::entry_rearm(c);
    if (!a.changed) return;
    journal::Rec r(journal::Area::Sync, "rearm");
    r.in("%s stage=%u changed=%u quests", role_name(), stage, a.changed);
    if (!link::is_authority()) {
        r.out("none here: the authority arms");
        return;
    }
    r.out("armed=%u left-state-3=%u active=%u", a.armed, a.left, a.active);
    if (!a.rebuilt) r.note("the quest lists were not rebuilt (gate closed, or nothing listed): only what list B held is armed");
}

// A close with no area entry (the time limit, a join after the entry): logged as a warning, with the same tail.
void close_without_entry(::Ctx* c, const char* why) {
    const double open_for = qpc::seconds() - st().opened_at;
    const size_t held = close_window();
    journal::Rec(journal::Area::Travel, "trip")
        .out("window closed without an entry: %s", why)
        .note("open %.1f s, %zu held messages replayed", open_for, held)
        .warn();
    after_close(c);
}

}  // namespace

int on_trip_filed(::Ctx* c) {
    State& s = st();
    const uint64_t rec = c->x[0];
    const uint64_t gm = game_state();
    const uint32_t kind = guest::ok(rec, layout::kTripActKind + 4) ? guest::rd<uint32_t>(rec + layout::kTripActKind) : 0xffffffffu;
    journal::Rec r(journal::Area::Travel, "trip");
    r.in("filed kind=%u from stage=%u", kind, stage_of(gm));
    r.out(s.open ? "window open (again: its time limit starts over)" : "window open");
    if (!s.open || !s.chain_at) {
        s.chain_at = qpc::seconds();
        s.chain_n = 0;
    }
    ++s.chain_n;
    NXLOG_I("pkp", "Co-op entry: trip filing %u of this chain (kind %u), chain open %.1f s of %.0f s allowed", s.chain_n, kind,
            qpc::seconds() - s.chain_at, kChainMax);
    s.open = true;
    s.opened_at = qpc::seconds();
    s.why = Why::Trip;
    s.settled_since = 0;
    return 0;
}

int on_play_start(::Ctx* c) {
    State& s = st();
    const uint64_t gm = c->x[0];
    const bool gm_ok = guest::ok(gm, layout::kStateLoadKind + 4);
    story::entry_mark();
    ++s.epoch;
    epoch::bump("area entry");
    const bool was_open = s.open;
    const double open_for = was_open ? qpc::seconds() - s.opened_at : 0;
    const size_t held = close_window();
    {
        journal::Rec r(journal::Area::Travel, "area entry");
        r.in("stage=%u kind=%u role=%s epoch=%u", gm_ok ? guest::rd<uint8_t>(gm + layout::kStateStage) : 0,
             gm_ok ? guest::rd<uint32_t>(gm + layout::kStateLoadKind) : 0, role_name(), s.epoch);
        if (was_open) r.out("window closed after %.1f s, %zu held messages replayed", open_for, held);
        else r.out("no window was open, %zu held messages replayed", held);
        r.step();
    }
    after_close(c);
    rearm(c, gm_ok ? guest::rd<uint8_t>(gm + layout::kStateStage) : 0);
    return 0;
}

bool in_trip() { return st().open; }

uint32_t epoch() { return st().epoch; }

bool synced() {
    const State& s = st();
    return !s.open && (!member_here() || s.done == s.epoch);
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    const double now = qpc::seconds();
    const double dt = s.tick_at > 0 ? std::min(now - s.tick_at, kTickMax) : 0;
    s.tick_at = now;
    if (link::is_authority()) finish_answers(dt);
    if (s.open) {
        if (s.chain_at > 0 && now - s.chain_at >= kChainMax) {
            NXLOG_W("pkp", "Co-op entry: trip chain of %u filings open %.0f s since its first (cap %.0f s, last filing %.0f s ago): forced closed",
                    s.chain_n, now - s.chain_at, kChainMax, now - s.opened_at);
            close_without_entry(c, "240 s since the first trip");
        } else if (now - s.opened_at >= kWindowMax) {
            close_without_entry(c, "120 s");
        } else if (s.why == Why::Joined) {
            if (!session::area_settled(in_game)) s.settled_since = 0;
            else if (s.settled_since == 0) s.settled_since = now;
            else if (now - s.settled_since >= kJoinSettled) close_without_entry(c, "joined after the entry");
        }
    }
    if (s.open || !s.pull_wanted || !member_here()) return;
    if (s.pull_sent_at == 0 || now - s.pull_sent_at >= kPullAgain) send_pull();
}

void on_session_change(bool joined, bool authority) {
    State& s = st();
    s.deferred.clear();
    s.answering.clear();
    s.pull_wanted = false;
    s.pull_first_at = 0;
    s.pull_sent_at = 0;
    if (joined) {
        s.pulled = 0;
        s.done = 0;
        if (authority || s.open) return;
        s.open = true;
        s.opened_at = qpc::seconds();
        s.why = Why::Joined;
        s.settled_since = 0;
        journal::Rec(journal::Area::Travel, "trip").in("joined the session as a member").out("window open");
        return;
    }
    if (!s.open) return;
    const double open_for = qpc::seconds() - s.opened_at;
    s.open = false;   // the channel part drops what it kept
    s.why = Why::None;
    s.settled_since = 0;
    journal::Rec(journal::Area::Travel, "trip")
        .out("window closed without an entry: left the session")
        .note("open %.1f s, held messages dropped", open_for)
        .warn();
}

void on_member_left(int node) {
    State& s = st();
    std::erase_if(s.deferred, [node](const Deferred& d) { return d.node == node; });
    std::erase_if(s.answering, [node](const Answer& a) { return a.node == node; });
}

void on_pull_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    const uint32_t epoch = r.u32();
    const uint8_t stage = r.u8();
    if (!r.ok() || !link::is_authority()) return;
    State& s = st();
    if (!s.open) {
        join::report(from, join::Step::Pull, join::Mark::Ok, "epoch %u from stage %u", epoch, stage);
        log_pull(from, epoch, stage, false, answer(from, epoch, stage));
        return;
    }
    join::report(from, join::Step::Pull, join::Mark::Wait, "the group is in an area move (the authority's trip window): answered at its entry");
    bool replaced = false;
    for (Deferred& d : s.deferred)
        if (d.node == from) {
            d.epoch = epoch;
            d.stage = stage;
            replaced = true;
        }
    if (!replaced) s.deferred.push_back(Deferred{from, epoch, stage});
    journal::Rec(journal::Area::Sync, "entry pull")
        .in("from n%d epoch=%u stage=%u", from, epoch, stage)
        .out("deferred: this process is in a trip");
}

void on_done_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    const uint32_t epoch = r.u32();
    const uint8_t stage = r.u8();
    const uint16_t parts = r.u16();
    const uint32_t world = r.u32();
    if (!r.ok() || link::is_authority()) return;
    epoch::learn(world, "EntryDone");
    State& s = st();
    const bool current = s.pull_wanted && epoch == s.pulled;
    const double ms = s.pull_first_at ? (qpc::seconds() - s.pull_first_at) * 1000.0 : 0;
    journal::Rec(journal::Area::Sync, "entry done")
        .in("epoch=%u after %.0f ms", epoch, ms)
        .out("host stage=%u, %u parts", stage, parts)
        .expect("the pull's epoch (%u)", s.pulled)
        .ok(epoch == s.pulled);
    if (!current) return;
    s.done = epoch;
    s.pull_wanted = false;
    if (const lease::Id id = lease::find(kPull, epoch)) lease::end(id, "EntryDone");
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::entry

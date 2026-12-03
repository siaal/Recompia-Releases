// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's record claims, the authority's side (pkp_coop_claims.h): the grants, its own runs, the copies it
// parks, the keys that ran.
//
// Why the authority never runs a record whose claim it granted (the slice's rule): it grants a key only when no claim lives on it
// (a member's, or its own run: the record queued here until its queued bit clears) and it did not run; a grant takes the claim at
// once, before the answer is sent; from then on its own 0x1350c0 for that key parks the record instead of queueing it, and a parked
// copy is queued only by the claim's end (not run there, lost there, given up). An ask for a key it parks for another member's
// cause, or that runs or ran, is refused. So the authority's run and a member's grant exclude each other in this one table.
#include "core/pkp_coop_claims.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::claims::detail {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kRecordTtl = 6.0;    // a member's claim: three of its 2 s beats (the channel's own receive timeout)
constexpr double kCauseWait = 5.0;    // a record a member caused through the ledger or a party check waits this long for its ask
constexpr double kRepeatGap = 5.0;    // a mode-1 record another node ran this recently is refused (one run per trigger), when a poller
                                      // queued it: a poller's copy of one trigger fires on every process. A notice is a player's own
                                      // new trigger (its press, its event's end) and is never a repeat; before, one posted within 5 s
                                      // of another player's run of the record was swallowed (spent, or refused Ran)
constexpr size_t kRanMax = 4096;      // keys that ran this session (then the oldest half is forgotten)

constexpr refuse::Reason kEndUnheld{"claims.end_unheld", journal::Area::Event, 10.0};

void record_gave_up(uint64_t key, int owner, const char* why);
// A member's claim: no real-state check here (the record waits or runs on the member), its beats keep it.
constexpr lease::Kind kRecord{lease::KindId::Record, "record", kRecordTtl, true, nullptr, &record_gave_up, 0, true};

enum class Todo : uint8_t { Wait, Spend, Insert };

struct Own {   // a record of the authority's own that it queued: runs here
    uint64_t key, rec, slot;
    uint16_t runs;
    bool mode1;
};
struct Parked {   // the authority's copy of a record, held in its slot
    uint64_t key, rec, slot;
    int node;            // the member it waits for (its claim, or its ask for a cause hold)
    double until;        // a cause hold: runs here then unless that member claimed it (0: a claim hold)
    Todo todo;
    std::string why;     // Spend / Insert: why
    double at;
};
struct Ran {
    int node;
    double at;
    bool mode1;
};
struct State {
    std::vector<Own> own;
    std::vector<Parked> parked;
    std::unordered_map<uint64_t, Ran> ran;
    std::unordered_map<uint64_t, bool> granted_mode1;   // a member's claim: the record's mode from its ask
    std::vector<uint64_t> spend_keys;                   // a member ran it: spend the authority's copy, queued or not
    std::vector<std::pair<uint64_t, int>> ran_steps;    // a member ran it (key, node): its story talks made here (skits::member_ran)
    bool release = false;                               // the session ended: every parked copy runs here at the next tick
};
State& st() {
    static State s;
    return s;
}

Parked* parked_of(uint64_t key) {
    for (Parked& p : st().parked)
        if (p.key == key) return &p;
    return nullptr;
}

bool own_of(uint64_t key) {
    const State& s = st();
    return std::any_of(s.own.begin(), s.own.end(), [key](const Own& o) { return o.key == key; });
}

void note_ran(uint64_t key, int node, bool one) {
    State& s = st();
    if (s.ran.size() >= kRanMax) {   // the oldest half
        std::vector<std::pair<double, uint64_t>> by_age;
        for (const auto& [k, r] : s.ran) by_age.emplace_back(r.at, k);
        std::sort(by_age.begin(), by_age.end());
        for (size_t i = 0; i < by_age.size() / 2; ++i) s.ran.erase(by_age[i].second);
    }
    s.ran[key] = Ran{node, qpc::seconds(), one};
}

// A key that ran on another node than `asker` and may not run again now: *node the one that ran it.
bool ran_elsewhere(uint64_t key, int asker, bool one, Source src, int* node, double* ago) {
    const State& s = st();
    const auto it = s.ran.find(key);
    if (it == s.ran.end()) return false;
    *node = it->second.node;
    *ago = qpc::seconds() - it->second.at;
    if (!one) return true;   // mode 0: it runs once
    return src == Source::Poll && it->second.node != asker && *ago < kRepeatGap;
}

void park(uint64_t key, uint64_t rec, uint64_t slot, int node, double until, Todo todo, const std::string& why) {
    st().parked.push_back(Parked{key, rec, slot, node, until, todo, why, qpc::seconds()});
}

void send_verdict(int node, uint64_t key, Verdict v, int named) {
    link::to_node(node, wire::Type::RecordVerdict, wire::Writer(static_cast<uint8_t>(link::self()))
                                                       .u64(key)
                                                       .u8(static_cast<uint8_t>(v))
                                                       .u8(named < 0 ? wire::kNobody : static_cast<uint8_t>(named))
                                                       .take());
}

void record_gave_up(uint64_t key, int owner, const char* why) {
    Parked* p = parked_of(key);
    if (p) {
        p->todo = Todo::Insert;
        p->why = journal::fmt("node %d's claim given up (%s)", owner, why);
    }
    NXLOG_W(kTag, "Co-op claims: record %s given up: authority runs it (node %d's claim, %s)%s", name(key).c_str(), owner, why,
            p ? "; its copy here is queued" : "; nothing of it is queued here: its trigger was that player's");
    if (link::in_session()) send_verdict(owner, key, Verdict::GivenUp, -1);
}

void own_take(uint64_t key, uint64_t rec, uint64_t slot, Source src, const char* what) {
    State& s = st();
    s.own.push_back(Own{key, rec, slot, runs(rec), mode1(rec)});
    actor::Cause cause;
    if (actor::tag_of(rec, &cause) && cause.node >= 0 && cause.node != link::self())
        NXLOG_I(kTag, "Co-op claims: record %s runs here (%s, %s) for %s", name(key).c_str(), what,
                src == Source::Notice ? "a notice" : src == Source::Resume ? "its resume" : "a poller", actor::name(cause).c_str());
    else
        NXLOG_I(kTag, "Co-op claims: record %s runs here (%s, %s)", name(key).c_str(), what,
                src == Source::Notice ? "a notice" : src == Source::Resume ? "its resume" : "a poller");
}

}  // namespace

const lease::Kind& record_kind() { return kRecord; }

// A member's run of key: noted, the authority's copy spent (parked, or by key), and the run credited to that member as the actor
// credits a record that runs for a member (its Record and Content), so the polled records that follow it wait for that member.
void ran_there(uint64_t key, int from, bool one) {
    State& s = st();
    note_ran(key, from, one);
    Parked* p = parked_of(key);
    if (p) {
        p->todo = Todo::Spend;
        p->why = journal::fmt("ran on node %d", from);
    } else {
        s.spend_keys.push_back(key);
    }
    s.ran_steps.emplace_back(key, from);
    const uint64_t rec = record_of(contentslists::scheduler(base()), key);
    if (rec) {
        const uint32_t entry = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
        const uint32_t id = static_cast<uint32_t>(key);
        const actor::Cause run{from, actor::Why::Run, id, 0};
        actor::credit(actor::Domain::Record, uint64_t{entry} << 32 | id, run);
        actor::credit(actor::Domain::Content, entry, run);
    }
    NXLOG_I(kTag, "Co-op claims: record %s ran on %d%s%s", name(key).c_str(), from,
            p ? ": its copy here is spent" : ": this save's copy is spent", rec ? ", the run credited to that player" : "");
}

namespace {

// The authority's own queued record: parked here (a member's claim holds its key, it ran on another node, or a member caused it
// and may ask for it) -> true; false: it runs here.
bool hold_here(uint64_t key, uint64_t rec, uint64_t slot, Source src) {
    int holder = -1, node = -1;
    double ago = 0;
    const std::string n = name(key);
    if (lease::held(kRecord, key, &holder) && holder != link::self()) {
        park(key, rec, slot, holder, 0, Todo::Wait, {});
        NXLOG_I(kTag, "Co-op claims: record %s held here: node %d holds its claim (it runs there; this copy waits for its end)",
                n.c_str(), holder);
        return true;
    }
    if (ran_elsewhere(key, link::self(), mode1(rec), src, &node, &ago) && node != link::self()) {
        park(key, rec, slot, node, 0, Todo::Spend, journal::fmt("ran on n%d %.1f s ago", node, ago));
        return true;
    }
    actor::Cause cause;
    if (actor::tag_of(rec, &cause) && cause.node >= 0 && cause.node != link::self() &&
        (cause.why == actor::Why::Credit || cause.why == actor::Why::Check)) {
        park(key, rec, slot, cause.node, qpc::seconds() + kCauseWait, Todo::Wait, {});
        NXLOG_I(kTag, "Co-op claims: record %s held here for %s: its own copy may run there (asked within %.0f s), else here", n.c_str(),
                actor::name(cause).c_str(), kCauseWait);
        return true;
    }
    return false;
}

}  // namespace

int authority_queued(::Ctx* c, uint64_t, uint64_t slot, uint64_t rec, uint64_t key, Source src) {
    if (hold_here(key, rec, slot, src)) {
        c->x[0] = 1;   // "queued": the record stays in its slot
        return 1;
    }
    own_take(key, rec, slot, src, "own");
    return 0;
}

void authority_resumed(::Ctx* c, uint64_t sc, uint64_t slot, uint64_t rec, uint64_t key) {
    if (hold_here(key, rec, slot, Source::Resume)) return;   // the parked pass below (authority_tick) decides it from here
    if (insert(c, sc, slot, rec)) {
        own_take(key, rec, slot, Source::Resume, "own, keyed after its content's load");
        return;
    }
    NXLOG_W(kTag, "Co-op claims: record %s (its resume, keyed after its load) could not be queued here: the run queue is full, the "
            "game lets it go", name(key).c_str());
}

void authority_tick(::Ctx* c, uint64_t sc) {
    State& s = st();
    const bool here = link::in_session() && link::is_authority();
    if (!here && !s.release) {
        s.own.clear();
        s.parked.clear();
        s.spend_keys.clear();
        s.ran_steps.clear();
        return;
    }
    if (entry::in_trip()) return;   // the save block reloads: parked slots are looked at after the window
    const double now = qpc::seconds();
    if (s.release) {   // the session ended: this process is alone with its world, every parked copy runs here
        s.release = false;
        for (Parked& p : s.parked)
            if (p.todo == Todo::Wait) {
                p.todo = Todo::Insert;
                p.why = "the session ended";
            }
    }
    for (size_t i = 0; i < s.own.size();) {
        const Own& o = s.own[i];
        if (record_of(sc, o.key) != o.rec) {   // an area load or a scheduler reset took it: no run is noted
            NXLOG_I(kTag, "Co-op claims: record %s lost here while it ran (its content went)", name(o.key).c_str());
            s.own.erase(s.own.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (queued(o.rec)) {
            ++i;
            continue;
        }
        const bool ran = runs(o.rec) != o.runs;
        if (ran) {
            note_ran(o.key, link::self(), o.mode1);
            NXLOG_I(kTag, "Co-op claims: record %s ran on %d (here)", name(o.key).c_str(), link::self());
        }
        if (!ran) NXLOG_I(kTag, "Co-op claims: record %s left the queue here without a finished run", name(o.key).c_str());
        s.own.erase(s.own.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (size_t i = 0; i < s.parked.size();) {
        Parked& p = s.parked[i];
        if (!parked_in(p.slot, p.rec)) {
            NXLOG_I(kTag, "Co-op claims: record %s's copy here was lost from its slot while held (a scheduler reset or an area load)",
                    name(p.key).c_str());
            s.parked.erase(s.parked.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (p.todo == Todo::Wait) {
            int holder = -1;
            const bool claimed = lease::held(kRecord, p.key, &holder);
            if (p.until && !claimed && now >= p.until) {
                p.todo = Todo::Insert;
                p.why = journal::fmt("n%d did not claim it in %.0f s", p.node, kCauseWait);
            } else if (!p.until && !claimed) {   // the claim ended with no end message (the session's end of the lease)
                p.todo = Todo::Insert;
                p.why = journal::fmt("n%d's claim is gone", p.node);
            }
        }
        if (p.todo == Todo::Wait) {
            ++i;
            continue;
        }
        if (p.todo == Todo::Spend) {
            spend(c, sc, p.rec, p.slot);
            NXLOG_I(kTag, "Co-op claims: record %s spent here, not run: %s", name(p.key).c_str(), p.why.c_str());
        } else {
            const Parked q = p;   // own_take and insert may grow the tables
            s.parked.erase(s.parked.begin() + static_cast<std::ptrdiff_t>(i));
            if (insert(c, sc, q.slot, q.rec)) {
                own_take(q.key, q.rec, q.slot, Source::Poll, journal::fmt("held %.1f s, %s", now - q.at, q.why.c_str()).c_str());
            } else {
                NXLOG_W(kTag, "Co-op claims: record %s (%s) could not be queued here: the run queue is full, the game lets it go",
                        name(q.key).c_str(), q.why.c_str());
            }
            continue;
        }
        s.parked.erase(s.parked.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (const uint64_t key : s.spend_keys) {
        const uint64_t rec = record_of(sc, key);
        if (!rec) {
            NXLOG_I(kTag, "Co-op claims: record %s ran on a member; its content is not loaded here, so this save's copy is not spent",
                    name(key).c_str());
            continue;
        }
        if (queued(rec) || own_of(key)) continue;   // parked or running here: its own path decides
        spend(c, sc, rec, 0);
        NXLOG_I(kTag, "Co-op claims: record %s ran on a member: this save's copy is spent", name(key).c_str());
    }
    s.spend_keys.clear();
    // What the member's run changed that this save carries and no message does: its story talks (in the order the runs ended).
    for (const auto& [key, node] : s.ran_steps) {
        const uint64_t rec = record_of(sc, key);
        if (rec) {
            const std::string n = name(key);
            orders::log_near(c, rec, n, journal::fmt("its run on n%d ended", node).c_str());
            skits::member_ran(c, sc, rec, n, node);
        } else
            NXLOG_W(kTag, "Co-op claims: record %s ran on n%d; its content is not loaded here, so its story talks are not made here",
                    name(key).c_str(), node);
    }
    s.ran_steps.clear();
}

void authority_session(bool joined) {
    State& s = st();
    s.ran.clear();
    s.granted_mode1.clear();
    s.spend_keys.clear();
    s.ran_steps.clear();
    s.own.clear();
    if (!joined && !s.parked.empty()) {
        s.release = true;
        NXLOG_I(kTag, "Co-op claims: left a session: %zu held record(s) run here at the next tick", s.parked.size());
    }
    if (joined) s.parked.clear();
}

void authority_reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::claims::detail

namespace nxrt::games::pkp::coop::claims {

void on_claim_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    using namespace detail;
    const uint64_t key = r.u64();
    const auto src = static_cast<Source>(r.u8());
    const bool one = r.u8() == 1;
    const uint8_t stage = r.u8();
    if (!r.ok() || !key || !link::is_authority()) return;
    State& s = st();
    const std::string n = name(key);
    const char* how = src == Source::Notice ? "a notice" : src == Source::Resume ? "its resume" : "a poller";
    int holder = -1, node = -1;
    double ago = 0;
    if (lease::held(kRecord, key, &holder)) {
        if (holder == from) {   // a resend: the claim is that member's already
            send_verdict(from, key, Verdict::Granted, -1);
            return;
        }
        send_verdict(from, key, Verdict::Held, holder);
        NXLOG_I(kTag, "Co-op claims: record %s: n%d's ask (%s) refused: n%d holds its claim", n.c_str(), from, how, holder);
        return;
    }
    if (own_of(key)) {
        send_verdict(from, key, Verdict::Held, link::self());
        NXLOG_I(kTag, "Co-op claims: record %s: n%d's ask (%s) refused: it runs here", n.c_str(), from, how);
        return;
    }
    if (ran_elsewhere(key, from, one, src, &node, &ago)) {
        send_verdict(from, key, Verdict::Ran, node);
        NXLOG_I(kTag, "Co-op claims: record %s: n%d's ask (%s) refused: it ran on n%d %.1f s ago (mode %u)", n.c_str(), from, how, node,
                ago, one ? 1 : 0);
        return;
    }
    // The group's save: the session's keys above know only this session; a mode-0 record this save finished in an earlier one stays
    // done (the member's own save may still have it open: its poller or resume matches it again on every visit). Mode 1 is not
    // tested here: spend() sets the done bit of this save's copy at each member run of one, and such records may run again.
    const uint64_t rec = record_of(contentslists::scheduler(base()), key);
    uint8_t state = 0xff;
    const bool done = rec && done_here(rec, &state) && !one && !mode1(rec) && state == 2;
    const std::string here = rec ? journal::fmt("here: progress state %u, runs %u, done bit %u, mode %u", state, runs(rec),
                                                guest::rd<uint16_t>(rec + layout::kContentsRecState) & 1u, mode1(rec) ? 1u : 0u)
                                 : std::string("here: its content is not loaded");
    if (done) {
        send_verdict(from, key, Verdict::Ran, link::self());
        NXLOG_I(kTag, "Co-op claims: record %s: n%d's ask (%s, mode %u) refused: this save has it done (%s); it does not run again "
                "on a member", n.c_str(), from, how, one ? 1 : 0, here.c_str());
        return;
    }
    Parked* p = parked_of(key);
    if (p && p->node != from) {
        send_verdict(from, key, Verdict::Held, p->node);
        NXLOG_I(kTag, "Co-op claims: record %s: n%d's ask (%s) refused: held here for n%d", n.c_str(), from, how, p->node);
        return;
    }
    lease::take(kRecord, key, from);
    s.granted_mode1[key] = one;
    if (p) {   // a cause hold for this member: its copy here now waits for the claim's end
        p->until = 0;
        p->todo = Todo::Wait;
    }
    send_verdict(from, key, Verdict::Granted, -1);
    NXLOG_I(kTag, "Co-op claims: record %s claimed by node %d (queued there by %s, mode %u, its stage %u%s; %s)", n.c_str(), from, how,
            one ? 1 : 0, stage, p ? "; the copy held here waits for its end" : "", here.c_str());
}

void on_end_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    using namespace detail;
    const uint64_t key = r.u64();
    const auto how = static_cast<End>(r.u8());
    if (!r.ok() || !key || !link::is_authority()) return;
    State& s = st();
    int holder = -1;
    const lease::Id id = lease::find(kRecord, key);
    if (!id || !lease::held(kRecord, key, &holder) || holder != from) {
        refuse::say(kEndUnheld, from, "record %s: an end (%u) for a claim it does not hold (held by node %d)%s", name(key).c_str(),
                    static_cast<unsigned>(how), id ? holder : -1, how == End::Ran ? ": its run still counts here" : "");
        if (how != End::Ran) return;
        ran_there(key, from, false);
        return;
    }
    const auto m = s.granted_mode1.find(key);
    const bool one = m != s.granted_mode1.end() && m->second;
    if (m != s.granted_mode1.end()) s.granted_mode1.erase(m);
    Parked* p = parked_of(key);
    if (how == End::Ran) {
        lease::end(id, "ran there");
        ran_there(key, from, one);
        return;
    }
    const char* what = how == End::NotRun ? "not run there (its queue refused it, or it left the queue unfinished)"
                       : how == End::Lost ? "lost there before it ran (a scheduler reset or an area load)"
                                          : "not taken there (decided before the grant came)";
    lease::end(id, what);
    if (p) {
        p->todo = Todo::Insert;
        p->why = journal::fmt("node %d: %s", from, what);
    }
    NXLOG_I(kTag, "Co-op claims: record %s on node %d: %s%s", name(key).c_str(), from, what,
            p ? "; its copy here runs" : "; nothing of it is queued here");
}

}  // namespace nxrt::games::pkp::coop::claims

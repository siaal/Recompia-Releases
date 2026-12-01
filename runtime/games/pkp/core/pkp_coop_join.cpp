// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's drop-in / drop-out (pkp_coop_join.h): the joiners' records, the leave summary and the member's own
// standing report.
#include "core/pkp_coop_join.h"

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_coop_vote.h"
#include "core/pkp_strings.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/notices.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::join {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kJoinMax = 300.0;   // a join's steps not reached this long after its channel join fail (a large world's copy can
                                     // take minutes over a relay; every other step takes seconds)
constexpr size_t kSteps = static_cast<size_t>(Step::Count);
constexpr const char* kNotice = "pkp.coop_join";   // the overlay line "Playing on without <name>."

// Every process: its player is told the group plays on without the leaver (the overlay, as the string's kind says).
void tell_left(int node) {
    notices::post(kNotice, strings::fmt(base(), strings::Str::CoopDropGivenUp, notice::name_of(static_cast<uint8_t>(node))), 4.0);
}

const char* step_name(Step s) {
    switch (s) {
    case Step::Channel: return "channel";
    case Step::Slate: return "slate";
    case Step::Standing: return "standing";
    case Step::SaveCopy: return "save copy";
    case Step::Pull: return "entry pull";
    case Step::FullSend: return "full send";
    case Step::Done: return "entry done";
    case Step::Placed: return "placed";
    case Step::Count: break;
    }
    return "?";
}

// One joining node on the authority.
struct Joiner {
    int node = -1;
    double at = 0;                  // its channel join (the sequence's clock)
    Mark mark[kSteps] = {};         // 0: not reached; Wait: under way; Ok / Failed: ended
    std::string last[kSteps];       // the step's last text (a timeout names it)
};

struct State {
    std::vector<Joiner> joiners;    // the authority: the open sequences
    // a member: its own join
    bool member = false;
    double joined_at = 0;
    bool standing_told = false;
};
State& st() {
    static State s;
    return s;
}

Joiner* find(int node) {
    for (Joiner& j : st().joiners)
        if (j.node == node) return &j;
    return nullptr;
}

std::string missed(const Joiner& j) {
    std::string out;
    for (size_t i = 0; i < kSteps; ++i)
        if (j.mark[i] != Mark::Ok && j.mark[i] != Mark::Failed) {
            if (!out.empty()) out += ", ";
            out += step_name(static_cast<Step>(i));
        }
    return out.empty() ? std::string("none") : out;
}

void close(int node, const char* how);

void given_up(uint64_t key, int, const char* why) {
    Joiner* j = find(static_cast<int>(key));
    if (!j) return;
    const double t = qpc::seconds() - j->at;
    for (size_t i = 0; i < kSteps; ++i) {
        if (j->mark[i] == Mark::Ok || j->mark[i] == Mark::Failed) continue;
        NXLOG_W(kTag, "Co-op join n%d: %s failed: not reached in %.0f s (%s; last: %s)", j->node, step_name(static_cast<Step>(i)), t, why,
                j->last[i].empty() ? "nothing heard" : j->last[i].c_str());
        j->mark[i] = Mark::Failed;
    }
    close(j->node, "incomplete");
}
constexpr lease::Kind kJoin{lease::KindId::Join, "join", kJoinMax, false, nullptr, &given_up, 1, true};

// The sequence ends: its line, its claim, its record.
void close(int node, const char* how) {
    State& s = st();
    Joiner* j = find(node);
    if (!j) return;
    size_t ok = 0, failed = 0;
    for (Mark m : j->mark) {
        ok += m == Mark::Ok;
        failed += m == Mark::Failed;
    }
    NXLOG_I(kTag, "Co-op join n%d (%s): %s after %.1f s, %zu of %zu steps ok%s", node, notice::name_of(static_cast<uint8_t>(node)).c_str(),
            how, qpc::seconds() - j->at, ok, kSteps, failed ? " (see the failed lines)" : "");
    if (const lease::Id id = lease::find(kJoin, static_cast<uint64_t>(node))) lease::end(id, how);
    std::erase_if(s.joiners, [node](const Joiner& x) { return x.node == node; });
}

void mark(Joiner& j, Step step, Mark m, const std::string& text) {
    const size_t i = static_cast<size_t>(step);
    if (j.mark[i] == Mark::Ok || j.mark[i] == Mark::Failed) return;
    if (m == Mark::Wait && j.mark[i] == Mark::Wait && j.last[i] == text) return;
    j.mark[i] = m;
    j.last[i] = text;
    const double t = qpc::seconds() - j.at;
    if (m == Mark::Ok) NXLOG_I(kTag, "Co-op join n%d: %s ok (%.1f s): %s", j.node, step_name(step), t, text.c_str());
    else if (m == Mark::Failed) NXLOG_W(kTag, "Co-op join n%d: %s failed: %s (%.1f s)", j.node, step_name(step), text.c_str(), t);
    else NXLOG_I(kTag, "Co-op join n%d: %s waits: %s (%.1f s)", j.node, step_name(step), text.c_str(), t);
    for (Mark x : j.mark)
        if (x != Mark::Ok && x != Mark::Failed) return;
    close(j.node, "complete");
}

// The authority: a node joined. Its slate is looked at before anything of the joiner is taken.
void start(int node) {
    State& s = st();
    if (find(node)) close(node, "joined again (the old sequence ends)");
    s.joiners.push_back(Joiner{node, qpc::seconds()});
    Joiner& j = s.joiners.back();
    mark(j, Step::Channel, Mark::Ok, entry::in_trip() ? "in the session's channel; the group is in an area move: its pull waits for it"
                                                      : "in the session's channel");
    const std::vector<lease::Owned> owned = lease::owned(node);
    const size_t escorts = follow::led_by(node);
    if (owned.empty() && escorts == 0) {
        mark(j, Step::Slate, Mark::Ok, "no claim, escort or route names this node");
    } else {
        std::string list;
        for (const lease::Owned& o : owned) list += journal::fmt(" %s 0x%llx", o.name, static_cast<unsigned long long>(o.key));
        const size_t gone = lease::give_up_owned(node, "a new member on this node");
        mark(j, Step::Slate, Mark::Failed,
             journal::fmt("a leaver of this node left %zu claim(s) (given up:%s) and %zu escort(s)", gone, list.empty() ? " none" : list.c_str(),
                          escorts));
    }
    lease::take(kJoin, static_cast<uint64_t>(node), node);
}

// The authority: a member left. The summary comes before the parts take it out (this row is the table's first).
void leave(int node) {
    if (Joiner* j = find(node)) {
        NXLOG_W(kTag, "Co-op join n%d: left mid-join after %.1f s (not reached: %s)", node, qpc::seconds() - j->at, missed(*j).c_str());
        close(node, "left mid-join");
    }
    const std::vector<lease::Owned> owned = lease::owned(node);
    size_t records = 0;
    for (const lease::Owned& o : owned) records += o.kind == lease::KindId::Record;
    NXLOG_I(kTag, "Co-op leave n%d: ended %zu claims (%zu of them record claims), %zu escorts, vote %s", node, owned.size(), records,
            follow::led_by(node), vote::part_of(node).c_str());
    for (const lease::Owned& o : owned)
        NXLOG_I(kTag, "Co-op leave n%d: %s 0x%llx ends (owner left)", node, o.name, static_cast<unsigned long long>(o.key));
}

// A member: its standing reached Member after its join: the authority's sequence hears it.
void tell_standing(State& s) {
    if (s.standing_told || link::standing() != link::Standing::Member) return;
    const double t = qpc::seconds() - s.joined_at;
    const bool sent = link::to_authority(wire::Type::JoinStep, wire::Writer(link::self())
                                                                   .u8(static_cast<uint8_t>(Step::Standing))
                                                                   .u8(static_cast<uint8_t>(Mark::Ok))
                                                                   .u16(static_cast<uint16_t>(t * 10.0 > 65535.0 ? 65535.0 : t * 10.0))
                                                                   .take());
    if (!sent) return;   // told again next frame
    s.standing_told = true;
    NXLOG_I(kTag, "Co-op join (this member): standing Member ok (%.1f s after the channel's join)", t);
}

}  // namespace

void report(int node, Step step, Mark m, const char* fmt, ...) {
    if (!link::is_authority()) return;
    Joiner* j = find(node);
    if (!j) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    mark(*j, step, m, buf);
}

bool joining(int node) {
    const Joiner* j = find(node);
    if (!j) return false;
    const Mark m = j->mark[static_cast<size_t>(Step::Placed)];
    return m != Mark::Ok && m != Mark::Failed;
}

void on_step_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    const uint8_t step = r.u8(), m = r.u8();
    const uint16_t tenths = r.u16();
    if (!r.ok() || !link::is_authority() || step >= kSteps || m < 1 || m > 3) return;
    report(from, static_cast<Step>(step), static_cast<Mark>(m), "the member says so, %.1f s after its channel's join", tenths / 10.0);
}

void on_member(const parts::Member& e) {
    State& s = st();
    if (e.self) {
        s.member = e.joined && !e.authority;
        s.joined_at = qpc::seconds();
        s.standing_told = false;
        if (s.member) NXLOG_I(kTag, "Co-op join (this member): in the session's channel as n%d; its steps are logged on the authority", e.node);
        return;
    }
    if (!link::is_authority()) {   // told only while the authority is still here (a lost session drops every node, the host too)
        const std::vector<int> nodes = link::members();
        const bool host_here = std::find(nodes.begin(), nodes.end(), link::authority()) != nodes.end();
        if (!e.joined && !e.authority && host_here)
            tell_left(e.node);
        return;
    }
    if (!link::node_in_range(e.node, "a member's join or leave")) return;
    if (e.joined) {
        start(e.node);
        return;
    }
    leave(e.node);
    tell_left(e.node);
}

void on_session_change(bool, bool) {
    State& s = st();
    if (!s.joiners.empty())
        NXLOG_I(kTag, "Co-op join: the session changed: %zu open join sequence(s) end (their claims end with the session)", s.joiners.size());
    s.joiners.clear();
}

void tick() {
    State& s = st();
    if (s.member && link::in_session()) tell_standing(s);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::join

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's actor (pkp_coop_actor.h): the scopes, the record tags and the hooks on the contents scheduler.
//
// The scheduler SC (RE: modding-docs coop-v2/robustness/RE-Q1-Q25.md Q25, quests/QUEST-START-RE.md sections 1-3): 0x1350c0(SC, run
// slot) is the run queue's insert, a leaf whose run slot's u64 +0 is the record; it refuses only when the queue is full. Its six
// callers, all direct: the notifier 0x1353a0 (returns 0x13552c / 0x13559c; 39 posters, and the actions of a running record through
// the notices they post), the three pollers (0x13491c ids >= 7000, 0x134a1c 6000..6999, 0x134b1c the rest; tick step 3, before the
// run step), the resume 0x132a40 (0x132ba0; a content entry's load). The tick's run step 0x134b80 runs each queued slot with
// 0x131200(run slot) (its only caller, 0x134be4), which calls the action interpreter 0x12f690 per action; 0x134b80 clears the
// record's queued bit (record + 0x2c bit 1) once it finished. Runs never nest.
#include "core/pkp_coop_actor.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::actor {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kPolledFrom[] = {0x13491c, 0x134a1c, 0x134b1c};   // the three pollers' returns from 0x1350c0
constexpr uint64_t kNotifiedFrom[] = {0x13552c, 0x13559c};           // the notifier's two
constexpr uint64_t kResumedFrom = 0x132ba0;                          // the resume 0x132a40's
constexpr uint64_t kQueueCap = 0x119f70, kQueueCount = 0x119f74;     // SC + : u32 the run queue's capacity, its count
constexpr uint64_t kRecordFlags = layout::kContentsRecState;          // record + : u16, bit 1 queued
constexpr uint16_t kQueuedBit = 0x2;
constexpr double kKeep = 120.0;        // a tag outlives its record's queue by no more than this
constexpr size_t kTagsMax = 64;        // tagged records at once (was 16: a 17th was lost silently, census A-041)
constexpr size_t kNoneMax = 512;       // records said with no actor this session (then said again from the start)
constexpr uint64_t kCondWords = 10;    // words of a condition in the "no actor" line

constexpr refuse::Reason kNone{"actor.none", journal::Area::Event, 0.0};          // once per record, below
constexpr refuse::Reason kTagsFull{"actor.tags_full", journal::Area::Event, 30.0};
constexpr refuse::Reason kQueueFull{"queue.full", journal::Area::Event, 10.0};

struct Tag {
    uint64_t record = 0;
    Cause cause;
    double at = 0;
    bool ran = false;       // its first run was logged
};

struct State {
    std::vector<Cause> scopes;          // innermost last
    std::vector<Tag> tags;              // oldest first
    uint64_t running = 0;               // the record whose actions run now (0x131200), until the frame's tick
    std::vector<uint64_t> none_said;    // (entry << 32 | id) said with no actor this session
};
State& st() {
    static State s;
    return s;
}

Tag* find(uint64_t record) {
    if (!record) return nullptr;
    for (Tag& t : st().tags)
        if (t.record == record) return &t;
    return nullptr;
}

bool polled(uint64_t from) {
    return std::find(std::begin(kPolledFrom), std::end(kPolledFrom), from) != std::end(kPolledFrom);
}
bool notified(uint64_t from) {
    return std::find(std::begin(kNotifiedFrom), std::end(kNotifiedFrom), from) != std::end(kNotifiedFrom);
}

bool queued(uint64_t record) {
    return guest::ok(record, kRecordFlags + 2) && (guest::rd<uint16_t>(record + kRecordFlags) & kQueuedBit);
}

Record record_of(uint64_t record) {
    Record r;
    if (!guest::ok(record, layout::kContentsRecId + 4)) return r;
    r.entry = guest::rd<uint32_t>(record + layout::kContentsRecEntry);
    r.id = guest::rd<uint32_t>(record + layout::kContentsRecId);
    r.content = contentslists::content_id(contentslists::scheduler(base()), r.entry);
    return r;
}

// The first kCondWords words of the record's condition, for the "no actor" line.
std::string cond_words(uint64_t record) {
    if (!guest::ok(record, layout::kContentsRecCond + 8)) return "unreadable";
    const uint64_t cond = guest::rd<uint64_t>(record + layout::kContentsRecCond);
    if (!cond) return "none";
    if (!guest::ok(cond, kCondWords * 4)) return "unreadable";
    std::string out;
    for (uint64_t i = 0; i < kCondWords; ++i) out += journal::fmt("%s%x", i ? " " : "", guest::rd<uint32_t>(cond + i * 4));
    return out;
}

// A record queued with no cause: the authority's own, said once per record this session.
void say_none(uint64_t record, uint64_t from) {
    State& s = st();
    const Record r = record_of(record);
    const uint64_t key = uint64_t{r.entry} << 32 | r.id;
    if (std::find(s.none_said.begin(), s.none_said.end(), key) != s.none_said.end()) return;
    if (s.none_said.size() >= kNoneMax) s.none_said.clear();
    s.none_said.push_back(key);
    refuse::say(kNone, -1, "content %u record %u (entry %u) queued from main+0x%llx with no actor: the authority's own (cond %s)",
                r.content, r.id, r.entry, static_cast<unsigned long long>(from), cond_words(record).c_str());
}

// A poller queued the record with nothing credited: its condition holds a widened party leaf (pkp_coop_party_check.cpp) that a
// teammate meets now and the authority's own player does not: that teammate's.
bool check_of(uint64_t record, Cause* cause, std::string* source) {
    if (!guest::ok(record, layout::kContentsRecCond + 8)) return false;
    const uint64_t cond = guest::rd<uint64_t>(record + layout::kContentsRecCond);
    uint8_t node = 0;
    uint32_t kind = 0;
    std::string what;
    if (!cond || !party::check_of(cond, &node, &kind, &what)) return false;
    *cause = Cause{node, Why::Check, kind, 0};
    *source = "party check: " + what;
    return true;
}

void put(uint64_t record, const Cause& cause, const std::string& source, uint64_t from) {
    State& s = st();
    if (s.tags.size() >= kTagsMax) {
        const Record old = record_of(s.tags.front().record);
        refuse::say(kTagsFull, s.tags.front().cause.node, "%zu records tagged: the oldest (content %u record %u, %.0f s) is dropped",
                    s.tags.size(), old.content, old.id, qpc::seconds() - s.tags.front().at);
        s.tags.erase(s.tags.begin());
    }
    s.tags.push_back(Tag{record, cause, qpc::seconds(), false});
    const Record r = record_of(record);
    NXLOG_I(kTag, "Co-op actor: record %u/%u queued for %s (%s; main+0x%llx)", r.content, r.id, name(cause).c_str(), source.c_str(),
            static_cast<unsigned long long>(from));
}

}  // namespace

Scope::Scope(const Cause& c) { st().scopes.push_back(c); }
Scope::~Scope() {
    State& s = st();
    if (!s.scopes.empty()) s.scopes.pop_back();
}

bool now(Cause* out) {
    const State& s = st();
    if (!s.scopes.empty()) {
        *out = s.scopes.back();
        return true;
    }
    for (const Tag& t : s.tags)
        if (t.record == s.running && s.running) {
            *out = t.cause;
            return true;
        }
    return false;
}

bool tag_of(uint64_t record, Cause* out) {
    const Tag* t = find(record);
    if (!t) return false;
    *out = t->cause;
    return true;
}

bool member_now(Cause* out) { return now(out) && out->node >= 0 && out->node != link::self(); }

const char* why_name(Why w) {
    switch (w) {
    case Why::Notice: return "notice";
    case Why::Talk: return "first talk";
    case Why::QuestAsk: return "quest ask";
    case Why::Outcome: return "finished request";
    case Why::Shared: return "shared";
    case Why::Chain: return "chain from record";
    case Why::Run: return "record run";
    case Why::Credit: return "credit of id";
    case Why::Check: return "party check of leaf";
    case Why::RanHere: return "record run here";
    }
    return "?";
}

std::string name(const Cause& c) {
    if (c.node < 0) return "the authority's own player";
    std::string out = c.node == link::self() ? journal::fmt("n%d (this player)", c.node)
                                             : journal::fmt("n%d (%s)", c.node, notice::name_of(static_cast<uint8_t>(c.node)).c_str());
    out += journal::fmt(" %s %u", why_name(c.why), c.ref);
    if (c.seq) out += journal::fmt(" seq %u", c.seq);
    return out;
}

bool running(Record* out) {
    const State& s = st();
    if (!s.running || !guest::ok(s.running, kRecordFlags + 2)) return false;
    *out = record_of(s.running);
    return true;
}

uint64_t running_record() { return st().running; }

int on_record_queued(::Ctx* c) {
    if (!link::in_session() || !link::is_authority()) return 0;
    State& s = st();
    uint64_t record = 0;
    if (!guest::read(c->x[1], record) || !guest::ok(record, kRecordFlags + 2)) return 0;
    const uint64_t from = c->x[30] - base();
    const uint64_t sc = c->x[0];
    Cause cause;
    std::string source;
    bool have = false;
    if (!s.scopes.empty()) {
        cause = s.scopes.back();
        source = "scope";
        have = true;
    } else if (notified(from)) {
        const Tag* parent = find(s.running);
        if (parent && queued(parent->record)) {   // inside the parent's run, or later in its frame (no run-end site yet)
            const Record p = record_of(parent->record);
            cause = parent->cause;
            cause.why = Why::Chain;
            cause.ref = p.id;
            source = journal::fmt("chain: a notice while content %u record %u (still queued) runs for %s; a late notice of the same "
                                  "frame reads the same until the run-end site (RE-Q1-Q25 25.4)",
                                  p.content, p.id, name(parent->cause).c_str());
            have = true;
        }
    } else if (polled(from)) {
        have = credit_of(record, &cause, &source);
        if (!have) have = check_of(record, &cause, &source);
    }
    if (guest::ok(sc + kQueueCap, 8) && guest::rd<uint32_t>(sc + kQueueCount) >= guest::rd<uint32_t>(sc + kQueueCap)) {
        const Record r = record_of(record);
        refuse::say(kQueueFull, have ? cause.node : -1,
                    "content %u record %u (main+0x%llx, for %s): the run queue is full (%u of %u); the game drops it", r.content, r.id,
                    static_cast<unsigned long long>(from), have ? name(cause).c_str() : "no actor",
                    guest::rd<uint32_t>(sc + kQueueCount), guest::rd<uint32_t>(sc + kQueueCap));
        return 0;
    }
    if (find(record)) return 0;   // queued again before its tag ended: it keeps its first cause
    if (!have && from == kResumedFrom) {
        const Record r = record_of(record);
        NXLOG_I(kTag, "Co-op actor: record %u/%u (entry %u) resumed at its saved pc: the authority's own (no cause is saved)", r.content,
                r.id, r.entry);
        return 0;
    }
    if (!have || cause.node < 0 || cause.node == link::self()) {
        if (!have) say_none(record, from);
        return 0;
    }
    put(record, cause, source, from);
    return 0;
}

int on_record_run(::Ctx* c) {
    State& s = st();
    uint64_t record = 0;
    s.running = guest::read(c->x[0], record) ? record : 0;
    Tag* t = find(s.running);
    const Record r = record_of(record);
    if (!t) {   // the authority's own run: what it writes to its content is its own again
        detail::ledger_clear(Domain::Record, uint64_t{r.entry} << 32 | r.id);
        detail::ledger_clear(Domain::Content, r.entry);
        return 0;
    }
    if (!t->ran)
        NXLOG_I(kTag, "Co-op actor: record %u/%u runs for %s (%.1f s after its queue)", r.content, r.id, name(t->cause).c_str(),
                qpc::seconds() - t->at);
    t->ran = true;
    // What it writes to its own content (its done bit, flags, vars, timers) is read by the content's polled records (leaves 0x1,
    // 0xa, 0x1e, 0x14, 0x1f; RE-Q1-Q25 Q1 item 3): credited coarsely, per record and per entry.
    Cause run = t->cause;
    run.why = Why::RanHere;   // the authority ran it: what follows it is not waited for on that player (pkp_coop_claims_grant.cpp)
    run.ref = r.id;
    credit(Domain::Record, uint64_t{r.entry} << 32 | r.id, run);
    credit(Domain::Content, r.entry, run);
    return 0;
}

void tick() {
    State& s = st();
    s.running = 0;   // a frame's records have run: a release outside a record is nobody's
    if (!link::in_session() || !link::is_authority()) {
        s.tags.clear();
        return;
    }
    const double now_s = qpc::seconds();
    std::erase_if(s.tags, [now_s](const Tag& t) { return !queued(t.record) || now_s - t.at >= kKeep; });
    detail::ledger_tick();
}

void on_member(int node, bool joined) {
    if (joined) return;
    State& s = st();
    const size_t before = s.tags.size();
    std::erase_if(s.tags, [node](const Tag& t) { return t.cause.node == node; });
    if (s.tags.size() != before)
        NXLOG_I(kTag, "Co-op actor: node %d left: %zu record tag(s) of it end (those records run as the authority's own)", node,
                before - s.tags.size());
    detail::ledger_drop(node);
}

void on_session_change(bool joined) {
    State& s = st();
    if (!s.tags.empty()) NXLOG_I(kTag, "Co-op actor: %s a session: %zu record tag(s) end", joined ? "joined" : "left", s.tags.size());
    s.tags.clear();
    s.none_said.clear();
    s.running = 0;
    detail::ledger_reset();
}

void reset() {
    st() = State{};
    detail::ledger_reset();
}

}  // namespace nxrt::games::pkp::coop::actor

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's actor, the credit ledger (pkp_coop_actor.h): what the authority wrote for a member, and the condition
// leaves a polled record is credited by.
//
// Why: a member's hand-in closes the request on the authority (requests::close), and a polled record whose condition reads that
// request passes at the next poll and queues the reward's follow-up (content 688 record 1: request 137 done and the swimming move ->
// scene 1895, WATERFALL-MOVE-RE.md). No notice queued it, so without a credit it is the authority's own and its scene plays on the
// host's screen, far from the creature. The pollers run before the run step in the scheduler's tick (RE-Q1-Q25.md 25.3), so state
// a member's record or intent wrote is read by a poller a frame later at the earliest: never a Chain, always a credit.
//
// The leaf table (pkp_coop_actor_leaves.inc, RE-Q1-Q25.md Q1): a condition leaf kind whose argument word names an id of a domain.
// The scan is by words (contentslists::each_leaf, negate 0, the row's size): an argument word that looks like such a leaf
// over-matches, within kCreditKeep of a credit of that very key only. Any value or op of the leaf; the newest credit wins.
#include "core/pkp_coop_actor.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::actor {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kCreditKeep = 300.0;   // a credit is read this long after its write (robustness PLAN 6b call 4, as #1035)
constexpr size_t kCreditsMax = 256;

enum class Key : uint8_t { Id, Entry, EntryId };

struct Leaf {
    uint32_t kind;
    uint64_t size;
    Domain domain;
    uint64_t id_at;
    uint8_t id_width;
    uint32_t id_mask, id_min, id_max;
    Key key;
    bool wild;
};
constexpr Leaf kLeaves[] = {
#include "core/pkp_coop_actor_leaves.inc"
};

struct Credit {
    Domain domain;
    uint64_t key;
    Cause cause;
    double at;
};

struct State {
    std::vector<Credit> credits;   // oldest first; one per (domain, key)
};
State& st() {
    static State s;
    return s;
}

const Credit* find(Domain d, uint64_t key, bool any) {
    const Credit* best = nullptr;
    for (const Credit& k : st().credits)
        if (k.domain == d && (any || k.key == key) && (!best || k.at > best->at)) best = &k;
    return best;
}

std::string key_text(Domain d, uint64_t key) {
    if (d == Domain::Record) return journal::fmt("entry %u record %u", static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key));
    if (d == Domain::Content) return journal::fmt("entry %u", static_cast<uint32_t>(key));
    return journal::fmt("%llu", static_cast<unsigned long long>(key));
}

}  // namespace

const char* domain_name(Domain d) {
    switch (d) {
    case Domain::Request: return "request";
    case Domain::StoryFlag: return "story flag";
    case Domain::Skill: return "move";
    case Domain::Item: return "item";
    case Domain::Purchase: return "shop entry";
    case Domain::Resident: return "resident";
    case Domain::Follower: return "follower";
    case Domain::Record: return "record";
    case Domain::Content: return "content";
    case Domain::Counter: return "counter";
    }
    return "?";
}

void credit(Domain d, uint64_t key, const Cause& c) {
    if (!link::in_session() || !link::is_authority() || c.node < 0 || c.node == link::self()) return;
    State& s = st();
    const bool again = std::erase_if(s.credits, [d, key](const Credit& k) { return k.domain == d && k.key == key; }) != 0;
    if (s.credits.size() >= kCreditsMax) {
        const Credit& old = s.credits.front();
        NXLOG_W(kTag, "Co-op actor: credit table full (%zu): oldest %s %s (%.0f s, %s) dropped", s.credits.size(),
                domain_name(old.domain), key_text(old.domain, old.key).c_str(), qpc::seconds() - old.at, name(old.cause).c_str());
        s.credits.erase(s.credits.begin());
    }
    s.credits.push_back(Credit{d, key, c, qpc::seconds()});
    if (!again || (d != Domain::Record && d != Domain::Content))   // a record's run credits on every run: its renewals are quiet
        NXLOG_I(kTag, "Co-op actor: credit %s %s for %s", domain_name(d), key_text(d, key).c_str(), name(c).c_str());
}

bool credit_of(uint64_t record, Cause* out, std::string* what) {
    if (st().credits.empty() || !guest::ok(record, layout::kContentsRecCond + 8)) return false;
    const uint64_t cond = guest::rd<uint64_t>(record + layout::kContentsRecCond);
    if (!cond) return false;
    const uint32_t entry = guest::rd<uint32_t>(record + layout::kContentsRecEntry);
    const double now = qpc::seconds();
    const Credit* best = nullptr;
    const Leaf* by = nullptr;
    for (const Leaf& l : kLeaves)
        contentslists::each_leaf(cond, l.kind, l.size, [&](uint64_t leaf, uint64_t left) {
            if (left < l.size) return false;
            uint32_t id = 0;
            if (l.id_width == 2) id = guest::rd<uint16_t>(leaf + l.id_at) & l.id_mask;
            else if (l.id_width == 4) id = guest::rd<uint32_t>(leaf + l.id_at) & l.id_mask;
            const bool in_range = id >= l.id_min && id <= l.id_max;
            if (!in_range && !l.wild) return false;
            const uint64_t key = l.key == Key::Entry ? entry : l.key == Key::EntryId ? (uint64_t{entry} << 32 | id) : id;
            const Credit* k = find(l.domain, key, !in_range);
            if (k && now - k->at <= kCreditKeep && (!best || k->at > best->at)) {
                best = k;
                by = &l;
            }
            return false;   // every leaf: the newest credit wins
        });   // words that cannot be read: no credit (the record stays the authority's own)
    if (!best) return false;
    *out = best->cause;
    // A credit of the authority's own run for that player: that player's still, as a chain, but no ask of it is waited for.
    out->why = best->cause.why == Why::RanHere ? Why::Chain : Why::Credit;
    out->ref = static_cast<uint32_t>(best->key);
    *what = journal::fmt("credit: leaf 0x%x reads %s %s, credited %.1f s ago for %s", by->kind, domain_name(best->domain),
                         key_text(best->domain, best->key).c_str(), now - best->at, name(best->cause).c_str());
    return true;
}

namespace detail {

void ledger_tick() {
    const double now = qpc::seconds();
    std::erase_if(st().credits, [now](const Credit& k) { return now - k.at > kCreditKeep; });
}

void ledger_drop(int node) {
    State& s = st();
    const size_t before = s.credits.size();
    std::erase_if(s.credits, [node](const Credit& k) { return k.cause.node == node; });
    if (s.credits.size() != before) NXLOG_I(kTag, "Co-op actor: node %d left: %zu credit(s) of it end", node, before - s.credits.size());
}

void ledger_reset() { st() = State{}; }

void ledger_clear(Domain d, uint64_t key) {
    State& s = st();
    if (s.credits.empty()) return;
    const size_t before = s.credits.size();
    std::erase_if(s.credits, [d, key](const Credit& k) { return k.domain == d && k.key == key; });
    if (s.credits.size() != before)
        NXLOG_I(kTag, "Co-op actor: credit %s %s ends: the authority's own record ran there", domain_name(d), key_text(d, key).c_str());
}

}  // namespace detail

}  // namespace nxrt::games::pkp::coop::actor

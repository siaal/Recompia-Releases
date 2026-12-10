// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's claims (pkp_coop_lease.h): the registry, its clock, the looks and give-ups, the summaries.
#include "core/pkp_coop_lease.h"

#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::lease {

namespace {

constexpr const char* kTag = "pkp";
constexpr size_t kMax = 256;             // claims in the table; a full one gives up its oldest
constexpr double kTickEvery = 0.25;      // looks at 4 Hz
constexpr double kGrace = 10.0;          // after this process's own trip window, before any claim is looked at
constexpr double kWindowMax = 120.0;     // an owner in its own trip window keeps its claims this long
constexpr double kLate = 4.0;            // a beat later than two beats after the last one is logged
constexpr double kSummaryEvery = 30.0;   // the summary, only while a claim is older than kSummaryAge
constexpr double kSummaryAge = 30.0;
constexpr uint32_t kLogEvery = 10;       // a renewal line on the first look and every 10th
constexpr size_t kGensMax = 4096;        // generation counters kept (then all are forgotten: a counter only has to differ from the last)

constexpr refuse::Reason kBeatUnheld{"lease.beat_unheld", journal::Area::Sync, 30.0};
constexpr refuse::Reason kStaleGen{"claim.stale_gen", journal::Area::Sync, 10.0};

struct Claim {
    Id id = 0;
    const Kind* kind = nullptr;
    uint64_t key = 0;
    int owner = -1;
    double taken = 0, due = 0, last_beat = 0;   // the lease clock
    uint32_t looks = 0, unknowns = 0, renewals = 0;
    uint32_t word = 0;                          // the owner's last beat's word
    uint32_t gen = 0;                           // this claim's generation (State::gens at its take)
};
struct Window {
    double since = 0;
    bool capped = false;
};
struct Deferred {   // a give-up that writes save memory, waiting for this process's trip window to end
    const Kind* kind;
    uint64_t key;
    int owner;
    std::string why;
};
struct State {
    std::vector<Claim> claims;   // oldest first
    Id next = 1;
    bool paused = false;
    double paused_at = 0, paused_total = 0;   // real seconds
    double ticked = -kTickEvery, summarised = 0;
    std::unordered_map<int, Window> windows;   // owners whose beats say they are in their own trip window
    std::vector<Deferred> deferred;
    std::map<std::pair<uint8_t, uint64_t>, uint32_t> gens;   // (kind, key) -> the generation of its latest claim
};
State& st() {
    static State s;
    return s;
}

double clock_now() {
    const State& s = st();
    const double real = qpc::seconds();
    return real - s.paused_total - (s.paused ? real - s.paused_at : 0.0);
}

Claim* by_id(Id id) {
    for (Claim& c : st().claims)
        if (c.id == id) return &c;
    return nullptr;
}

Claim* by_key(uint8_t kind, uint64_t key) {
    for (Claim& c : st().claims)
        if (static_cast<uint8_t>(c.kind->id) == kind && c.key == key) return &c;
    return nullptr;
}

unsigned long long hex(uint64_t key) { return static_cast<unsigned long long>(key); }

std::string beat_text(const Claim& c, double now) {
    return c.kind->beaten ? journal::fmt("last beat %.1f s ago", now - c.last_beat) : std::string("local");
}

// Out of the table first, then the kind's release path (now, or at the end of this process's trip window).
void give_up(Id id, const std::string& why) {
    State& s = st();
    Claim* found = by_id(id);
    if (!found) return;
    const Claim c = *found;
    s.claims.erase(s.claims.begin() + (found - s.claims.data()));
    const double now = clock_now();
    NXLOG_W(kTag, "Co-op lease: %s 0x%llx given up: %s after %.1f s held by n%d (%s, %u look(s))", c.kind->name, hex(c.key),
            why.c_str(), now - c.taken, c.owner, beat_text(c, now).c_str(), c.looks);
    flight::claim(static_cast<uint8_t>(c.kind->id), c.key, c.owner, 3, 0);
    if (!c.kind->give_up) return;
    if (!c.kind->trip_safe && entry::in_trip()) {
        s.deferred.push_back(Deferred{c.kind, c.key, c.owner, why});
        NXLOG_I(kTag, "Co-op lease: %s 0x%llx's release waits for this process's trip window to end", c.kind->name, hex(c.key));
        return;
    }
    c.kind->give_up(c.key, c.owner, why.c_str());
}

void look(Id id) {
    Claim* c = by_id(id);
    if (!c) return;
    const Kind& k = *c->kind;
    const uint64_t key = c->key;
    const int owner = c->owner;
    ++c->looks;
    const Live live = k.check ? k.check(key, owner) : Live::Unknown;   // may take or end claims: c is found again below
    c = by_id(id);
    if (!c) return;
    const double now = clock_now();
    const double beat_age = now - c->last_beat;
    if (k.beaten && beat_age > k.ttl && live != Live::Yes) {
        give_up(id, journal::fmt("no beat for %.1f s", beat_age));
        return;
    }
    switch (live) {
    case Live::Yes:   // live by the real state: a silent owner is not looked at again before a ttl
        c->unknowns = 0;
        c->due = now + k.ttl;
        c->last_beat = std::max(c->last_beat, now);
        if (++c->renewals == 1 || c->renewals % kLogEvery == 0)
            NXLOG_I(kTag, "Co-op lease: %s 0x%llx check: live, renewed (%u) by n%d", k.name, hex(key), c->renewals, owner);
        return;
    case Live::No:
        give_up(id, "check: not live any more");
        return;
    case Live::Unknown:
        ++c->unknowns;
        if (k.renew_max && c->unknowns >= k.renew_max) {
            give_up(id, journal::fmt("check unknown %u time(s) in a row", c->unknowns));
            return;
        }
        c->due = now + k.ttl;
        if (c->unknowns == 1 || c->unknowns % kLogEvery == 0) {
            const std::string max = k.renew_max ? journal::fmt("%u", k.renew_max) : std::string("none");
            NXLOG_I(kTag, "Co-op lease: %s 0x%llx check: unknown, renewed (%u/%s) by n%d, %s", k.name, hex(key), c->unknowns,
                    max.c_str(), owner, beat_text(*c, now).c_str());
        }
        return;
    }
}

void pause_edges() {
    State& s = st();
    const bool trip = link::in_session() && entry::in_trip();
    const double real = qpc::seconds();
    if (trip && !s.paused) {
        s.paused = true;
        s.paused_at = real;
        NXLOG_I(kTag, "Co-op lease: clock paused: own trip window (%zu claim(s))", s.claims.size());
    } else if (!trip && s.paused) {
        s.paused_total += real - s.paused_at;
        s.paused = false;
        const double now = clock_now();
        for (Claim& c : s.claims) {   // the grace covers both looks: the ttl's and a silent owner's
            c.due = std::max(c.due, now + kGrace);
            c.last_beat = std::max(c.last_beat, now + kGrace - c.kind->ttl);
        }
        NXLOG_I(kTag, "Co-op lease: clock resumed after %.1f s (+%.0f s grace for %zu claim(s))", real - s.paused_at, kGrace,
                s.claims.size());
    }
}

void summary(double now) {
    State& s = st();
    if (now - s.summarised < kSummaryEvery) return;
    s.summarised = now;
    bool old = false;
    for (const Claim& c : s.claims) old = old || now - c.taken > kSummaryAge;
    if (!old) return;
    std::string line;
    std::vector<const Kind*> kinds;
    for (const Claim& c : s.claims)
        if (std::find(kinds.begin(), kinds.end(), c.kind) == kinds.end()) kinds.push_back(c.kind);
    for (const Kind* k : kinds) {
        size_t n = 0;
        double oldest = 0;
        for (const Claim& c : s.claims)
            if (c.kind == k) {
                ++n;
                oldest = std::max(oldest, now - c.taken);
            }
        line += journal::fmt("%s%s %zu (oldest %.0f s)", line.empty() ? "" : ", ", k->name, n, oldest);
    }
    NXLOG_I(kTag, "Co-op lease: held: %s", line.c_str());
    for (const Claim& c : s.claims)
        if (now - c.taken > kSummaryAge)
            NXLOG_I(kTag, "Co-op lease: %s 0x%llx held %.0f s by n%d (%s, %u look(s), %u unknown in a row)", c.kind->name, hex(c.key),
                    now - c.taken, c.owner, beat_text(c, now).c_str(), c.looks, c.unknowns);
}

}  // namespace

Id take(const Kind& k, uint64_t key, int owner) {
    State& s = st();
    const double now = clock_now();
    if (Claim* old = by_key(static_cast<uint8_t>(k.id), key)) {
        NXLOG_I(kTag, "Co-op lease: %s 0x%llx %s n%d (was n%d's for %.1f s, gen %u)", k.name, hex(key),
                old->owner == owner ? "taken again by" : "replaced: now", owner, old->owner, now - old->taken, old->gen);
        s.claims.erase(s.claims.begin() + (old - s.claims.data()));
    }
    if (s.claims.size() >= kMax) give_up(s.claims.front().id, journal::fmt("the table is full (%zu)", kMax));
    if (s.gens.size() >= kGensMax) {
        NXLOG_W(kTag, "Co-op lease: %zu generation counters kept: all forgotten", s.gens.size());
        s.gens.clear();
    }
    uint32_t& g = s.gens[{static_cast<uint8_t>(k.id), key}];
    if (!++g) g = 1;
    const Id id = s.next++;
    if (!s.next) s.next = 1;
    s.claims.push_back(Claim{id, &k, key, owner, now, now + k.ttl, now, 0, 0, 0, 0, g});
    flight::claim(static_cast<uint8_t>(k.id), key, owner, 0, k.ttl);
    NXLOG_I(kTag, "Co-op lease: %s 0x%llx taken by n%d (ttl %.0f s, %s, gen %u)", k.name, hex(key), owner, k.ttl,
            k.beaten ? "beaten" : "local", g);
    return id;
}

void renew(Id id) {
    Claim* c = by_id(id);
    if (!c) return;
    const double now = clock_now();
    c->due = now + c->kind->ttl;
    c->last_beat = now;
    c->unknowns = 0;
}

bool end(Id id, const char* why) {
    State& s = st();
    Claim* c = by_id(id);
    if (!c) return false;
    NXLOG_I(kTag, "Co-op lease: %s 0x%llx ended: %s after %.1f s (n%d)", c->kind->name, hex(c->key), why, clock_now() - c->taken,
            c->owner);
    flight::claim(static_cast<uint8_t>(c->kind->id), c->key, c->owner, 2, 0);
    s.claims.erase(s.claims.begin() + (c - s.claims.data()));
    return true;
}

Id find(const Kind& k, uint64_t key) {
    const Claim* c = by_key(static_cast<uint8_t>(k.id), key);
    return c ? c->id : 0;
}

bool held(const Kind& k, uint64_t key, int* owner) {
    const Claim* c = by_key(static_cast<uint8_t>(k.id), key);
    if (c && owner) *owner = c->owner;
    return c != nullptr;
}

uint32_t word(Id id) {
    const Claim* c = by_id(id);
    return c ? c->word : 0;
}

uint32_t gen(Id id) {
    const Claim* c = by_id(id);
    return c ? c->gen : 0;
}

uint32_t gen_of(const Kind& k, uint64_t key) {
    const auto it = st().gens.find({static_cast<uint8_t>(k.id), key});
    return it == st().gens.end() ? 0 : it->second;
}

bool gen_ok(int node, const Kind& k, uint64_t key, uint32_t gen, const char* what) {
    const Claim* c = by_key(static_cast<uint8_t>(k.id), key);
    if (!gen || !c || c->owner != node || gen == c->gen) return true;
    flight::claim(static_cast<uint8_t>(k.id), key, node, 4, 0);
    refuse::say(kStaleGen, node, "%s 0x%llx: %s from n%d for claim gen %u, the claim now is gen %u (taken by n%d %.1f s ago): not applied",
                k.name, hex(key), what, node, gen, c->gen, c->owner, clock_now() - c->taken);
    return false;
}

bool give_up_claim(Id id, const char* why) {
    if (!by_id(id)) return false;
    give_up(id, why);
    return true;
}

uint32_t unknowns(Id id) {
    const Claim* c = by_id(id);
    return c ? c->unknowns : 0;
}

std::vector<Entry> list(const Kind& k) {
    std::vector<Entry> out;
    for (const Claim& c : st().claims)
        if (c.kind->id == k.id) out.push_back(Entry{c.key, c.owner});
    return out;
}

void tick() {
    State& s = st();
    detail::beat_tick();
    const double real = qpc::seconds();
    if (real - s.ticked < kTickEvery) return;
    s.ticked = real;
    pause_edges();
    if (s.paused) return;
    if (!s.deferred.empty() && !entry::in_trip()) {
        std::vector<Deferred> due = std::move(s.deferred);
        s.deferred.clear();
        for (const Deferred& d : due) {
            NXLOG_I(kTag, "Co-op lease: %s 0x%llx released after the trip window (%s)", d.kind->name, hex(d.key), d.why.c_str());
            d.kind->give_up(d.key, d.owner, d.why.c_str());
        }
    }
    const double now = clock_now();
    std::vector<Id> due;
    for (const Claim& c : s.claims)   // a beaten claim is also looked at as soon as its owner has been silent for a ttl
        if (now >= c.due || (c.kind->beaten && now - c.last_beat > c.kind->ttl)) due.push_back(c.id);
    for (Id id : due) look(id);
    summary(now);
}

std::vector<Owned> owned(int node) {
    std::vector<Owned> out;
    for (const Claim& c : st().claims)
        if (c.owner == node) out.push_back(Owned{c.kind->id, c.kind->name, c.key});
    return out;
}

size_t give_up_owned(int node, const char* why) {
    std::vector<Id> ids;
    for (const Claim& c : st().claims)
        if (c.owner == node) ids.push_back(c.id);
    if (!ids.empty()) NXLOG_I(kTag, "Co-op lease: node %d: its %zu claim(s) are given up (%s)", node, ids.size(), why);
    for (Id id : ids) give_up(id, why);
    return ids.size();
}

void on_member(int node, bool joined) {
    st().windows.erase(node);
    if (!joined) give_up_owned(node, kOwnerLeft);
}

void on_session_change(bool joined) {
    State& s = st();
    if (!s.claims.empty())
        NXLOG_I(kTag, "Co-op lease: %s a session: %zu claim(s) end", joined ? "joined" : "left", s.claims.size());
    while (!s.claims.empty()) end(s.claims.front().id, "session");
    s.deferred.clear();
    s.windows.clear();
    detail::beat_reset();
}

void reset() {
    st() = State{};
    detail::beat_reset();
}

bool in_window(int node) {
    const State& s = st();
    const auto it = s.windows.find(node);
    return it != s.windows.end() && !it->second.capped;
}

namespace detail {

void beaten(int node, uint8_t kind, uint64_t key, uint32_t word, uint32_t gen) {
    Claim* c = by_key(kind, key);
    if (!c || c->owner != node) {
        if (c) refuse::say(kBeatUnheld, node, "kind %u key 0x%llx: held by n%d", kind, hex(key), c->owner);
        else refuse::say(kBeatUnheld, node, "kind %u key 0x%llx: no such claim (ended or given up)", kind, hex(key));
        return;
    }
    if (!gen_ok(node, *c->kind, key, gen, "a beat (not counted)")) return;
    const double now = clock_now();
    if (c->kind->beaten && now - c->last_beat > kLate)
        NXLOG_W(kTag, "Co-op lease: %s 0x%llx beaten late: %.1f s since the last beat (n%d)", c->kind->name, hex(key),
                now - c->last_beat, node);
    c->last_beat = now;
    c->word = word;
}

void in_window(int node, bool in) {
    State& s = st();
    const double now = clock_now();
    auto it = s.windows.find(node);
    if (!in) {
        if (it == s.windows.end()) return;
        NXLOG_I(kTag, "Co-op lease: node %d out of its trip window after %.1f s", node, now - it->second.since);
        s.windows.erase(it);
        return;
    }
    if (it == s.windows.end()) {
        it = s.windows.emplace(node, Window{now, false}).first;
        NXLOG_I(kTag, "Co-op lease: node %d in its trip window: its claims are kept (up to %.0f s)", node, kWindowMax);
    }
    Window& w = it->second;
    if (now - w.since > kWindowMax) {
        if (!w.capped)
            NXLOG_W(kTag, "Co-op lease: node %d in its trip window for %.0f s: its claims are no longer kept for it", node, now - w.since);
        w.capped = true;
        return;
    }
    for (Claim& c : s.claims)
        if (c.owner == node && c.kind->beaten) c.last_beat = now;
}

}  // namespace detail

}  // namespace nxrt::games::pkp::coop::lease

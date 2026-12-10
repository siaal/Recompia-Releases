// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's shared-state digests, and the audit and repair of the union domains (pkp_coop_internal.h digest, the
// State* messages in pkp_coop_wire.h). RE: modding-docs coop-v2/sync-overhaul (PLAN.md 3.3 to 3.5 and 5.2, RE-Q7-Q8-fields.md).
// What the shared parts promise is that every member ends with the authority's quest states, abilities, the dex, habitats, recipes,
// unlock lists, visited areas, played scenes and tips (and, watched the same way, the area levels, gates and open areas the game
// reads). When one
// member does not (a dex entry that reached 3 players of 4), each part's own lines say what it applied, but not that the result
// differs. So:
//   - the authority sends every member a digest of each domain (a hash of its set entries and their count) every kDigestEvery seconds;
//   - a member compares its own. One differing digest can be a change still on its way, so a domain is a MISMATCH (Warn) once it
//     differs in two digests in a row, or in the first digest after the authority answered the member's pull (entry::synced(): the
//     state is fresh then); the member asks for the authority's entries (StateAsk, once per kAskEvery per domain);
//   - with them (StateFull), the member logs every entry that differs (the authority's value and its own) and sends them (up to
//     kReportMax) to the authority (StateReport), which writes them in its own log: a host's log alone shows which member lacks what.
// Each reader returns its entries under the shared bits' mask (PLAN 3.5: dex bits 0..3, habitat bits 0 / 1, recipe bit 1, the unlock
// lists' and tips' bit 0, played scenes), so the hash and the repair see the same bits and a per-player bit never shows as a difference.
// A union domain (Mode::Union: knowledge, set only) is repaired both ways, bit by bit: the bits the authority has and this member lacks
// go to the domain's part (its repair: the same queue its message handler feeds, the game's own setter applies them); the bits the
// member has and the authority lacks reach the authority in the StateReport and go to its part the same way; the other members get them
// at their next differing digest. A host domain (Mode::FromHost: the visited areas, which only the host records in a session,
// pkp_coop_unlocks.cpp) is repaired one way: a member takes the bits it lacks, and the bits only it has are its own world's (solo
// play), never taken by the authority. Once a StateFull shows that a member differs only by such bits of its own, that pair of hashes
// (the authority's, its own) counts as equal until either changes, so the member does not ask again every kAskEvery and the field audit
// does not report that domain's rows (own_extras). A pull domain (Mode::Pull) is carried by its own part (the quest states by the
// story's share and a member's steps; the trainer level, the story flags, the abilities and the area levels by the group record,
// pkp_coop_group.cpp), and the authority is the truth: once it differs in kPullAfter digests in a row (or the field audit names one of
// its rows, request_pull), the member's next StateFull hands the authority's entries to that part, which writes them its own way at
// its own safe moment (the story: every quest to the authority's state, lowered too; the group record: its copy over the save, the
// holds let go, no rise rule). One pull per pair of hashes: a pull that did not settle it is not made again until either hash
// changes. A watch domain (the open areas, story record 9 in pkp_coop_records.cpp; the gates and the homes, the game's own
// replication) has no part that could take the authority's value, so it is logged only.
// The asks are bounded (lease kind DigestAsk, one claim per domain while it differs): a domain asked about kAskMax times with the same
// pair of hashes is given up (one line) until either hash changes or an area entry; every repair or pull happens inside that bound.
// Nothing is compared or applied while this process is in its trip window or, on a member, before the authority answered the pull
// of its last area entry (entry::synced()); a digest, a StateFull or a StateReport skipped for that says so (the first of a stretch,
// and how many were skipped once it is synced again).
// The keep (PLAN 3.3): an area move reloads CMNDAT on every process, and the save before it is not guaranteed (RE-Q1-Q2), so a bit set
// since the last save would be lost. Each process keeps the union and host domains' entries as last seen here (each look, and once more
// at its trip filing 0xbcde0), and at its stage play start 0xb4240 queues what the load lost back into the domain's part.
// Every look writes a line (j.sync digest) when a domain's own hash changed, on every process, so logs can also be compared by hand.
#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_schema.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::digest {

namespace {

constexpr const char* kTag = "pkp";

constexpr double kDigestEvery = 30.0, kAskEvery = 30.0;
constexpr size_t kReportMax = 4096;   // entries one StateReport carries
constexpr size_t kLogMax = 64, kDiffLines = 400;
constexpr uint8_t kPullAfter = 3;     // a pull domain that differs in this many digests in a row takes the authority's entries
constexpr uint8_t kAskMax = 4;        // looks (one per kAskEvery) a domain's ask claim lives with the same hashes, then given up

enum class Mode : uint8_t {
    Union,      // set-only knowledge: repaired both ways through its part's queue, kept over area loads
    FromHost,   // set-only knowledge only the authority records: a member takes what it lacks, its own extra bits stay its own; kept
    Pull,       // the authority's value: a member that differs for good hands the authority's entries to the domain's part
    Watch,      // compared and logged only: no part could take the authority's value
};

// The pull domains carried by the group record: the field's copy goes over the save at the record's next safe moment.
size_t pull_abilities(const Entries& host) { return group::pull_field(group::Domain::Abilities, "digest") ? host.size() : 0; }
size_t pull_levels(const Entries& host) { return group::pull_field(group::Domain::AreaLevels, "digest") ? host.size() : 0; }
size_t pull_trainer(const Entries& host) { return group::pull_field(group::Domain::TrainerLevel, "digest") ? host.size() : 0; }
size_t pull_flags(const Entries& host) { return group::pull_field(group::Domain::StoryFlags, "digest") ? host.size() : 0; }

struct Domain {
    uint8_t id;
    const char* name;
    Mode mode;
    bool (*read)(Entries& out);
    size_t (*repair)(const Entries& theirs, int origin);   // Union and FromHost
    size_t (*pull)(const Entries& host);                   // Pull: the authority's entries to the part; how many it took
    const char* part;                                       // the part whose queue the repair or the pull feeds (log lines)
};
constexpr Domain kDomains[] = {
    {1, "quests", Mode::Pull, &quest_states, nullptr, &story::pull, "story"},
    {2, "abilities", Mode::Pull, &abilities, nullptr, &pull_abilities, "group record"},
    {3, "dex", Mode::Union, &dex, &discovery::repair_dex, nullptr, "discovery"},
    {4, "habitats", Mode::Union, &habitats, &discovery::repair_habitats, nullptr, "discovery"},
    {5, "recipes", Mode::Union, &recipes, &recipes::repair, nullptr, "recipes"},
    {6, "unlocks", Mode::Union, &unlocks, &unlocks::repair, nullptr, "unlocks"},
    {7, "scenes", Mode::Union, &scenes, &events::repair_scenes, nullptr, "events"},
    {8, "area levels", Mode::Pull, &area_levels, nullptr, &pull_levels, "group record"},
    {9, "gates", Mode::Watch, &gates, nullptr, nullptr, nullptr},
    {10, "trainer level", Mode::Pull, &trainer_level, nullptr, &pull_trainer, "group record"},
    {11, "open areas", Mode::Watch, &open_areas, nullptr, nullptr, nullptr},
    {12, "story flags", Mode::Pull, &story_flags, nullptr, &pull_flags, "group record"},
    {13, "homes", Mode::Watch, &homes, nullptr, nullptr, nullptr},
    {14, "tutorials", Mode::Union, &tutorials, &tutorials::repair, nullptr, "tutorials"},
    {15, "areas", Mode::FromHost, &areas, &unlocks::repair, nullptr, "unlocks"},
};
constexpr size_t kCount = sizeof kDomains / sizeof kDomains[0];
constexpr bool domains_ok() {
    for (const Domain& d : kDomains) {
        const bool repairs = d.mode == Mode::Union || d.mode == Mode::FromHost, pulls = d.mode == Mode::Pull;
        if (repairs != (d.repair != nullptr) || pulls != (d.pull != nullptr) || (repairs || pulls) != (d.part != nullptr)) return false;
    }
    return true;
}
static_assert(domains_ok(), "kDomains: a union or host domain has a repair, a pull domain a pull, each its part; a watch domain none");
// Every digest domain the generated field table names (pkp_coop_schema.h; the field audit hashes those rows) is a domain here, so a
// field the table classes shared under a domain this list lacks stops the build (census A-150). Domain 11, the open areas, has no row.
constexpr bool schema_domains_ok() {
    for (const schema::Row& r : schema::kRows) {
        bool known = r.domain == 0;
        for (const Domain& d : kDomains) known = known || d.id == r.domain;
        if (!known) return false;
    }
    return true;
}
static_assert(schema_domains_ok(), "pkp_coop_schema.inc names a digest domain that kDomains does not have");
constexpr bool kept(const Domain& d) { return d.mode == Mode::Union || d.mode == Mode::FromHost; }

// A domain's ask claim (key: its id), taken when it starts to differ: renewed (unknown) at each look, given up after kAskMax of them
// with the same hashes (no ask until a hash changes or an area entry); ended when the domain is equal again.
void give_up_ask(uint64_t key, int, const char* why);
constexpr lease::Kind kAsk{lease::KindId::DigestAsk, "digest ask", kAskEvery, false, nullptr, &give_up_ask, kAskMax, true};

struct Mine {
    bool read = false;
    uint32_t hash = 0;
    uint16_t count = 0;
};
std::array<double, kCount> never() {
    std::array<double, kCount> a;
    a.fill(-1e9);
    return a;
}

struct Pair {   // the authority's hash of a domain and this member's, as one digest had them
    bool set = false;
    uint32_t host = 0, here = 0;
    bool is(uint32_t h, uint32_t m) const { return set && host == h && here == m; }
};

struct State {
    double sent_at = -1e9;
    std::array<uint32_t, kCount> logged_hash{};   // the own hash last written per domain
    std::array<bool, kCount> logged{};
    std::array<uint8_t, kCount> differs{};        // digests in a row this domain differed in (member)
    std::array<double, kCount> asked_at = never();
    std::array<Entries, kCount> keep;             // union and host domains: the entries last seen here (the keep)
    struct Own {
        bool set = false;
        uint32_t host = 0, here = 0;              // the two hashes when a StateFull showed only this member's own extra bits
    };
    std::array<Own, kCount> own{};                // member, host domains
    std::array<bool, kCount> own_now{};           // member: the last digest matched that pair
    bool trip_kept = false;                       // the keep was taken at this trip window's filing (cleared once it closed)
    uint32_t compared_epoch = 0;                  // member: the area entry whose first synced digest was compared
    bool first_since_join = true;                 // member: no repair from a compare yet in this session (log: at=join)
    std::array<Pair, kCount> last{};              // member: the hashes of the domain's last digest
    std::array<Pair, kCount> gave_up{};           // member: the hashes its asks were given up at (no ask until one changes)
    std::array<Pair, kCount> pulled{};            // member: the hashes its last pull was made at (no pull again until one changes)
    std::array<bool, kCount> pull_due{};          // member: the domain's next StateFull goes to its part (Pull)
    std::array<const char*, kCount> pull_why{};   // and what made it due (log lines)
    bool unsynced = false;                        // member: digests skipped since entry::synced() went false (one line per stretch)
    unsigned unsynced_skips = 0;
    double unsynced_since = 0;
};
State& st() {
    static State s;
    return s;
}

const Domain* domain_of(uint8_t id) {
    for (const Domain& d : kDomains)
        if (d.id == id) return &d;
    return nullptr;
}
size_t index_of(const Domain* d) { return static_cast<size_t>(d - kDomains); }

uint32_t hash_of(const Entries& e) {
    uint32_t h = kFnvBasis;
    for (const Entry& x : e) {
        const uint8_t b[8] = {static_cast<uint8_t>(x.id),           static_cast<uint8_t>(x.id >> 8),
                              static_cast<uint8_t>(x.id >> 16),     static_cast<uint8_t>(x.id >> 24),
                              static_cast<uint8_t>(x.value),        static_cast<uint8_t>(x.value >> 8),
                              static_cast<uint8_t>(x.value >> 16),  static_cast<uint8_t>(x.value >> 24)};
        h = fnv(h, b, sizeof b);
    }
    return h;
}

void sort_ids(Entries& e) {
    std::sort(e.begin(), e.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
}

Mine mine(const Domain& d, Entries* keep = nullptr) {
    Entries e;
    Mine m;
    if (!d.read(e)) return m;
    sort_ids(e);
    m.read = true;
    m.hash = hash_of(e);
    m.count = static_cast<uint16_t>(std::min<size_t>(e.size(), 0xffff));
    if (keep) *keep = std::move(e);
    return m;
}

// The bits of a that b lacks, per id (both sorted by id): an id b does not have keeps all its bits.
Entries minus(const Entries& a, const Entries& b) {
    Entries out;
    size_t j = 0;
    for (const Entry& x : a) {
        while (j < b.size() && b[j].id < x.id) ++j;
        const uint32_t lack = j < b.size() && b[j].id == x.id ? x.value & ~b[j].value : x.value;
        if (lack) out.push_back({x.id, lack});
    }
    return out;
}

// The union of a and b, per id, bit by bit (both sorted by id; the result too).
Entries merged(const Entries& a, const Entries& b) {
    Entries out;
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        if (j == b.size() || (i < a.size() && a[i].id < b[j].id)) out.push_back(a[i++]);
        else if (i == a.size() || b[j].id < a[i].id) out.push_back(b[j++]);
        else {
            out.push_back({a[i].id, a[i].value | b[j].value});
            ++i;
            ++j;
        }
    }
    return out;
}

std::string node_name(int node) {
    if (node == link::self()) return "here";
    if (node == link::authority()) return "host";
    return journal::fmt("node %d", node);
}

uint32_t value_of(const Entries& e, uint32_t id) {
    for (const Entry& x : e)
        if (x.id == id) return x.value;
    return 0;
}

// The repair accounting of one entry (flight::repair: the "Co-op repair:" line, the flight record, the minute's count).
void account(const Domain& d, const char* how, uint32_t id, uint32_t host, uint32_t here, uint8_t mode) {
    flight::repair(d.id, journal::fmt("%s %s", d.name, how), id, host, here, mode);
}

// One repair through the domain's part, with its line and one line per entry (host and member value; host/here: both sides' entries
// when the caller has them, else the entry's own bits are the host's and the member's are 0).
size_t repair(const Domain& d, const Entries& theirs, int origin, const char* at, const Entries* host = nullptr,
              const Entries* here = nullptr) {
    const size_t queued = d.repair(theirs, origin);
    journal::Rec(journal::Area::Sync, "sync repair")
        .in("domain=%s entries=%zu from=%s at=%s", d.name, theirs.size(), node_name(origin).c_str(), at)
        .out("queued %zu in %s", queued, d.part);
    std::vector<std::string> items;
    for (const Entry& e : theirs) {
        const uint32_t hv = host ? value_of(*host, e.id) : e.value, mv = here ? value_of(*here, e.id) : 0;
        if (items.size() < kLogMax) items.push_back(journal::fmt("%u host=0x%x member=0x%x lacking=0x%x", e.id, hv, mv, e.value));
        account(d, "repair", e.id, hv, mv, 0);
    }
    if (!items.empty()) journal::list(journal::Area::Sync, journal::fmt("sync repair %s (id host member lacking)", d.name).c_str(), items);
    return queued;
}

// A member: asks the authority for domain i's entries, under the domain's ask claim (taken when there is none).
void ask(State& s, size_t i, double t) {
    const Domain& d = kDomains[i];
    if (!lease::held(kAsk, d.id)) lease::take(kAsk, d.id, link::self());
    s.asked_at[i] = t;
    link::to_authority(wire::Type::StateAsk, wire::Writer(link::self()).u8(d.id).take());
}

// A member: domain i is equal again (or the session or the area changed): its claim ends, its pull and give-up are forgotten.
void settle(State& s, size_t i, const char* why) {
    if (const lease::Id id = lease::find(kAsk, kDomains[i].id)) lease::end(id, why);
    s.pull_due[i] = false;
    s.pull_why[i] = nullptr;
    s.gave_up[i] = {};
    s.pulled[i] = {};
}

void give_up_ask(uint64_t key, int, const char* why) {
    State& s = st();
    const Domain* d = domain_of(static_cast<uint8_t>(key));
    if (!d) return;
    const size_t i = index_of(d);
    s.gave_up[i] = s.last[i];
    const bool due = s.pull_due[i];
    s.pull_due[i] = false;
    journal::Rec(journal::Area::Sync, "digest")
        .note("%s", d->name)
        .in("host hash %08x, here %08x, %u digests in a row", s.last[i].host, s.last[i].here, s.differs[i])
        .out("asks given up (%s): none until a hash changes or an area entry%s", why, due ? "; its pull was not answered" : "")
        .warn();
}

// Writes a line for each domain whose own entries changed since the last one (every process).
void log_own(State& s, const Mine* m) {
    for (size_t i = 0; i < kCount; ++i) {
        if (!m[i].read || (s.logged[i] && s.logged_hash[i] == m[i].hash)) continue;
        s.logged[i] = true;
        s.logged_hash[i] = m[i].hash;
        journal::Rec(journal::Area::Sync, "digest").note("%s here", kDomains[i].name).out("%u set, hash %08x", m[i].count, m[i].hash);
    }
}

}  // namespace

uint32_t fnv(uint32_t h, const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

const char* describe(uint8_t id) {
    const Domain* d = domain_of(id);
    return d ? d->name : "none";
}

const char* mode_of(uint8_t id) {
    const Domain* d = domain_of(id);
    if (!d) return "none";
    return d->mode == Mode::Union ? "union" : d->mode == Mode::FromHost ? "from host" : d->mode == Mode::Pull ? "pull" : "watch";
}

bool own_extras(uint8_t id) {
    const Domain* d = domain_of(id);
    return d && d->mode == Mode::FromHost && st().own_now[index_of(d)];
}

// Not gated on in_game: that is play mode's "playing", false under every game menu, choice box and talk box, so the authority, whose
// player is in one most of the time, sent only in the gaps (alpha 6: 31..164 s apart for a 30 s period). Every domain is read from
// the save root, not from area data, so a look is safe on the game thread whenever the player is in the world. A member takes its
// keep only once the authority answered its pull: before that its save is what the load gave.
void tick(::Ctx*, bool) {
    State& s = st();
    s.trip_kept = false;   // this runs outside the trip window only (pkp_coop.cpp): it closed, at an entry or at its time limit
    if (!link::in_session() || !local_player()) return;
    const double t = qpc::seconds();
    if (t - s.sent_at < kDigestEvery) return;
    s.sent_at = t;
    const bool keep = entry::synced();
    Mine m[kCount];
    for (size_t i = 0; i < kCount; ++i) {
        const bool take = keep && kept(kDomains[i]);
        Entries e;
        m[i] = mine(kDomains[i], take ? &e : nullptr);
        if (take && m[i].read) s.keep[i] = std::move(e);
    }
    log_own(s, m);
    if (!link::is_authority() || link::member_count() == 0) return;
    wire::Writer w(link::self());
    uint8_t n = 0;
    for (size_t i = 0; i < kCount; ++i) n += m[i].read;
    w.u8(n);
    for (size_t i = 0; i < kCount; ++i)
        if (m[i].read) w.u8(kDomains[i].id).u32(m[i].hash).u16(m[i].count);
    link::to_members(wire::Type::StateDigest, w.take());
}

// A member: the authority's digest against this process's own entries.
void on_digest_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    const uint8_t n = r.u8();
    if (!r.ok()) return;
    const double t = qpc::seconds();
    if (!entry::synced()) {   // the state here is not the group's yet: a later digest compares
        if (!s.unsynced) {
            s.unsynced = true;
            s.unsynced_since = t;
            s.unsynced_skips = 0;
            journal::Rec(journal::Area::Sync, "digest").out("not compared: this process is not synced (its area entry's pull is not answered yet)");
        }
        ++s.unsynced_skips;
        return;
    }
    if (s.unsynced) {
        s.unsynced = false;
        journal::Rec(journal::Area::Sync, "digest").out("compared again: %u digests skipped in %.0f s not synced", s.unsynced_skips, t - s.unsynced_since);
    }
    const bool fresh = s.compared_epoch != entry::epoch();   // the first digest since the authority answered this entry's pull
    s.compared_epoch = entry::epoch();
    for (uint8_t k = 0; k < n && r.ok(); ++k) {
        const uint8_t id = r.u8();
        const uint32_t hash = r.u32();
        const uint16_t count = r.u16();
        const Domain* d = domain_of(id);
        if (!r.ok() || !d) continue;
        const size_t i = index_of(d);
        const Mine m = mine(*d);
        if (!m.read) continue;
        s.own_now[i] = s.own[i].set && s.own[i].host == hash && s.own[i].here == m.hash;
        s.last[i] = {true, hash, m.hash};
        if (m.hash == hash || s.own_now[i]) {
            if (s.differs[i] >= 2)
                journal::Rec(journal::Area::Sync, "digest").note("%s", d->name).in("host %u set, hash %08x", count, hash)
                    .out("here %u set, hash %08x", m.count, m.hash).expect("the host's").ok(true)
                    .note(s.own_now[i] ? "equal again but for this member's own entries" : "equal again");
            s.differs[i] = 0;
            settle(s, i, "equal again");
            continue;
        }
        if (s.differs[i] < 0xff) ++s.differs[i];
        if (s.differs[i] < (fresh ? 1 : 2)) continue;   // once can be a change on its way, except right after the pull
        if (s.differs[i] < 2) s.differs[i] = 2;
        journal::Rec rec(journal::Area::Sync, "digest");
        rec.note("%s", d->name).in("host %u set, hash %08x", count, hash).out("here %u set, hash %08x", m.count, m.hash)
            .expect("the host's").ok(false).note(fresh ? "first digest after the pull" : "%u digests in a row", s.differs[i]);
        flight::mismatch(d->id, d->name, hash, count, m.hash, m.count);
        if (s.gave_up[i].set && !s.gave_up[i].is(hash, m.hash)) s.gave_up[i] = {};   // a hash changed: asked again
        if (s.gave_up[i].set) {
            rec.note("asks given up for these hashes (until one changes or an area entry)");
            continue;
        }
        bool due_now = false;
        if (d->mode == Mode::Pull && s.differs[i] >= kPullAfter && !s.pull_due[i]) {
            if (s.pulled[i].is(hash, m.hash)) {
                rec.note("pulled once at these hashes: not again until one changes");
            } else {
                s.pull_due[i] = due_now = true;
                s.pull_why[i] = nullptr;
                rec.note("the host's entries are pulled from its next answer (%s)", d->part);
            }
        }
        if (d->mode == Mode::Watch && s.differs[i] == kPullAfter) rec.note("no part takes the host's value here: logged only");
        if (due_now || t - s.asked_at[i] >= kAskEvery) {
            ask(s, i, t);
            rec.note("asked the host for its entries");
        }
    }
}

// The authority: a member asks for one domain's entries.
void on_ask_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    const uint8_t id = r.u8();
    const Domain* d = domain_of(id);
    if (!r.ok() || !d) return;
    Entries e;
    if (!mine(*d, &e).read) return;
    const size_t n = std::min<size_t>(e.size(), 0xffff);
    wire::Writer w(link::self());
    w.u8(id).u16(static_cast<uint16_t>(n));
    for (size_t i = 0; i < n; ++i) w.u32(e[i].id).u32(e[i].value);
    journal::Rec(journal::Area::Sync, "digest ask").note("%s from n%d", d->name, from).out("sent %zu entries", n);
    link::to_node(from, wire::Type::StateFull, w.take());
}

// A member: the authority's entries. Every difference is written here and goes to the authority's log; a union domain takes the
// bits it lacks through its part, and the authority takes the bits only this member has.
void on_full_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    State& s = st();
    const uint8_t id = r.u8();
    const uint16_t n = r.u16();
    const Domain* d = domain_of(id);
    if (!r.ok() || !d) return;
    Entries host;
    host.reserve(n);
    for (uint16_t i = 0; i < n && r.ok(); ++i) {
        const uint32_t eid = r.u32();
        host.push_back({eid, r.u32()});
    }
    if (!r.ok()) return;
    if (!entry::synced()) {
        journal::Rec(journal::Area::Sync, "digest diff").note("%s", d->name).out("not compared: this process is not synced (an area entry)");
        return;
    }
    sort_ids(host);
    Entries here;
    if (!mine(*d, &here).read) return;
    struct Diff {
        uint32_t id, host, here;
    };
    std::vector<Diff> diffs;
    size_t own = 0;   // a host domain: entries that differ only by bits this member has (its own world's): not a difference
    const auto differ = [&](uint32_t eid, uint32_t hv, uint32_t mv) {
        if (d->mode == Mode::FromHost && !(hv & ~mv)) ++own;
        else diffs.push_back({eid, hv, mv});
    };
    size_t a = 0, b = 0;
    while (a < host.size() || b < here.size()) {
        if (b == here.size() || (a < host.size() && host[a].id < here[b].id)) {
            differ(host[a].id, host[a].value, 0);
            ++a;
        } else if (a == host.size() || here[b].id < host[a].id) {
            differ(here[b].id, 0, here[b].value);
            ++b;
        } else {
            if (host[a].value != here[b].value) differ(host[a].id, host[a].value, here[b].value);
            ++a;
            ++b;
        }
    }
    State::Own& mark = s.own[index_of(d)];
    mark = {};
    if (diffs.empty() && own) mark = {true, hash_of(host), hash_of(here)};   // the next digests with these two hashes are equal
    journal::Rec rec(journal::Area::Sync, "digest diff");
    rec.note("%s", d->name).in("host %zu set", host.size()).out("here %zu set", here.size()).expect("the same entries")
        .ok(diffs.empty()).note("%zu entries differ", diffs.size());
    if (own) rec.note("%zu more of this member's own (not the host's to take)", own);
    std::vector<std::string> items;
    for (size_t i = 0; i < diffs.size() && i < kDiffLines; ++i)
        items.push_back(journal::fmt("%u host=%u here=%u", diffs[i].id, diffs[i].host, diffs[i].here));
    if (!items.empty()) journal::list(journal::Area::Sync, journal::fmt("digest diff %s (id host here)", d->name).c_str(), items);
    if (kept(*d)) {
        const Entries lack = minus(host, here);
        if (!lack.empty()) repair(*d, lack, from, s.first_since_join ? "join" : "compare", &host, &here);
        s.first_since_join = false;
    }
    const size_t i = index_of(d);
    if (d->mode == Mode::Pull && s.pull_due[i]) {
        const char* why = s.pull_why[i];
        s.pull_due[i] = false;
        s.pull_why[i] = nullptr;
        s.pulled[i] = {true, hash_of(host), hash_of(here)};   // the digest's own hashes of these entries
        if (diffs.empty()) {
            journal::Rec(journal::Area::Sync, "digest").note("%s pull", d->name).out("nothing to pull: the host's entries equal these now");
        } else {
            const size_t took = d->pull(host);
            for (const Diff& x : diffs) account(*d, "pull", x.id, x.host, x.here, 1);
            NXLOG_I(kTag, "Co-op digest: %s differs %u times: pulled %zu entries (%s%s; handed to the %s, %zu taken)", d->name,
                    s.differs[i], diffs.size(), why ? "asked by " : "the authority is the truth", why ? why : "", d->part, took);
            journal::Rec(journal::Area::Sync, "digest")
                .note("%s differs %u times: pulled %zu entries", d->name, s.differs[i], diffs.size())
                .in("host %zu set, here %zu set, %s", host.size(), here.size(), why ? why : "digests")
                .out("handed to the %s: %zu taken", d->part, took)
                .ok(took != 0);
        }
    }
    const size_t m = std::min(diffs.size(), kReportMax);
    wire::Writer w(link::self());
    w.u8(id).u16(static_cast<uint16_t>(m));
    for (size_t i = 0; i < m; ++i) w.u32(diffs[i].id).u32(diffs[i].host).u32(diffs[i].here);
    link::to_authority(wire::Type::StateReport, w.take());
}

// The authority: a member's differences, in the host's log; of a union domain, the bits only the member has are taken here (a host
// domain's member reports only the entries it lacks).
void on_report_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    const uint8_t id = r.u8();
    const uint16_t n = r.u16();
    const Domain* d = domain_of(id);
    if (!r.ok() || !d || n > kReportMax) return;
    std::vector<std::string> items;
    Entries theirs, hosts, heres;
    for (uint16_t i = 0; i < n && r.ok(); ++i) {
        const uint32_t eid = r.u32(), host = r.u32(), here = r.u32();
        if (items.size() < kLogMax) items.push_back(journal::fmt("%u host=%u n%d=%u", eid, host, from, here));
        if (here & ~host) {
            theirs.push_back({eid, here & ~host});
            hosts.push_back({eid, host});
            heres.push_back({eid, here});
        }
    }
    if (!r.ok()) return;
    journal::Rec(journal::Area::Sync, "digest report").note("%s of n%d", d->name, from).out("%u entries differ (%zu listed)", n, items.size())
        .expect("none").ok(n == 0);
    if (!items.empty()) journal::list(journal::Area::Sync, journal::fmt("digest report %s n%d (id host member)", d->name, from).c_str(), items);
    if (d->mode != Mode::Union || theirs.empty()) return;
    if (!entry::synced()) {   // inside this process's own trip window the save is being reloaded: the next compare brings it again
        journal::Rec(journal::Area::Sync, "digest report").note("%s of n%d", d->name, from)
            .out("%zu entries only the member has not taken: this process is in its trip window", theirs.size());
        return;
    }
    sort_ids(theirs);
    repair(*d, theirs, from, "compare", &hosts, &heres);
}

void on_trip_filed() {
    State& s = st();
    if (!link::in_session() || s.trip_kept) return;   // a second filing in one window: the save may be reset by now
    s.trip_kept = true;
    for (size_t i = 0; i < kCount; ++i) {
        if (!kept(kDomains[i])) continue;
        Entries now;
        if (mine(kDomains[i], &now).read) s.keep[i] = merged(s.keep[i], now);   // the bits gained since the last look
    }
}

// #1213 (residents missing when a former visitor hosts): at each area entry, in a session or not, the residents' home records as
// this process holds them, so a tester log settles the cause. Own records (CMNDAT m_Home, kSaveHome) and the visitor copy
// (kSaveHomeMirror): homes (kind 1..3) per area. Roster (STGDAT flag, kAiStateRoster): charas in this world. For each rostered chara
// the verdict the population candidates' home test would give here (HOME-RE 2: roster flag, then the record's kind and its stage ==
// the current one), from the record the game reads (the copy on a visitor, else the own): "home here", "no home record", "home in
// another area"; the first few charas of the last two are named. Static reading only: the game's own spawn vetoes are not seen.
namespace {
void log_homes() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t g = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!r || !g) return;
    const size_t bytes = size_t{layout::kHomeCount} * layout::kHomeSize;
    if (!guest::ok(r + layout::kSaveHome, bytes) || !guest::ok(r + layout::kSaveHomeMirror, bytes) ||
        !guest::ok(r + layout::kAiState, size_t{layout::kHomeCount + 4} * layout::kAiStateSize))
        return;
    const bool visitor = guest::rd<uint8_t>(g + layout::kStateSession) & layout::kSessionVisitor;
    const uint8_t stage = guest::rd<uint8_t>(g + layout::kStateStage);
    auto census = [&](uint64_t at, unsigned* per, size_t* total) {
        for (uint32_t c = 0; c < layout::kHomeCount; ++c) {
            const uint8_t kind = guest::rd<uint8_t>(at + c * layout::kHomeSize + layout::kHomeKind);
            const uint8_t s = guest::rd<uint8_t>(at + c * layout::kHomeSize + layout::kHomeStage);
            if (kind < 1 || kind > 3) continue;
            ++*total;
            if (s < layout::kAreaStages) ++per[s];
        }
    };
    auto areas = [](const unsigned* per) {
        std::string out;
        for (size_t s = 0; s < layout::kAreaStages; ++s)
            if (per[s]) out += journal::fmt(" s%zu=%u", s, per[s]);
        return out.empty() ? std::string(" none") : out;
    };
    unsigned own_per[layout::kAreaStages] = {}, mir_per[layout::kAreaStages] = {};
    size_t own = 0, mir = 0;
    census(r + layout::kSaveHome, own_per, &own);
    census(r + layout::kSaveHomeMirror, mir_per, &mir);
    const uint64_t read_at = r + (visitor ? layout::kSaveHomeMirror : layout::kSaveHome);
    size_t roster = 0, here = 0, none = 0, elsewhere = 0, own_here = 0;
    std::string none_ids, else_ids;
    for (uint32_t c = 0; c < layout::kHomeCount; ++c) {
        if (!guest::rd<uint8_t>(r + layout::kAiState + uint64_t{c} * layout::kAiStateSize + layout::kAiStateRoster)) continue;
        ++roster;
        const uint64_t rec = read_at + c * layout::kHomeSize;
        const uint8_t kind = guest::rd<uint8_t>(rec + layout::kHomeKind), s = guest::rd<uint8_t>(rec + layout::kHomeStage);
        const uint64_t orec = r + layout::kSaveHome + c * layout::kHomeSize;
        const uint8_t okind = guest::rd<uint8_t>(orec + layout::kHomeKind);
        own_here += okind >= 1 && okind <= 3 && guest::rd<uint8_t>(orec + layout::kHomeStage) == stage;
        if (kind < 1 || kind > 3) {
            ++none;
            if (none <= 12) none_ids += journal::fmt(" c%u", c);
        } else if (s != stage) {
            ++elsewhere;
            if (elsewhere <= 12) else_ids += journal::fmt(" c%u(s%u)", c, s);
        } else {
            ++here;
        }
    }
    NXLOG_I(kTag, "Co-op homes (#1213): area %u entered as %s (%s); own home records: %zu homes, per area:%s; the visitor copy: %zu "
            "homes, per area:%s", stage, link::in_session() ? (link::acting_authority() ? "the authority" : "a member") : "solo",
            visitor ? "the game reads the visitor copy" : "the game reads the own records", own, areas(own_per).c_str(), mir,
            areas(mir_per).c_str());
    NXLOG_I(kTag, "Co-op homes (#1213): area %u: %zu charas on this world's roster; by the record the game reads: %zu home here, %zu "
            "no home record%s%s, %zu home in another area%s%s; by the own records: %zu home here", stage, roster, here, none,
            none ? ":" : "", none_ids.c_str(), elsewhere, elsewhere ? ":" : "", else_ids.c_str(), own_here);
}
}  // namespace

void on_area_entry() {
    State& s = st();
    log_homes();
    if (!link::in_session()) return;
    for (size_t i = 0; i < kCount; ++i)   // a new area's save: given-up asks and made pulls are re-armed
        if (s.gave_up[i].set || s.pulled[i].set) {
            s.gave_up[i] = {};
            s.pulled[i] = {};
        }
    for (size_t i = 0; i < kCount; ++i) {
        const Domain& d = kDomains[i];
        if (!kept(d) || s.keep[i].empty()) continue;
        Entries now;
        if (!mine(d, &now).read) continue;
        const Entries lost = minus(s.keep[i], now);
        if (lost.empty()) continue;
        const size_t queued = d.repair(lost, link::self());
        for (const Entry& e : lost) account(d, "reapply", e.id, value_of(s.keep[i], e.id), value_of(now, e.id), 2);
        journal::Rec(journal::Area::Sync, "sync reapply")
            .in("domain=%s lost=%zu after the load (epoch %u)", d.name, lost.size(), entry::epoch())
            .out("queued %zu", queued)
            .note("the save went back")
            .warn();
    }
}

void on_session_change() {
    State& s = st();
    s.sent_at = -1e9;
    s.differs.fill(0);
    s.asked_at.fill(-1e9);
    s.own.fill({});
    s.own_now.fill(false);
    for (Entries& k : s.keep) k.clear();   // another session's world: its bits are not this one's
    s.trip_kept = false;
    s.compared_epoch = 0;
    s.first_since_join = true;
    s.last.fill({});
    s.gave_up.fill({});
    s.pulled.fill({});
    s.pull_due.fill(false);
    s.pull_why.fill(nullptr);
    s.unsynced = false;   // the claims end with the session (lease)
}

bool request_pull(uint8_t id, const char* why) {
    State& s = st();
    const Domain* d = domain_of(id);
    if (!d || d->mode == Mode::Watch) return false;
    if (!link::in_session() || link::is_authority()) return true;
    const size_t i = index_of(d);
    journal::Rec rec(journal::Area::Sync, "digest");
    rec.note("%s", d->name).in("asked by %s", why);
    if (s.gave_up[i].set) {
        rec.out("not asked: its asks were given up for these hashes");
        return true;
    }
    bool due_now = false;
    if (d->mode == Mode::Pull && !s.pull_due[i] && !s.pulled[i].is(s.last[i].host, s.last[i].here)) {
        s.pull_due[i] = due_now = true;
        s.pull_why[i] = why;
    }
    const double t = qpc::seconds();
    if (due_now || t - s.asked_at[i] >= kAskEvery) {
        ask(s, i, t);
        rec.out("asked the host for its entries (%s)", d->mode == Mode::Pull ? "pulled from its answer" : "repaired from its answer");
    } else {
        rec.out("asked %.0f s ago: its answer %s", t - s.asked_at[i], s.pull_due[i] ? "is pulled" : "repairs it");
    }
    return true;
}

void reset() { st() = State{}; }

// Domains no co-op part owns (layout: kSaveArea*, kSaveGate*). Levels: stage -> the level the game reads here (0x58042c: Cloud
// Island's byte for its stage, the mirror on a visitor, else the own copy), so a member that does not show the host's level differs.
// Gates: gate id -> the byte the getter 0x5c0504 reads here (the visitor mirror on a visitor, else m_gateHistory), non-zero only.
// Trainer level: m_trainerLevel, the rank the gates ask for (own save; the group record carries the authority's).
// Story flags: m_storyCtrlFlag, the 20 bits contents condition 0x32 reads and contents action 0xbbd writes (own save; the group
// record carries the authority's).
// Homes: character index -> (kind << 8) | stage of the home record the game reads here (kSaveHome: the mirror on a visitor, which
// the game's own replication kind 0xb fills), kinds 1..3 only.
bool area_levels(Entries& out) {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t g = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!r || !g) return false;
    const bool visitor = guest::rd<uint8_t>(g + layout::kStateSession) & layout::kSessionVisitor;
    uint8_t lv[layout::kAreaStages];
    if (!guest::read(r + (visitor ? layout::kSaveAreaLevelMirror : layout::kSaveAreaLevel), lv, sizeof lv)) return false;
    lv[layout::kCloudStage] = guest::rd<uint8_t>(r + layout::kSaveCloudLevel);
    for (uint32_t s = 0; s < layout::kAreaStages; ++s)
        if (lv[s]) out.push_back({s, lv[s]});
    return true;
}

bool gates(Entries& out) {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t g = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!r || !g) return false;
    const bool visitor = guest::rd<uint8_t>(g + layout::kStateSession) & layout::kSessionVisitor;
    uint8_t b[layout::kGateHistoryBytes];
    if (!guest::read(r + (visitor ? layout::kSaveGateMirror : layout::kSaveGateHistory), b, sizeof b)) return false;
    for (uint32_t i = 0; i < sizeof b; ++i)
        if (b[i]) out.push_back({i, b[i]});
    return true;
}

bool trainer_level(Entries& out) {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (!r || !guest::ok(r + layout::kSaveTrainerLevel, 1)) return false;
    out.push_back({0, guest::rd<uint8_t>(r + layout::kSaveTrainerLevel)});
    return true;
}

bool story_flags(Entries& out) {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    uint8_t b[layout::kStoryFlagBytes];
    if (!r || !guest::read(r + layout::kSaveStoryFlags, b, sizeof b)) return false;
    for (uint32_t n = 1; n <= layout::kStoryFlagMax; ++n)
        if (b[n >> 3] >> (n & 7) & 1) out.push_back({n, 1});
    return true;
}

bool homes(Entries& out) {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t g = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!r || !g) return false;
    const bool visitor = guest::rd<uint8_t>(g + layout::kStateSession) & layout::kSessionVisitor;
    const uint64_t at = r + (visitor ? layout::kSaveHomeMirror : layout::kSaveHome);
    if (!guest::ok(at, layout::kHomeCount * layout::kHomeSize)) return false;
    for (uint32_t i = 0; i < layout::kHomeCount; ++i) {
        const uint8_t kind = guest::rd<uint8_t>(at + i * layout::kHomeSize + layout::kHomeKind);
        if (kind < 1 || kind > 3) continue;
        out.push_back({i, static_cast<uint32_t>(kind) << 8 | guest::rd<uint8_t>(at + i * layout::kHomeSize + layout::kHomeStage)});
    }
    return true;
}

}  // namespace nxrt::games::pkp::coop::digest

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's party identity (pkp_coop_internal.h): the one answer to "is this world stamp mine" in a session, and
// the hooks behind the rows of pkp_coop_party_self_table.inc (the rule for a row is at the top of that table).
//
// A stamp is a 16-byte user id the game wrote into the world (a creature's parents, a job's user, a ring entry). The game compares it
// with this process's own user id (save root + 0x13d3a89, which has no accessor: about 80 functions read it inline), so a stamp
// written by a teammate, or by the host for the group's town, was never "mine" on any other process. In a session a stamp is the
// party's when it is a session player's user id: this process's own, or one of the session's member table (save root + 0x14c2a48
// + i * 0xb8 + 0x11, 4 entries, filled by the game's join for every member, the host included (L: logged at each change)).
// The own id itself is never changed, and nothing here writes to the world: a SELF row only makes the game's own compare read
// "equal", a FN row only answers the function.
//
// A SELF row's midhook sits on the compare (`cmp` / first `eor`): when the stamp and the id it is compared with are both session
// players' ids, the stamp is written over the id's registers. A SELF_GROUP row first replaces the stamp, on a member outside
// Cloud Island, with the group's record of the same character (the member's copy of the host's). A FN row's entry hook (0x332c80)
// asks the function itself once per session player's id for its Party callers (the hook lets those calls through), so the game's
// own record select and ring walk stay the game's.
// Every answer the party layer changes, or would change at an Unknown caller, is one line per (row, stamp) when its verdict changes,
// at most kLinesPerKey per key and session; the party ids are one line each time they change.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "core/pkp_site_check.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <mutex>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::party {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kNullUser = 0x3566a38;   // main + : the 16-byte null user id (0x285100 compares parents with it)
constexpr uint64_t kParents = 0x8;          // friend record + : the parents user id (16 bytes)
constexpr uint32_t kCharaOfData = 4;        // a friend record's index is the data id + this (0x3b7948, 0x613d8c)
constexpr uint32_t kDataIds = 0x3ff;        // a data id is 1..this

enum class Kind : uint8_t { Compare, Group, Fn };
enum class Caller : uint8_t { Party, Talk, Unknown };

struct Row {
    uint64_t site;
    Kind kind;
    uint8_t stamp_lo = 0, stamp_hi = 0, own_lo = 0, own_hi = 0;   // Compare / Group: the registers; Fn: own_lo the &id register
    uint8_t row_reg = 0;    // Group: the register holding the request row
    uint16_t data_off = 0;  // Group: + this, the u16 data id
    const char* tag;
};

constexpr Row kListed[] = {
#define PKP_PARTY_SELF(site, slo, shi, olo, ohi, word, tag, what) {site, Kind::Compare, slo, shi, olo, ohi, 0, 0, tag},
#define PKP_PARTY_SELF_GROUP(site, slo, shi, olo, ohi, row_reg, data_off, word, tag, what) \
    {site, Kind::Group, slo, shi, olo, ohi, row_reg, data_off, tag},
#define PKP_PARTY_SELF_FN(entry, id_reg, word, tag, what) {entry, Kind::Fn, 0, 0, id_reg, 0, 0, 0, tag},
#define PKP_PARTY_SELF_CALL(site, cls, what)
#include "core/pkp_coop_party_self_table.inc"
#undef PKP_PARTY_SELF_CALL
#undef PKP_PARTY_SELF_FN
#undef PKP_PARTY_SELF_GROUP
#undef PKP_PARTY_SELF
    {~0ull, Kind::Compare, 0, 0, 0, 0, 0, 0, nullptr},
};
constexpr size_t kRowCount = std::size(kListed) - 1;

struct CallerRow {
    uint64_t from;   // main offset of the return address (the `bl` + 4)
    Caller cls;
    const char* what;
};
constexpr CallerRow kCallersListed[] = {
#define PKP_PARTY_SELF(site, slo, shi, olo, ohi, word, tag, what)
#define PKP_PARTY_SELF_GROUP(site, slo, shi, olo, ohi, row_reg, data_off, word, tag, what)
#define PKP_PARTY_SELF_FN(entry, id_reg, word, tag, what)
#define PKP_PARTY_SELF_CALL(site, cls, what) {(site) + 4, Caller::cls, what},
#include "core/pkp_coop_party_self_table.inc"
#undef PKP_PARTY_SELF_CALL
#undef PKP_PARTY_SELF_FN
#undef PKP_PARTY_SELF_GROUP
#undef PKP_PARTY_SELF
};
constexpr size_t kCallerCount = std::size(kCallersListed);

template <class T, size_t N, class Key>
constexpr std::array<T, N> sorted(const T (&in)[N], Key key) {
    std::array<T, N> a{};
    for (size_t i = 0; i < N; ++i) {
        size_t j = i;
        for (; j > 0 && key(a[j - 1]) > key(in[i]); --j) a[j] = a[j - 1];
        a[j] = in[i];
    }
    return a;
}
constexpr auto kRows = sorted(kListed, [](const Row& r) { return r.site; });
constexpr auto kCallers = sorted(kCallersListed, [](const CallerRow& r) { return r.from; });

constexpr bool rows_ok() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        if (r.site == kRows[i + 1].site || r.site % 4 != 0 || r.site < 4) return false;
        if (r.kind != Kind::Fn && (r.stamp_lo > 30 || r.stamp_hi > 30 || r.own_lo > 30 || r.own_hi > 30)) return false;
        if (r.kind == Kind::Group && r.row_reg > 30) return false;
    }
    for (size_t i = 0; i + 1 < kCallerCount; ++i)
        if (kCallers[i].from >= kCallers[i + 1].from) return false;
    return true;
}
static_assert(rows_ok(), "pkp_coop_party_self_table.inc: a site listed twice, or a register out of range");
static_assert(kCallerCount == 12, "pkp_coop_party_self_table.inc: 0x332c80 has 12 call sites");

// The FN row's function (the one FN row today: the callers table is its).
constexpr uint64_t fn_entry() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (kListed[i].kind == Kind::Fn) return kListed[i].site;
    return 0;
}
constexpr uint64_t kFn = fn_entry();
static_assert(kFn != 0, "pkp_coop_party_self_table.inc: the FN row");

struct Id {
    uint64_t lo = 0, hi = 0;
    bool operator==(const Id&) const = default;
};
constexpr size_t kIds = 1 + layout::kMemberCount;   // this process's own, then the member table

constexpr size_t kKeysMost = 128;       // (row, stamp) keys a session tracks for the answer lines
constexpr uint32_t kLinesPerKey = 16;   // answer lines one key writes at most a session (a compare that flips every frame)
constexpr uint32_t kUnknownLines = 8;   // lines an Unknown caller writes at most a session; past them it is not asked again
constexpr refuse::Reason kUnknownCaller{"party.self_caller", journal::Area::Sync, 0.0};

struct Key {
    uint64_t key = 0;
    uint8_t verdict = 0;
    uint32_t lines = 0, repeats = 0;
};

struct State {
    std::mutex lock;   // guards everything below but the atomics
    Key keys[kKeysMost] = {};
    size_t key_count = 0;
    uint64_t dropped = 0;                      // answers no key had room for (logged at the session's end)
    uint32_t unknown_lines[kCallerCount] = {};
    uint64_t unknown_seen[8] = {};             // return addresses in no row, this session
    size_t unknown_seen_count = 0;
    Id logged_ids[kIds] = {};                  // the party ids last logged (game thread, tick)
    bool was_open = false;
    std::atomic<bool> callers_checked{false};
};
State& st() {
    static State s;
    return s;
}

thread_local bool t_passing = false;   // the FN row's own calls of the function: the entry hook lets them through

Id read_id(uint64_t at) {
    Id id;
    if (!guest::ok(at, 16)) return id;
    id.lo = guest::rd<uint64_t>(at);
    id.hi = guest::rd<uint64_t>(at + 8);
    return id;
}

bool null_id(const Id& id) {
    if (!id.lo && !id.hi) return true;
    return id == read_id(base() + kNullUser);
}

// The session players' ids: [0] this process's own, [1 + i] member table entry i (null ids stay null).
void party_ids(Id (&out)[kIds]) {
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    for (Id& id : out) id = Id{};
    if (!root) return;
    out[0] = read_id(root + layout::kOwnUserId);
    for (uint32_t m = 0; m < layout::kMemberCount; ++m)
        out[1 + m] = read_id(root + layout::kMemberTable + m * layout::kMemberSize + layout::kMemberUserId);
}

// Which party id `id` is: 0 own, 1 + i member table entry i, -1 none (or a null id).
int whose(const Id& id) {
    if (null_id(id)) return -1;
    Id ids[kIds];
    party_ids(ids);
    for (size_t i = 0; i < kIds; ++i)
        if (!null_id(ids[i]) && ids[i] == id) return static_cast<int>(i);
    return -1;
}

void whose_text(int w, char* out, size_t n) {
    if (w < 0) std::snprintf(out, n, "no session player");
    else if (w == 0) std::snprintf(out, n, "this player");
    else std::snprintf(out, n, "member table %d", w - 1);
}

uint32_t short_id(const Id& id) { return static_cast<uint32_t>(id.lo); }

const Row* find(uint64_t site) {
    const Row* end = kRows.data() + kRowCount;
    const Row* r = std::lower_bound(kRows.data(), end, site, [](const Row& row, uint64_t a) { return row.site < a; });
    return r != end && r->site == site ? r : nullptr;
}

const CallerRow* find_caller(uint64_t from) {
    const CallerRow* end = kCallers.data() + kCallerCount;
    const CallerRow* r = std::lower_bound(kCallers.data(), end, from, [](const CallerRow& row, uint64_t a) { return row.from < a; });
    return r != end && r->from == from ? r : nullptr;
}

// An answer line is due for (row, stamp, caller): its verdict differs from the last one logged, or it is the key's first.
bool line_due(const Row& r, uint64_t caller, const Id& stamp, uint8_t verdict, uint32_t* repeats) {
    uint64_t k = (static_cast<uint64_t>(&r - kRows.data()) << 56) ^ (caller << 24) ^ ((stamp.lo ^ stamp.hi) * 0x9e3779b97f4a7c15ull);
    k = k ? k : 1;
    State& s = st();
    std::lock_guard<std::mutex> lock(s.lock);
    Key* e = std::find_if(s.keys, s.keys + s.key_count, [&](const Key& x) { return x.key == k; });
    if (e == s.keys + s.key_count) {
        if (s.key_count == kKeysMost) {
            ++s.dropped;
            return false;
        }
        *e = Key{k, verdict, 0, 0};
        ++s.key_count;
    } else if (e->verdict == verdict || e->lines >= kLinesPerKey) {
        ++e->repeats;
        return false;
    }
    *repeats = e->repeats;
    e->verdict = verdict;
    e->repeats = 0;
    ++e->lines;
    return true;
}

void check_callers() {
    State& s = st();
    bool want = false;
    if (!s.callers_checked.compare_exchange_strong(want, true, std::memory_order_acq_rel)) return;
    size_t bad = 0;
    for (const CallerRow& c : kCallers) {
        uint32_t w = 0;
        const uint64_t at = c.from - 4;
        if (guest::read(base() + at, w) && is_bl_to(w, at, kFn)) continue;
        NXLOG_W(kTag, "Co-op party id: caller row main+0x%llx (%s) is %08x there, not bl main+0x%llx: kept as the game's answer",
                static_cast<unsigned long long>(at), c.what, w, static_cast<unsigned long long>(kFn));
        ++bad;
    }
    NXLOG_I(kTag, "Co-op party id: caller table of main+0x%llx checked against the image: %zu rows, %zu not as listed",
            static_cast<unsigned long long>(kFn), kCallerCount, bad);
}

void unknown_caller(uint64_t from) {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.lock);
        if (std::find(s.unknown_seen, s.unknown_seen + s.unknown_seen_count, from) != s.unknown_seen + s.unknown_seen_count) return;
        if (s.unknown_seen_count == std::size(s.unknown_seen)) return;
        s.unknown_seen[s.unknown_seen_count++] = from;
    }
    refuse::say(kUnknownCaller, -1, "main+0x%llx called from main+0x%llx, which is in no caller row: the game's answer",
                static_cast<unsigned long long>(kFn), static_cast<unsigned long long>(from));
}

// The function's own answer for (comp, id), through the game (the entry hook lets the call through).
bool ask_fn(::Ctx* c, uint64_t comp, const Id& id) {
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint64_t>(sp + 0x10, id.lo);
    guest::wr<uint64_t>(sp + 0x18, id.hi);
    t_passing = true;
    const bool yes = guest::call(c, base() + kFn, comp, sp + 0x10, 0, 0, 0, sp) & 1;
    t_passing = false;
    return yes;
}

// The stamp of a Group row: on a member outside Cloud Island, the group's record of the row's character (the copy of the host's);
// else the registers' stamp. *from_group: the group's record was read.
Id group_stamp(::Ctx* c, const Row& r, Id regs, uint32_t* data, bool* from_group) {
    *from_group = false;
    *data = 0;
    if (!quests::member_rules() || (guest::call(c, base() + layout::kCloudIsland, 0) & 1)) return regs;
    const uint64_t row = c->x[r.row_reg];
    if (!guest::ok(row + r.data_off, 2)) return regs;
    *data = guest::rd<uint16_t>(row + r.data_off);
    if (*data - 1 >= kDataIds) return regs;
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint32_t chara = *data + kCharaOfData;
    if (!root || chara >= layout::kFriendCount) return regs;
    const uint64_t at = root + layout::kFriendHostCopy + static_cast<uint64_t>(chara) * layout::kFriendSize + kParents;
    if (!guest::ok(at, 16)) return regs;
    *from_group = true;
    return read_id(at);
}

}  // namespace

bool is_self(uint64_t lo, uint64_t hi) {
    if (!link::in_session()) return false;
    return whose(Id{lo, hi}) >= 0;
}

int on_self(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || r->kind == Kind::Fn) return 0;
    const Id regs{c->x[r->stamp_lo], c->x[r->stamp_hi]};
    const Id own{c->x[r->own_lo], c->x[r->own_hi]};
    uint32_t data = 0;
    bool from_group = false;
    const Id stamp = r->kind == Kind::Group ? group_stamp(c, *r, regs, &data, &from_group) : regs;
    if (stamp == own) return 0;   // the game's own compare already holds
    const int ws = whose(stamp), wo = whose(own);
    const bool party = ws >= 0 && wo >= 0;
    if (party) {
        c->x[r->own_lo] = stamp.lo;
        c->x[r->own_hi] = stamp.hi;
    }
    uint32_t repeats = 0;
    if (!line_due(*r, 0, stamp, party ? 1 : 0, &repeats)) return 0;
    char s_who[24], o_who[24], group[96] = "";
    whose_text(ws, s_who, sizeof s_who);
    whose_text(wo, o_who, sizeof o_who);
    if (r->kind == Kind::Group)
        std::snprintf(group, sizeof group, "; stamp from %s (data id %u, the registers' %08x)",
                      from_group ? "the group's record" : "the registers", data, short_id(regs));
    NXLOG_I(kTag, "Co-op party id: %s at main+0x%llx (%s): stamp %08x (%s) vs %08x (%s): %s%s (%u compares since the last line)", r->tag,
            static_cast<unsigned long long>(r->site), link::is_authority() ? "authority" : "member", short_id(stamp), s_who,
            short_id(own), o_who, party ? "the party's, reads equal" : "not a session player's stamp, the game's answer", group,
            repeats);
    return 0;
}

int on_self_fn(::Ctx* c, uint64_t site) {
    if (t_passing || !link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || r->kind != Kind::Fn) return 0;
    check_callers();
    const uint64_t from = c->x[30] - base();
    const CallerRow* caller = find_caller(from);
    if (!caller) {
        unknown_caller(from);
        return 0;
    }
    if (caller->cls == Caller::Talk) return 0;
    const size_t ci = static_cast<size_t>(caller - kCallers.data());
    State& s = st();
    if (caller->cls == Caller::Unknown) {
        std::lock_guard<std::mutex> lock(s.lock);
        if (s.unknown_lines[ci] >= kUnknownLines) return 0;   // its lines are spent: the game runs, not asked again
    }
    const uint64_t comp = c->x[0];
    const Id asked = read_id(c->x[r->own_lo]);
    const int wa = whose(asked);
    if (wa < 0) return 0;   // not a session player's id: the game's answer
    const bool game = ask_fn(c, comp, asked);
    bool party = game;
    int by = wa;
    if (!game) {
        Id ids[kIds];
        party_ids(ids);
        for (size_t i = 0; i < kIds && !party; ++i) {
            if (null_id(ids[i]) || ids[i] == asked) continue;
            if (ask_fn(c, comp, ids[i])) {
                party = true;
                by = static_cast<int>(i);
            }
        }
    }
    const bool answer = caller->cls == Caller::Party ? party : game;
    c->x[0] = answer ? 1 : 0;
    if (party == game) return 1;   // the function's whole job is done; nothing differs
    uint32_t repeats = 0;
    if (line_due(*r, from, asked, 1, &repeats)) {
        if (caller->cls == Caller::Unknown) {
            std::lock_guard<std::mutex> lock(s.lock);
            ++s.unknown_lines[ci];
        }
        char a_who[24], b_who[24];
        whose_text(wa, a_who, sizeof a_who);
        whose_text(by, b_who, sizeof b_who);
        const uint16_t data = guest::ok(comp + 0xc, 2) ? guest::rd<uint16_t>(comp + 0xc) : 0;
        NXLOG_I(kTag, "Co-op party id: %s at main+0x%llx from main+0x%llx (%s, %s): record %u, id %08x (%s): game false, true for %s's "
                "id: %s (%u calls since the last line)", r->tag, static_cast<unsigned long long>(r->site), static_cast<unsigned long long>(from),
                caller->what, link::is_authority() ? "authority" : "member", data, short_id(asked), a_who, b_who,
                caller->cls == Caller::Party ? "answers true (the party's)" : "kept false (census UNKNOWN: the party would answer true)",
                repeats);
    }
    return 1;   // the function's whole job is done
}

void self_tick() {
    State& s = st();
    const bool open = link::in_session();
    if (open) {
        Id ids[kIds];
        party_ids(ids);
        if (!std::equal(std::begin(ids), std::end(ids), std::begin(s.logged_ids))) {
            std::copy(std::begin(ids), std::end(ids), std::begin(s.logged_ids));
            char line[256];
            size_t at = 0;
            for (size_t i = 0; i < kIds && at < sizeof line; ++i)
                at += static_cast<size_t>(std::snprintf(line + at, sizeof line - at, "%s%s=%016llx%016llx", i ? ", " : "",
                                                        i ? "member" : "own", static_cast<unsigned long long>(ids[i].lo),
                                                        static_cast<unsigned long long>(ids[i].hi)));
            NXLOG_I(kTag, "Co-op party id: the party ids are now [%s] (members in table order 0..3; a stamp of any of them is the party's)",
                    line);
        }
    }
    if (s.was_open && !open) {
        std::lock_guard<std::mutex> lock(s.lock);
        uint64_t repeats = 0;
        for (size_t i = 0; i < s.key_count; ++i) repeats += s.keys[i].repeats;
        NXLOG_I(kTag, "Co-op party id: session closed: %zu answer keys, %llu answers not logged (unchanged or past the cap), %llu with no room",
                s.key_count, static_cast<unsigned long long>(repeats), static_cast<unsigned long long>(s.dropped));
        s.key_count = 0;
        s.dropped = 0;
        s.unknown_seen_count = 0;
        std::fill(std::begin(s.unknown_lines), std::end(s.unknown_lines), 0u);
        std::fill(std::begin(s.logged_ids), std::end(s.logged_ids), Id{});
    }
    s.was_open = open;
}

void self_reset() {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.lock);
    s.key_count = 0;
    s.dropped = 0;
    s.unknown_seen_count = 0;
    std::fill(std::begin(s.unknown_lines), std::end(s.unknown_lines), 0u);
    std::fill(std::begin(s.logged_ids), std::end(s.logged_ids), Id{});
    s.was_open = false;
    s.callers_checked.store(false, std::memory_order_relaxed);
}

}  // namespace nxrt::games::pkp::coop::party

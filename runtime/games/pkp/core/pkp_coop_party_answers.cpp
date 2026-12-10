// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's party answers (pkp_coop_internal.h): the hooks behind the rows of pkp_coop_party_table.inc. The rule
// for what gets a row is at the top of that table; the facts are pkp_coop_party.cpp.
//
// A fact row replaces a leaf handler of a condition evaluator. The contents evaluator 0x12483c calls a leaf with x0 = the
// condition's u32 words {kind, negate, arguments...} and x8 = the u32 result; it applies the negate word itself after the leaf
// returns. So the leaf answers "some player has it", and a script's negated use reads "no player has it" with no work here.
// A leaf runs on every process for its own records, so in a session each process gives the same answer; the contents triggers
// about where the players are (pkp_coop_party_table.inc) answer for the party on the authority only. A member keeps the game's own
// answer: its own records run for its own player (the record claims, pkp_coop_claims.h), and a record the authority's party answer
// matched for a member waits there for that member's own claim (actor Why::Check) before it runs on the authority.
// An off row is a midhook after one `bl`: x0 holds the callee's answer and nothing has read it yet; the hook writes the answer that
// does not refuse. A count row is a midhook after the `bl` that counted an item in this player's bag: x0 holds that count, the
// item is on the handler's stack and the wanted number and the compare are in registers. The hook leaves x0, or writes the count
// of another player (pkp_coop_party_bags.cpp) that the game's own compare then reads:
//   at least / more than n, at most / fewer than n   the largest count any one player holds. Counts are never added up across
//                                                    bags: nothing could take a pooled amount from one bag. "At most" and "fewer"
//                                                    are the absence tests: they pass only when they pass for every player
//   exactly n                                        this player's own when it is n, else a teammate's that is n
// A predicate row is an entry hook on a function many places call: on a member the fact answers it (x0 = 1, the function does
// not run), except for the callers the Own rows of pkp_coop_party_callers.inc name, which keep the game's own answer.
// A leader row is a midhook at a compare of a creature's leader id with this player's id: when the leader is a player of the
// session, this player's id in its register becomes the leader's, so the compare holds.
// A where row is a midhook after the `bl 0x117838` that wrote this player's cell to the stack, with the box's bounds still in
// registers: on the authority, when this player's cell is outside the box and a teammate's is inside, the teammate's is written
// over it and the game's own compare reads it. The near row answers the near predicate (0x1106f0) whole for its two condition
// callers on the authority, the same way.
// The instruction before each off, count or where row is checked the first time the row is reached (`bl` to its callee); a row
// that fails is left off for the run and logged once. The first changed answer of each row in a session is logged (tag + site);
// a where-the-players-are trigger also writes one journal line (Sync "party trigger") per row and box (or creature, or condition)
// per session, the first time a teammate meets it on the authority.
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

enum class Fact : uint8_t { Follows, FollowerAbility, Owns, PlacedNear, OwnerArea, None };

// The contents triggers about where the players are (pkp_coop_party_table.inc, "where the players are"): the authority answers for
// any session player; a member keeps the game's own answer.
constexpr bool is_trigger(Fact f) { return f == Fact::PlacedNear || f == Fact::OwnerArea; }

// The callers of the two predicates, as closed tables (pkp_coop_party_callers.inc, the full rule there): every call site of 0x1106f0
// (3) and 0x284ef4 (47) in the game, each with the answer it gets. A call from a return address in neither table is the one
// `refuse` line party.caller (once per address and session) and the default answer: the party's for 0x284ef4 on a member, this
// player's own for 0x1106f0. The tables are checked against the image the first time a session is open (check_callers).
enum class Caller : uint8_t { Party, Own, NR };
enum class Shape : uint8_t { NearBl, OwnsBl, Via };   // the `bl` to 0x1106f0 / 0x284ef4 at from - 4, or a bl / blr to a tail-calling function

struct CallerRow {
    uint64_t from;   // main offset of the return address the hook sees in x30
    Caller cls;
    Shape shape;
    const char* what;
};

constexpr CallerRow kNearListed[] = {
#define PKP_NEAR_CALL(site, cls, what) {(site) + 4, Caller::cls, Shape::NearBl, what},
#define PKP_OWNS_CALL(site, cls, what)
#define PKP_OWNS_VIA(from, cls, what)
#define PKP_OWNS_TAIL(site)
#include "core/pkp_coop_party_callers.inc"
#undef PKP_NEAR_CALL
#undef PKP_OWNS_CALL
#undef PKP_OWNS_VIA
#undef PKP_OWNS_TAIL
};
constexpr CallerRow kOwnsListed[] = {
#define PKP_NEAR_CALL(site, cls, what)
#define PKP_OWNS_CALL(site, cls, what) {(site) + 4, Caller::cls, Shape::OwnsBl, what},
#define PKP_OWNS_VIA(from, cls, what) {from, Caller::cls, Shape::Via, what},
#define PKP_OWNS_TAIL(site)
#include "core/pkp_coop_party_callers.inc"
#undef PKP_NEAR_CALL
#undef PKP_OWNS_CALL
#undef PKP_OWNS_VIA
#undef PKP_OWNS_TAIL
};
constexpr uint64_t kOwnsTails[] = {   // the `b 0x284ef4` tail calls: checked, never a key (x30 is their function's caller)
#define PKP_NEAR_CALL(site, cls, what)
#define PKP_OWNS_CALL(site, cls, what)
#define PKP_OWNS_VIA(from, cls, what)
#define PKP_OWNS_TAIL(site) site,
#include "core/pkp_coop_party_callers.inc"
#undef PKP_NEAR_CALL
#undef PKP_OWNS_CALL
#undef PKP_OWNS_VIA
#undef PKP_OWNS_TAIL
};

template <size_t N>
constexpr std::array<CallerRow, N> sort_callers(const CallerRow (&in)[N]) {
    std::array<CallerRow, N> a{};
    for (size_t i = 0; i < N; ++i) {
        size_t j = i;
        for (; j > 0 && a[j - 1].from > in[i].from; --j) a[j] = a[j - 1];
        a[j] = in[i];
    }
    return a;
}
constexpr auto kNear = sort_callers(kNearListed);
constexpr auto kOwns = sort_callers(kOwnsListed);

template <size_t N>
constexpr bool callers_ok(const std::array<CallerRow, N>& t, size_t bl, size_t via) {
    size_t nbl = 0, nvia = 0;
    for (size_t i = 0; i < N; ++i) {
        if (i + 1 < N && t[i].from >= t[i + 1].from) return false;   // a return address listed twice
        if (t[i].from % 4 != 0 || t[i].from < 4) return false;
        (t[i].shape == Shape::Via ? nvia : nbl)++;
    }
    return nbl == bl && nvia == via;
}
static_assert(callers_ok(kNear, 3, 0), "pkp_coop_party_callers.inc: 0x1106f0 has 3 call sites");
static_assert(callers_ok(kOwns, 43, 7) && std::size(kOwnsTails) == 4,
              "pkp_coop_party_callers.inc: 0x284ef4 has 43 bl sites, 4 b tails (their 7 callers listed by return address)");

constexpr uint8_t kAnyKind = 0xff;   // a count row's kind register: none, the row answers whatever reached the site
constexpr uint8_t kAtLeast = 0xff;   // a count row's compare register: none, the site compares "at least n"

struct Row {
    uint64_t site;     // main offset of the hooked instruction
    Fact fact;         // a fact row's fact; None: an off or a count row
    uint64_t callee;   // an off or count row's callee (main offset)
    uint64_t answer;   // an off row's answer
    const char* tag;
    bool count = false;    // a count row
    uint8_t item_sp = 0;   // sp + : the u32 whose low 13 bits are the item id
    uint8_t n_reg = 0;     // the register holding the wanted number
    uint8_t op_reg = 0;    // the register holding the compare (0 more than, 1 at least, 2 exactly, 3 at most, 4 fewer), or kAtLeast
    uint8_t kind_reg = kAnyKind;   // a count row for some kinds only: the register holding the kind (0..63), or kAnyKind
    uint64_t kinds = 0;            // and a bit per kind the row answers
    bool leader = false;           // a leader row: n_reg holds the creature's leader id, op_reg this player's
    bool where = false;            // a where row: item_sp is the cell's stack offset, box the registers of min x, y, z, max x, y, z
    uint8_t box[6] = {};
    bool near = false;             // the near row
    bool cat_pre = false;          // a count-by-category row's first hook: the midhook on the `bl` itself (x2 = the category)
    bool cat = false;              // its second: the count row after the `bl` (the category the first one kept)
};

// The rows as the table lists them, then one sentinel past every address.
constexpr Row kListed[] = {
#define PKP_PARTY_FACT(entry, fact, word, tag, what) {entry, Fact::fact, 0, 0, tag},
#define PKP_PARTY_PRED(entry, fact, word, tag, what) {entry, Fact::fact, 0, 0, tag},
#define PKP_PARTY_NEAR(entry, word, tag, what) \
    {entry, Fact::None, 0, 0, tag, false, 0, 0, 0, kAnyKind, 0, false, false, {}, true},
#define PKP_PARTY_OFF(ret, callee, answer, word, tag, what) {ret, Fact::None, callee, answer, tag},
#define PKP_PARTY_COUNT(ret, callee, item_sp, n_reg, op_reg, word, tag, what) {ret, Fact::None, callee, 0, tag, true, item_sp, n_reg, op_reg},
#define PKP_PARTY_COUNT_OF(ret, callee, item_sp, kind_reg, kinds, word, tag, what) \
    {ret, Fact::None, callee, 0, tag, true, item_sp, 0, kAtLeast, kind_reg, kinds},
#define PKP_PARTY_COUNT_CAT(pre, ret, callee, n_reg, op_reg, word_pre, word_ret, tag, what) \
    {pre, Fact::None, callee, 0, tag, false, 0, 0, 0, kAnyKind, 0, false, false, {}, false, true, false}, \
    {ret, Fact::None, callee, 0, tag, true, 0, n_reg, op_reg, kAnyKind, 0, false, false, {}, false, false, true},
#define PKP_PARTY_LEADER(site, leader_reg, mine_reg, word, tag, what) \
    {site, Fact::None, 0, 0, tag, false, 0, leader_reg, mine_reg, kAnyKind, 0, true},
#define PKP_PARTY_WHERE(ret, callee, cell_sp, x0, y0, z0, x1, y1, z1, word, tag, what) \
    {ret, Fact::None, callee, 0, tag, false, cell_sp, 0, 0, kAnyKind, 0, false, true, {x0, y0, z0, x1, y1, z1}},
#include "core/pkp_coop_party_table.inc"
#undef PKP_PARTY_WHERE
#undef PKP_PARTY_LEADER
#undef PKP_PARTY_COUNT_CAT
#undef PKP_PARTY_COUNT_OF
#undef PKP_PARTY_COUNT
#undef PKP_PARTY_OFF
#undef PKP_PARTY_NEAR
#undef PKP_PARTY_PRED
#undef PKP_PARTY_FACT
    {~0ull, Fact::None, 0, 0, nullptr},
};
constexpr size_t kRowCount = sizeof kListed / sizeof kListed[0] - 1;

constexpr std::array<Row, kRowCount + 1> sorted_rows() {
    std::array<Row, kRowCount + 1> a{};
    for (size_t i = 0; i <= kRowCount; ++i) {
        size_t j = i;
        for (; j > 0 && a[j - 1].site > kListed[i].site; --j) a[j] = a[j - 1];
        a[j] = kListed[i];
    }
    return a;
}
constexpr std::array<Row, kRowCount + 1> kRows = sorted_rows();

constexpr bool unique() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (kRows[i].site == kRows[i + 1].site) return false;
    return true;
}
static_assert(unique(), "pkp_coop_party_table.inc: a site is listed twice");
constexpr bool well_formed() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        if (r.site % 4 != 0 || r.site < 4) return false;
        if (r.fact == Fact::None && !r.leader && !r.near && (r.callee % 4 != 0 || r.callee == 0)) return false;
        if (r.count && (r.n_reg > 30 || (r.op_reg > 30 && r.op_reg != kAtLeast))) return false;
        if (r.leader && (r.n_reg > 30 || r.op_reg > 30 || r.n_reg == r.op_reg)) return false;
        for (const uint8_t reg : r.box)
            if (r.where && reg > 30) return false;
    }
    return true;
}
static_assert(well_formed(), "pkp_coop_party_table.inc: a site or a callee is not an instruction address");

enum : uint8_t { kUnchecked = 0, kGood = 1, kBad = 2 };

constexpr size_t kUnknownMost = 32;     // unknown callers a session lists at most
constexpr size_t kTriggersMost = 256;   // trigger lines a session writes at most (the 0xbb8 row alone covers about 100 boxes)
constexpr size_t kAnswersMost = 64;     // follower and near answers a session tracks (row and argument), for the answer lines
constexpr uint32_t kAnswerLinesMost = 64;   // answer lines one key writes at most a session (an answer that flips every frame)

// The last answer logged for one key (trigger_key of the row and its argument): a line is written when it changes. Conditions are
// evaluated every frame, so an unchanged answer is only counted.
struct Answer {
    uint64_t key = 0;
    uint64_t value = 0;
    uint32_t lines = 0;     // lines written for this key
    uint32_t repeats = 0;   // evaluations since the last line (same answer, or past kAnswerLinesMost)
};

struct State {
    std::atomic<uint8_t> checked[kRowCount + 1] = {};   // off rows: kUnchecked / kGood / kBad, once per run
    std::atomic<bool> logged[kRowCount + 1] = {};       // this session's first changed answer written
    std::atomic<uint32_t> category{0};                  // a count-by-category row: the category the `bl` was called with (0: none kept)
    std::atomic<uint8_t> satisfier[kRowCount + 1] = {}; // a count row: the node whose bag last gave the answer (wire::kNobody: none)
    bool was_open = false;                              // game thread (tick)
    std::mutex triggers_lock;                           // guards the two below
    uint64_t triggers[kTriggersMost] = {};              // this session's trigger lines written: row and key (trigger_key)
    size_t trigger_count = 0;
    std::atomic<bool> callers_checked{false};           // check_callers ran this run
    std::mutex unknown_lock;                            // guards the two below
    uint64_t unknown[kUnknownMost] = {};                // this session's callers in no table, by return address
    size_t unknown_count = 0;
    std::mutex answers_lock;                            // guards the two below
    Answer answers[kAnswersMost] = {};                  // this session's follower and near answers, last one logged per key
    size_t answer_count = 0;
};
State& st() {
    static State s;
    return s;
}

constexpr refuse::Reason kUnknownCaller{"party.caller", journal::Area::Sync, 0.0};
constexpr uint64_t kNearFn = 0x1106f0, kOwnsFn = 0x284ef4;

template <size_t N>
const CallerRow* find_caller(const std::array<CallerRow, N>& t, uint64_t from) {
    const CallerRow* end = t.data() + N;
    const CallerRow* r = std::lower_bound(t.data(), end, from, [](const CallerRow& row, uint64_t a) { return row.from < a; });
    return r != end && r->from == from ? r : nullptr;
}

constexpr bool is_b_to(uint32_t word, uint64_t at, uint64_t to) {   // `b` at main+at jumps to main+to
    if ((word & 0xfc000000u) != 0x14000000u) return false;
    return at + static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(word << 6) >> 6) * 4) == to;
}
constexpr bool is_call(uint32_t word) { return (word & 0xfc000000u) == 0x94000000u || (word & 0xfffffc1fu) == 0xd63f0000u; }   // bl, blr
static_assert(is_b_to(0x14000002u, 0x100, 0x108) && !is_b_to(0x94000002u, 0x100, 0x108) && is_call(0x94000002u) && is_call(0xd63f0120u) &&
              !is_call(0xd61f0120u), "party callers: b / bl / blr words");

// One caller row against the image: the instruction there is the call it names. False and one warning line when it is not.
bool caller_ok(const CallerRow& r, uint64_t fn) {
    uint32_t w = 0;
    const uint64_t at = r.from - 4;
    const bool read = guest::read(base() + at, w);
    const bool good = read && (r.shape == Shape::Via ? is_call(w) : is_bl_to(w, at, fn));
    if (!good)
        NXLOG_W(kTag, "Co-op party: caller table row main+0x%llx (%s) is %08x there, not a call to %s", static_cast<unsigned long long>(at), r.what, w,
                r.shape == Shape::Via ? "its function" : fn == kNearFn ? "main+0x1106f0" : "main+0x284ef4");
    return good;
}

// The first time a session is open: every caller row and tail site against the image. A mismatch is logged and the table stays as it
// is (another build of the game would show here, before a caller is answered wrongly).
void check_callers() {
    State& s = st();
    bool want = false;
    if (!s.callers_checked.compare_exchange_strong(want, true, std::memory_order_acq_rel)) return;
    size_t bad = 0;
    for (const CallerRow& r : kNear) bad += !caller_ok(r, kNearFn);
    for (const CallerRow& r : kOwns) bad += !caller_ok(r, kOwnsFn);
    for (const uint64_t t : kOwnsTails) {
        uint32_t w = 0;
        if (!guest::read(base() + t, w) || !is_b_to(w, t, kOwnsFn)) {
            NXLOG_W(kTag, "Co-op party: caller table tail main+0x%llx is %08x there, not b main+0x284ef4", static_cast<unsigned long long>(t), w);
            ++bad;
        }
    }
    NXLOG_I(kTag, "Co-op party: caller tables checked against the image: %zu + %zu rows, %zu tails, %zu not as listed", kNear.size(), kOwns.size(),
            std::size(kOwnsTails), bad);
}

// A call from an address in no table: one refuse line per address and session; the caller then gets the default answer.
void unknown_caller(const char* fn, uint64_t from) {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.unknown_lock);
        if (std::find(s.unknown, s.unknown + s.unknown_count, from) != s.unknown + s.unknown_count) return;
        if (s.unknown_count == kUnknownMost) return;
        s.unknown[s.unknown_count++] = from;
    }
    refuse::say(kUnknownCaller, -1, "%s called from main+0x%llx, which is in no caller table: the default answer", fn,
                static_cast<unsigned long long>(from));
}

const Row* find(uint64_t site) {
    const Row* end = kRows.data() + kRowCount;
    const Row* r = std::lower_bound(kRows.data(), end, site, [](const Row& row, uint64_t a) { return row.site < a; });
    return r != end && r->site == site ? r : nullptr;
}

bool first_log(const Row& r) { return !st().logged[static_cast<size_t>(&r - kRows.data())].exchange(true, std::memory_order_relaxed); }

// A trigger's key: the row and what tells one of its records from another (a box's six bounds, a creature's data id, a
// condition's address). The mix only spreads the bits; a rare clash costs one line.
uint64_t trigger_key(const Row& r, uint64_t what) {
    uint64_t k = (static_cast<uint64_t>(&r - kRows.data()) << 56) ^ (what * 0x9e3779b97f4a7c15ull);
    k ^= k >> 29;
    return k ? k : 1;
}

uint64_t box_key(const int16_t (&box)[6]) {
    uint64_t k = 0;
    for (const int16_t b : box) k = k * 0x10001ull + static_cast<uint16_t>(b);
    return k;
}

// One journal line per trigger and session: on the authority a teammate met it (who, and this player's own state). key: trigger_key.
void trigger_line(const Row& r, uint64_t key, const char* what) {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.triggers_lock);
        if (std::find(s.triggers, s.triggers + s.trigger_count, key) != s.triggers + s.trigger_count) return;
        if (s.trigger_count == kTriggersMost) return;
        s.triggers[s.trigger_count++] = key;
    }
    journal::Rec rec(journal::Area::Sync, "party trigger");
    rec.in("authority %s at main+0x%llx: %s", r.tag, static_cast<unsigned long long>(r.site), what)
        .out("met by a teammate, not by this player: passes here, on the authority");
}

void clear_triggers() {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.triggers_lock);
    s.trigger_count = 0;
}

void clear_unknown() {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.unknown_lock);
    s.unknown_count = 0;
}

// An answer line is due for `key` (trigger_key): `value` differs from the last one logged, or it is the key's first. *repeats: the
// evaluations counted since the last line. A key past kAnswerLinesMost, or a key that finds the table full, only counts.
bool answer_due(uint64_t key, uint64_t value, uint32_t* repeats) {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.answers_lock);
    Answer* a = std::find_if(s.answers, s.answers + s.answer_count, [&](const Answer& x) { return x.key == key; });
    if (a == s.answers + s.answer_count) {
        if (s.answer_count == kAnswersMost) return false;
        *a = Answer{key, value, 0, 0};
        ++s.answer_count;
    } else if (a->value == value || a->lines >= kAnswerLinesMost) {
        ++a->repeats;
        return false;
    }
    *repeats = a->repeats;
    a->value = value;
    a->repeats = 0;
    ++a->lines;
    return true;
}

void clear_answers() {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.answers_lock);
    s.answer_count = 0;
}

// "own list" / "slot n's invited list" / "the escort record of slot n": where a follower answer came from.
void follower_where(const FollowerHit& h, char* out, size_t n) {
    if (h.list == FollowerHit::kEscort) std::snprintf(out, n, "the escort record of slot %u", h.slot);
    else if (h.list == layout::kPartyOwnList) std::snprintf(out, n, "this player's own list");
    else std::snprintf(out, n, "slot %u's invited list", h.list);
}

// One answer line of a follower fact (0x87a / 0x87c), when its answer for this argument changed: the result, which follower answered
// (actor and data id, the list, this player's or a teammate's), and on a false answer every follower this process knows.
void follower_line(::Ctx* c, const Row& r, uint32_t arg, bool yes, bool own, const FollowerHit& h) {
    const uint64_t value = yes ? 1ull << 40 | static_cast<uint64_t>(own) << 32 | static_cast<uint64_t>(h.list) << 16 | h.actor : 0;
    uint32_t repeats = 0;
    if (!answer_due(trigger_key(r, arg), value, &repeats)) return;
    const char* role = link::is_authority() ? "authority" : "member";
    if (yes) {
        char where[48];
        follower_where(h, where, sizeof where);
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx (%s), argument %u: true, follower actor 0x%04x data id %u (town creature %d) in %s, "
                "%s (%u evaluations since the last line)", r.tag, static_cast<unsigned long long>(r.site), role, arg, h.actor, h.data,
                h.resident ? 1 : 0, where, own ? "this player's" : "a teammate's", repeats);
        return;
    }
    FollowerHit seen[kInvitedMost + 5];
    const size_t n = followers_seen(c, seen, std::size(seen));
    char list[320];
    size_t at = 0;
    list[0] = 0;
    for (size_t i = 0; i < n && at < sizeof list; ++i)
        at += static_cast<size_t>(std::snprintf(list + at, sizeof list - at, "%s0x%04x/data %u/town %d/list %u", i ? ", " : "",
                                                seen[i].actor, seen[i].data, seen[i].resident ? 1 : 0, seen[i].list));
    NXLOG_I(kTag, "Co-op party: %s at main+0x%llx (%s), argument %u: false, no player's follower matches; %zu followers known here "
            "(actor/data id/town creature/list, list %u = this player's own): [%s] (%u evaluations since the last line)", r.tag,
            static_cast<unsigned long long>(r.site), role, arg, n, static_cast<unsigned>(layout::kPartyOwnList), list, repeats);
}

bool check(const Row& r) {
    uint32_t before = 0;
    const uint64_t at = r.cat_pre ? r.site : r.site - 4;   // a category row's first hook sits on the `bl`, the others after it
    if (guest::read(base() + at, before) && is_bl_to(before, at, r.callee)) return true;
    NXLOG_W(kTag, "Co-op party: %s at main+0x%llx left off: main+0x%llx is %08x, not bl main+0x%llx", r.tag,
            static_cast<unsigned long long>(r.site), static_cast<unsigned long long>(at), before,
            static_cast<unsigned long long>(r.callee));
    return false;
}

constexpr uint64_t kCondArg = 8;   // a condition's words: + this, its first argument (u32)
constexpr uint32_t kItemId = 0x1fff;   // an item word's id
constexpr uint16_t kPlayerIds = 1;     // an actor id's top four bits: a player (0x1000 | its session index + 1; 0x289b40)
enum : uint32_t { kMore = 0, kLeast = 1, kExactly = 2, kMost = 3, kFewer = 4 };   // the compare of contents kinds 0x7e4 / 0x7da

// The row is good to answer: its callee checked once per run.
bool good(const Row& r) {
    State& s = st();
    const size_t i = static_cast<size_t>(&r - kRows.data());
    uint8_t v = s.checked[i].load(std::memory_order_acquire);
    if (v == kUnchecked) {
        v = check(r) ? kGood : kBad;
        s.checked[i].store(v, std::memory_order_release);
    }
    return v == kGood;
}

}  // namespace

namespace {

// A contents trigger's leaf (PlacedNear, OwnerArea; cond = the condition's words, out = the u32 result). The authority answers for
// any session player; a member runs the game's own handler (its own player's records).
int trigger_fact(::Ctx* c, const Row& r, uint64_t cond, uint64_t out) {
    if (r.fact == Fact::PlacedNear && !guest::ok(cond + 8, 0x1c)) return 0;   // its six offsets and kind not there: the game's handler
    if (!link::is_authority()) return 0;
    bool own = false;
    const bool yes = r.fact == Fact::PlacedNear ? placed_near(c, cond, &own) : in_owner_area(c, &own);
    guest::wr<uint32_t>(out, yes ? 1u : 0u);
    if (!yes || own) return 1;   // the handler's whole job is done
    char what[64];
    if (r.fact == Fact::PlacedNear) std::snprintf(what, sizeof what, "placed kind %u", guest::rd<uint32_t>(cond + 0x20));
    else std::snprintf(what, sizeof what, "owner area");
    trigger_line(r, trigger_key(r, r.fact == Fact::PlacedNear ? cond : 0), what);
    if (first_log(r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (%s: met by a teammate, not by this player)", r.tag,
                static_cast<unsigned long long>(r.site), what);
    return 1;   // the handler's whole job is done
}

}  // namespace

int on_fact(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || r->fact == Fact::None || r->fact == Fact::Owns) return 0;
    const uint64_t cond = c->x[0], out = c->x[8];
    if (!guest::ok(out, 4)) return 0;   // not the evaluator's call: the game's handler
    if (is_trigger(r->fact)) return trigger_fact(c, *r, cond, out);
    if (!guest::ok(cond + kCondArg, 4)) return 0;
    const uint32_t arg = guest::rd<uint32_t>(cond + kCondArg);
    bool own = false;
    FollowerHit hit;
    const bool yes = r->fact == Fact::Follows ? follows(c, arg, &own, &hit) : follower_ability(c, arg, &own, &hit);
    guest::wr<uint32_t>(out, yes ? 1u : 0u);
    follower_line(c, *r, arg, yes, own, hit);
    if (yes && !own && first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (argument %u: true of a teammate, not of this player)",
                r->tag, static_cast<unsigned long long>(r->site), arg);
    return 1;   // the handler's whole job is done
}

int on_near(::Ctx* c, uint64_t site) {
    if (!link::in_session() || !link::is_authority()) return 0;   // a member: the game's own answer (its own player's)
    check_callers();
    const uint64_t from = c->x[30] - base();
    const CallerRow* caller = find_caller(kNear, from);
    if (!caller) {
        unknown_caller("the near predicate 0x1106f0", from);
        return 0;   // the default: this player's own answer
    }
    if (caller->cls != Caller::Party) return 0;
    const Row* r = find(site);
    if (!r || !r->near) return 0;
    const uint32_t data = static_cast<uint32_t>(c->x[0]) & 0xffff;
    const float radius = c->v[0].f[0];
    bool own = false;
    const bool yes = near_creature(c, data, radius, &own);
    c->x[0] = yes ? 1 : 0;
    uint32_t repeats = 0;
    if (answer_due(trigger_key(*r, static_cast<uint64_t>(from) << 16 | data), yes ? 1u + own : 0u, &repeats))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx (authority), creature %u within %.0f asked from main+0x%llx: %s (%u evaluations "
                "since the last line)", r->tag, static_cast<unsigned long long>(r->site), data, static_cast<double>(radius),
                static_cast<unsigned long long>(from), !yes ? "false, no player is near" : own ? "true, this player is near" : "true, a teammate is near",
                repeats);
    if (!yes || own) return 1;   // the function's whole job is done
    char what[80];
    std::snprintf(what, sizeof what, "creature %u within %.0f (asked from main+0x%llx)", data, static_cast<double>(radius),
                  static_cast<unsigned long long>(from));
    trigger_line(*r, trigger_key(*r, data), what);
    if (first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (%s: a teammate, not this player)", r->tag,
                static_cast<unsigned long long>(r->site), what);
    return 1;   // the function's whole job is done
}

int on_pred(::Ctx* c, uint64_t site) {
    // Many calls a frame: the cheap tests first.
    if (!quests::member_rules()) return 0;
    const Row* r = find(site);
    if (!r || r->fact != Fact::Owns) return 0;
    check_callers();
    const uint64_t from = c->x[30] - base();
    const CallerRow* caller = find_caller(kOwns, from);
    if (!caller) unknown_caller("the own-creature predicate 0x284ef4", from);   // the default: the party's answer
    else if (caller->cls == Caller::Own) return 0;
    if (!owns(c, c->x[0])) return 0;
    c->x[0] = 1;
    if (first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (the creature has parents; asked from main+0x%llx)", r->tag,
                static_cast<unsigned long long>(r->site), static_cast<unsigned long long>(from));
    return 1;   // the function's whole job is done
}

int on_off(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || r->fact != Fact::None || r->count || r->leader || r->where || r->near || !good(*r)) return 0;
    const uint64_t was = c->x[0];
    c->x[0] = r->answer;
    if (was != r->answer && first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx does not refuse in a session (0x%llx, the game's 0x%llx)", r->tag,
                static_cast<unsigned long long>(r->site), static_cast<unsigned long long>(r->answer),
                static_cast<unsigned long long>(was));
    return 0;
}

int on_leader(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || !r->leader) return 0;
    const uint16_t leader = static_cast<uint16_t>(c->x[r->n_reg]), mine = static_cast<uint16_t>(c->x[r->op_reg]);
    if (leader == mine || (leader & 0x800) || leader >> 12 != kPlayerIds) return 0;   // already this player's, or led by no player
    c->x[r->op_reg] = leader;
    if (first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (the creature follows player 0x%04x, this player is 0x%04x)",
                r->tag, static_cast<unsigned long long>(r->site), leader, mine);
    return 0;
}

int on_where(::Ctx* c, uint64_t site) {
    if (!link::in_session() || !link::is_authority()) return 0;   // a member: the game's own answer
    const Row* r = find(site);
    if (!r || !r->where || !good(*r)) return 0;
    if (!(c->x[0] & 1)) return 0;   // the game refused the own player's place (no player, or event slot 0): it stays refused
    int16_t box[6], cell[3];
    for (int i = 0; i < 6; ++i) box[i] = static_cast<int16_t>(c->x[r->box[i]] & 0xffff);
    const uint64_t at = c->x[31] + r->item_sp;
    if (!guest::read(at, cell, sizeof cell)) return 0;
    if (box_holds(box, cell)) return 0;   // this player is there: the game's own answer
    char what[80];
    int16_t mate[3];
    if (!teammate_in_box(box, mate)) return 0;
    for (int i = 0; i < 3; ++i) guest::wr<int16_t>(at + i * 2, mate[i]);
    std::snprintf(what, sizeof what, "box %d,%d,%d..%d,%d,%d, a teammate's cell %d,%d,%d, this player's %d,%d,%d", box[0], box[1],
                  box[2], box[3], box[4], box[5], mate[0], mate[1], mate[2], cell[0], cell[1], cell[2]);
    trigger_line(*r, trigger_key(*r, box_key(box)), what);
    if (first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx answers for the party (a teammate's cell %d,%d,%d is in the box, this "
                "player's %d,%d,%d is not)", r->tag, static_cast<unsigned long long>(r->site), mate[0], mate[1], mate[2], cell[0], cell[1],
                cell[2]);
    return 0;
}

// The count of items of a category (condition 0x7e5, at 0x6161e0's return): the largest sum any one player holds, as for an item.
// Every record of the row asks "at least" (RE-Q5-Q6-Q26.md Q26); the other compares keep the game's own count.
int count_category(::Ctx* c, const Row& r) {
    State& s = st();
    const uint32_t category = s.category.exchange(0, std::memory_order_relaxed);
    if (!category) return 0;   // the first hook did not run for this call: the game's own count
    const uint32_t own = static_cast<uint32_t>(c->x[0]);
    const uint32_t n = static_cast<uint32_t>(c->x[r.n_reg]), op = static_cast<uint32_t>(c->x[r.op_reg]);
    if (op != kMore && op != kLeast) return 0;
    uint8_t node = wire::kNobody;
    const uint32_t most = teammates_most_of_category(c, category, &node);
    if (most <= own) return 0;
    c->x[0] = most;
    if (first_log(r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx counts items of category %u in the party's bags (node %u holds %u, this player %u; "
                "wanted %u, compare %u)", r.tag, static_cast<unsigned long long>(r.site), category, node, most, own, n, op);
    return 0;
}

int on_category(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || !r->cat_pre || !good(*r) || c->x[1] != base() + 0x616630) return 0;   // x1 = the category callback
    st().category.store(static_cast<uint32_t>(c->x[2]) & 0xffff, std::memory_order_relaxed);
    return 0;
}

int on_count(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    const Row* r = find(site);
    if (!r || !r->count || !good(*r)) return 0;
    if (r->cat) return count_category(c, *r);
    if (r->kind_reg != kAnyKind && !(r->kinds >> (c->x[r->kind_reg] & 0x3f) & 1)) return 0;
    uint32_t word = 0;
    if (!guest::read(c->x[31] + r->item_sp, word)) return 0;
    const uint32_t id = word & kItemId, own = static_cast<uint32_t>(c->x[0]) & 0xffff;
    const uint32_t n = static_cast<uint32_t>(c->x[r->n_reg]);
    const uint32_t op = r->op_reg == kAtLeast ? static_cast<uint32_t>(kLeast) : static_cast<uint32_t>(c->x[r->op_reg]);
    State& s = st();
    const size_t i = static_cast<size_t>(r - kRows.data());
    uint8_t node = wire::kNobody;
    uint32_t pick = own;
    if (op == kExactly) {
        if (own != n && teammate_holds(id, n, &node)) pick = n;
    } else if (op <= kFewer) {
        const uint32_t most = teammates_most(id, &node);
        if (most > own) pick = most;
        else node = wire::kNobody;
    }
    s.satisfier[i].store(pick != own ? node : static_cast<uint8_t>(wire::kNobody), std::memory_order_relaxed);
    if (pick == own) return 0;
    c->x[0] = pick;
    if (first_log(*r))
        NXLOG_I(kTag, "Co-op party: %s at main+0x%llx counts item %u in the party's bags (node %u holds %u, this player %u; wanted %u, "
                "compare %u)", r->tag, static_cast<unsigned long long>(r->site), id, node, pick, own, n, op);
    return 0;
}

void tick() {
    State& s = st();
    const bool open = link::in_session();
    if (s.was_open && !open) {
        for (auto& l : s.logged) l.store(false, std::memory_order_relaxed);
        clear_triggers();
        clear_unknown();
        clear_answers();
    }
    s.was_open = open;
}

void reset() {
    State& s = st();
    for (auto& v : s.checked) v.store(kUnchecked, std::memory_order_relaxed);
    for (auto& l : s.logged) l.store(false, std::memory_order_relaxed);
    clear_triggers();
    clear_unknown();
    clear_answers();
    s.callers_checked.store(false, std::memory_order_relaxed);
    s.was_open = false;
}

}  // namespace nxrt::games::pkp::coop::party

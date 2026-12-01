// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's field audit (pkp_coop_internal.h fields, FieldDigest in pkp_coop_wire.h). Nothing here writes the game
// or a save: a row that differs for good (its line below) whose digest domain has a repair path asks that domain's repair or pull
// (digest::request_pull: the authority's entries, taken through the domain's part); a row with no domain, or a watch domain's, is
// logged only. The digests (pkp_coop_digest.cpp) cover the domains a co-op part carries; the field table maps
// every shared save field of CMNDAT, and most have no part (RE: modding-docs coop-v2/sync-overhaul, PLAN.md 3.4 and 5.2,
// RE-Q7-Q8-fields.md). This audit turns a "state differs" report into a named field and copy in the log, before any part writes it.
//
// The rows (pkp_coop_schema.inc, generated from the field table): each a field of the save root R = *(main+0x3561930) (own, size,
// count, stride), the bits that are the group's (mask: the per-player bits of a mixed field never show), the digest domain that
// covers it, and the copy a Link Play visitor's readers read instead of the own save (mirror). The game's readers pick their copy
// with the visitor test 0x376c4: the character component container's copy at own + 0x14c2c08 (R+0x14c2d20 for the container at
// R+0x118, filled by the game's replication), or a small copy of one field (the gates R+0x1718470, the area levels R+0x1718490; the
// fest records' copies R+0x17184c6.. / R+0x1718602.., picked by 0x4f0da0 / 0x4f0f80, serve only the rows the table maps exactly).
// So each process hashes the copy its readers read: the mirror on a visitor when the row has one, else the own field. A row whose
// copy is not mapped hashes as 0 and is not compared. A row a digest domain covers holds only the ids that domain shares (the
// generator cuts it to them), so a per-player id never shows.
//
// The authority hashes the rows round robin, at most kBudget bytes hashed a frame (a row larger than that goes alone), and sends
// each frame's rows as one FieldDigest to every member, so every row goes out once per kRoundEvery seconds and once more after each
// EntryDone (the member's state is fresh then; a round under way finishes first, and several EntryDones meanwhile make one more).
// A member hashes the same rows when their hashes arrive and logs a row that differs in two rounds in a row at least kMinAge apart
// (sync audit, one line when it starts to differ and when either hash changes, and one when it is equal again), and once per area
// entry the first round with every row equal: the parts' own queues settle within kMinAge of an entry (kSettle plus a safe
// moment), so two rounds close together after one would report what is still on its way. A row of a host domain whose digest
// differs only by this member's own entries (digest::own_extras: its own visited areas) counts as equal. Nothing is compared while
// this process is in its trip window or before the authority answered the pull of its last area entry (entry::synced()); an area
// entry starts the rows' counts over.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_schema.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::fields {

namespace {

constexpr size_t kBudget = size_t{256} << 10;   // bytes hashed a frame on the authority
constexpr double kRoundEvery = 60.0;            // seconds from one round's start to the next
constexpr double kMinAge = kRoundEvery / 2;     // a row differs this long, over two rounds, before its line

using schema::Row;
constexpr const auto& kRows = schema::kRows;   // pkp_coop_schema.h: the generated table, shared with the checks of the hand tables
constexpr size_t kRowCount = schema::kRowCount;
constexpr uint64_t span(const Row& w) { return uint64_t{w.count - 1} * w.stride + w.size; }
constexpr uint64_t hashed(const Row& w) { return uint64_t{w.count} * w.size; }
constexpr bool rows_ok() {
    if (kRowCount == 0 || kRowCount > 0xffff) return false;
    for (const Row& w : kRows)
        if (w.size == 0 || w.count == 0 || (w.stride < w.size && w.count > 1) || span(w) > kBudget * 8) return false;
    return true;
}
static_assert(rows_ok(), "pkp_coop_schema.inc: every row has elements, a stride that does not overlap them, and a sane extent");

struct Seen {           // a member, per row
    uint8_t differs = 0;      // rounds in a row it differed in
    double first_at = 0;      // when it started to differ (0: equal)
    bool logged = false;      // its line went out
    uint32_t auth = 0, here = 0;   // the hashes of that line
};

struct State {
    // authority
    bool in_round = false;
    bool again = false;        // an EntryDone went out during a round: one more right after it
    size_t next = 0;
    double round_at = -1e9;
    // member
    std::vector<Seen> seen = std::vector<Seen>(kRowCount);
    uint32_t epoch = 0;        // the area entry the counts belong to
    size_t round_rows = 0;     // rows of the current round compared so far (from row 0 on)
    size_t round_bad = 0;      // of those, how many differed or could not be read
    uint32_t clean_epoch = 0;  // the entry whose clean round was logged
    bool clean_logged = false;
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

bool use_mirror(const Row& w) { return w.mirror && (session_bits() & layout::kSessionVisitor); }

// FNV-1a over the row's masked bytes in one copy; 0 when the copy is not mapped (never a real hash: 0 is taken as 1).
uint32_t hash_row(uint64_t root, const Row& w, bool mirror) {
    const uint64_t at = root + (mirror ? w.mirror : w.own);
    if (!root || !guest::ok(at, span(w))) return 0;
    const auto* p = reinterpret_cast<const uint8_t*>(at);   // guest addresses are host addresses (pkp_guest.h)
    uint32_t h = digest::kFnvBasis;
    if (!w.mask && (w.stride == w.size || w.count == 1)) {
        h = digest::fnv(h, p, static_cast<size_t>(span(w)));
    } else {
        for (uint32_t e = 0; e < w.count; ++e) {
            const uint8_t* el = p + uint64_t{e} * w.stride;
            if (!w.mask) {
                h = digest::fnv(h, el, w.size);
                continue;
            }
            for (uint32_t j = 0; j < w.size; ++j) {
                const uint8_t b = el[j] & static_cast<uint8_t>(w.mask >> (8 * (j & 3)));
                h = digest::fnv(h, &b, 1);
            }
        }
    }
    return h ? h : 1;
}

size_t covered_domains() {
    std::vector<uint8_t> ids;
    for (const Row& w : kRows)
        if (w.domain && std::find(ids.begin(), ids.end(), w.domain) == ids.end()) ids.push_back(w.domain);
    return ids.size();
}

std::string covered(const Row& w) {
    if (!w.domain) return "none";
    return journal::fmt("%s (%s)", digest::describe(w.domain), digest::mode_of(w.domain));
}

// A member: one row's comparison.
void compare(State& s, uint64_t root, size_t i, uint32_t auth, double now) {
    const Row& w = kRows[i];
    Seen& v = s.seen[i];
    const bool mirror = use_mirror(w);
    const uint32_t here = hash_row(root, w, mirror);
    if (!auth || !here) {
        ++s.round_bad;   // not read on one side: not compared, and the round is not clean
        return;
    }
    const bool own = auth != here && w.domain && digest::own_extras(w.domain);   // this member's own entries, not the group's
    if (auth == here || own) {
        if (v.logged)
            journal::Rec(journal::Area::Sync, "sync audit")
                .in("field=%s auth=%08x here=%08x copy=%s covered=%s", w.name, auth, here, mirror ? "mirror" : "own", covered(w).c_str())
                .ok(true)
                .note("equal again after %.0f s (#%08x)%s", now - v.first_at, w.tag, own ? " but for this member's own entries" : "");
        v = Seen{};
        return;
    }
    ++s.round_bad;
    if (v.differs < 0xff) ++v.differs;
    if (v.first_at == 0) v.first_at = now;
    if (v.differs < 2 || now - v.first_at < kMinAge) return;   // a change on its way (two rounds close together after an entry)
    if (v.logged && v.auth == auth && v.here == here) return;
    v.logged = true;
    v.auth = auth;
    v.here = here;
    const bool asked = w.domain && digest::request_pull(w.domain, w.name);   // the digest writes its own line of the ask
    journal::Rec(journal::Area::Sync, "sync audit")
        .in("field=%s auth=%08x here=%08x copy=%s covered=%s age=%.0f", w.name, auth, here, mirror ? "mirror" : "own", covered(w).c_str(),
            now - v.first_at)
        .expect("the host's")
        .ok(false)
        .note("#%08x, %u rounds; %s", w.tag, v.differs,
              asked ? "its domain's repair asked" : w.domain ? "its domain has no repair path: logged only" : "no domain: logged only");
}

}  // namespace

// The authority: a round's next rows, up to kBudget bytes, as one FieldDigest to every member.
void tick() {
    State& s = st();
    if (!link::is_authority() || link::member_count() == 0) return;
    const double now = qpc::seconds();
    if (!s.in_round) {
        if (!s.again && now - s.round_at < kRoundEvery) return;
        s.in_round = true;
        s.again = false;
        s.next = 0;
        s.round_at = now;
    }
    const uint64_t root = save_root();
    if (!root) return;
    const size_t first = s.next;
    std::vector<uint32_t> hashes;
    size_t bytes = 0;
    while (s.next < kRowCount && (hashes.empty() || bytes + hashed(kRows[s.next]) <= kBudget)) {
        bytes += static_cast<size_t>(hashed(kRows[s.next]));
        hashes.push_back(hash_row(root, kRows[s.next], false));
        ++s.next;
    }
    wire::Writer w(link::self());
    w.u16(static_cast<uint16_t>(first)).u16(static_cast<uint16_t>(hashes.size()));
    for (uint32_t h : hashes) w.u32(h);
    link::to_members(wire::Type::FieldDigest, w.take());
    if (s.next >= kRowCount) s.in_round = false;
}

void on_entry_done() {
    st().again = true;   // the next round starts as soon as the one under way (if any) is done: the member that pulled gets every row
}


void on_digest_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    const uint16_t first = r.u16(), n = r.u16();
    if (!r.ok() || link::is_authority() || first > kRowCount || n > kRowCount - first) return;
    std::vector<uint32_t> auth(n);
    for (uint16_t k = 0; k < n; ++k) auth[k] = r.u32();
    if (!r.ok() || !entry::synced()) return;   // the state here is not the group's yet: a later round compares
    if (s.epoch != entry::epoch()) {           // a new area entry: the counts start over
        s.epoch = entry::epoch();
        for (Seen& v : s.seen) v = Seen{};
        s.round_rows = s.round_bad = 0;
        s.clean_logged = false;
    }
    if (first == 0) s.round_rows = s.round_bad = 0;
    else if (s.round_rows != first) s.round_rows = s.round_bad = kRowCount + 1;   // joined a round under way: not a whole round
    const uint64_t root = save_root();
    const double now = qpc::seconds();
    for (uint16_t k = 0; k < n; ++k) compare(s, root, first + k, auth[k], now);
    if (s.round_rows <= kRowCount) s.round_rows += n;
    if (s.round_rows != kRowCount || s.round_bad || (s.clean_logged && s.clean_epoch == s.epoch)) return;
    s.clean_logged = true;
    s.clean_epoch = s.epoch;
    journal::Rec(journal::Area::Sync, "sync audit").out("clean: %zu fields, %zu domains, epoch=%u", kRowCount, covered_domains(), s.epoch).ok(true);
}

void on_session_change() { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::fields

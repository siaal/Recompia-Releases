// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's role answers (pkp_coop_internal.h). A member is treated as the host for every permission: at the sites
// listed in pkp_coop_role_table.inc, a member in a session gets the host's answer to "am I the visitor / the host"; every other
// place, and every process outside a session or the authority, gets the game's own answer.
//
// The game asks in two ways (main 2.0.1a; GM = [main+0x3561710], its u8 +0x90 the session bits, bit 1 host, bit 2 visitor):
// - through its role getters, leaf functions of six instructions (0 when GM is null):
//     0x376c4 IsVisitor  w0 = GM+0x90 bit 2     0xa40bc IsHost  w0 = GM+0x90 bit 1
//   Each has a thousand or more call sites, many run every frame, so the getters are not hooked: a hook at a getter's entry would put
//   the hook engine's lookup on every call, in single player too. A getter row is a midhook of its own at the instruction after one
//   `bl getter`. There w0 holds the answer (the getter's `ubfx` zero-extends it into x0) and nothing has read it yet; the hook sets x0
//   to the host's answer (IsVisitor 0, IsHost 1). A tail call (`b getter`) returns to its caller's caller and can never be a row.
// - inline: `ldrb wN, [x8, #0x90]` then `tbz / tbnz wN, #bit` right after it. A session-bit row is a midhook at that test: it clears
//   the visitor bit (sets the host bit) in wN before the test reads it. Every row's wN is read by the test alone (the path the host
//   answer takes writes it, or calls out, before any other read), so nothing else in the function sees the changed byte.
// Each hook returns 0: the game's own code runs on with the answer. Only these sites change, so the cost is nil anywhere else.
//
// Each row is checked at arming (verify_sites; the answer is kept for the run): a getter row's instruction before it must be `bl` to
// its getter, a session-bit row's must be the `ldrb wN, [.., #0x90]` and the row itself `tbz / tbnz wN, #bit` (the word the site
// check reads is only the row's own). A row that fails is left off for the run and logged once. The first override of each row in a
// session is logged (tag + site), so testers' logs show which gates fired; the marks clear when the session closes.
// A row can have callers that must keep the game's answer (PKP_ROLE_KEEP: a caller that writes the member's own save from it). At
// such a row the function's frame record (x29 + 8, its caller's x30) is read: a listed caller, or a frame that cannot be read,
// keeps the game's answer. Each listed caller's `bl` is checked with the row; one that fails leaves the row off.
// A row can wait for its copy (PKP_ROLE_READY): the host's answer reads what only the authority's records fill (the open areas, the
// shop rows, the story tables, the town flags), so until that copy is in this member's save the game's own answer stands: a vanilla
// visitor's, not an empty host's.
// A row still waiting for its copy kReadyLog after it was first reached in a session gets one W line naming the copy (census C-04;
// the copy's own owner asks for it: the shop rows' whole send, the records' pull), and an I line when the copy came.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_site_check.h"
#include "core/pkp_site_rows.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::answers {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kFrameUnreadable{"role.frame_unreadable", journal::Area::Role, 30.0};

enum class Kind : uint8_t { IsVisitor, IsHost, SessionBit };

struct Row {
    uint64_t site;   // main offset of the hooked instruction
    Kind kind;
    uint8_t reg;     // SessionBit: the register holding GM+0x90
    uint8_t bit;     // SessionBit: the bit its test reads (1 host: set, 2 visitor: cleared)
    const char* tag;
};

// The rows as the table lists them, then one sentinel past every address (a table with no row is still an array).
constexpr Row kListed[] = {
#define PKP_ROLE_ROW(ret, getter, word, tag, what) {ret, Kind::getter, 0, 0, tag},
#define PKP_ROLE_BIT(site, reg, bit, word, tag, what) {site, Kind::SessionBit, reg, bit, tag},
#include "core/pkp_coop_role_table.inc"
#undef PKP_ROLE_BIT
#undef PKP_ROLE_ROW
    {~0ull, Kind::IsVisitor, 0, 0, nullptr},
};
constexpr size_t kRowCount = sizeof kListed / sizeof kListed[0] - 1;

// The callers that keep the game's answer, then a sentinel.
struct Keep {
    uint64_t site;   // the row
    uint64_t fn;     // the function the row is in
    uint64_t from;   // main offset of the return address of the caller's `bl fn`
};
constexpr Keep kKeeps[] = {
#define PKP_ROLE_ROW(ret, getter, word, tag, what)
#define PKP_ROLE_BIT(site, reg, bit, word, tag, what)
#define PKP_ROLE_KEEP(site, fn, from, why) {site, fn, from},
#include "core/pkp_coop_role_table.inc"
#undef PKP_ROLE_KEEP
#undef PKP_ROLE_BIT
#undef PKP_ROLE_ROW
    {~0ull, 0, 0},
};
constexpr size_t kKeepCount = sizeof kKeeps / sizeof kKeeps[0] - 1;

// The copies a row can wait for: the open-areas record 9, the authority's shop rows in this copy of the shop, the effect-command
// record 1 (the stage data R+0x972ba0: its story-scene and forced-specialty tables), each in this save; the group record's town
// flags (R+0x4a27cc) and home areas (R+0x6d7775 + stage * 0x34 bit 2, #1201).
enum class Ready : uint8_t { OpenAreas, ShopRows, EffectCommands, TownFlags, HomeAreas };
struct Wait {
    uint64_t site;
    Ready what;
};
constexpr Wait kWaits[] = {
#define PKP_ROLE_ROW(ret, getter, word, tag, what)
#define PKP_ROLE_BIT(site, reg, bit, word, tag, what)
#define PKP_ROLE_KEEP(site, fn, from, why)
#define PKP_ROLE_READY(site, what) {site, Ready::what},
#include "core/pkp_coop_role_table.inc"
#undef PKP_ROLE_READY
#undef PKP_ROLE_KEEP
#undef PKP_ROLE_BIT
#undef PKP_ROLE_ROW
    {~0ull, Ready::OpenAreas},
};
constexpr size_t kWaitCount = sizeof kWaits / sizeof kWaits[0] - 1;
constexpr uint64_t kFrameCaller = 8;   // x29 + : the saved x30 of the frame record

constexpr bool has_keeps(uint64_t site) {
    for (size_t i = 0; i < kKeepCount; ++i)
        if (kKeeps[i].site == site) return true;
    return false;
}

// The same rows sorted by site, for the binary search (the table groups them by kind and system).
constexpr std::array<Row, kRowCount + 1> kRows = site_rows::sorted(kListed);

static_assert(site_rows::unique(kRows), "pkp_coop_role_table.inc: a site is listed twice");
constexpr bool well_formed() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        if (r.kind == Kind::SessionBit && (r.reg > 30 || (r.bit != 1 && r.bit != 2))) return false;
    }
    return site_rows::aligned(kRows);
}
static_assert(well_formed(), "pkp_coop_role_table.inc: a site is not an instruction address, or a session-bit row's register or bit "
                             "is not one it can take (bit 1 host or bit 2 visitor)");
constexpr bool keeps_listed() {
    for (size_t k = 0; k < kKeepCount; ++k) {
        bool found = false;
        for (size_t i = 0; i < kRowCount; ++i) found = found || kRows[i].site == kKeeps[k].site;
        if (!found || kKeeps[k].from % 4 != 0 || kKeeps[k].fn % 4 != 0 || kKeeps[k].site <= kKeeps[k].fn) return false;
    }
    return true;
}
constexpr bool waits_listed() {
    for (size_t k = 0; k < kWaitCount; ++k) {
        bool found = false;
        for (size_t i = 0; i < kRowCount; ++i) found = found || kRows[i].site == kWaits[k].site;
        if (!found) return false;
    }
    return true;
}
static_assert(waits_listed(), "pkp_coop_role_table.inc: a PKP_ROLE_READY names no listed row");
static_assert(keeps_listed(), "pkp_coop_role_table.inc: a PKP_ROLE_KEEP names no listed row, or an address that is not an instruction");

constexpr uint64_t getter_at(Kind k) { return k == Kind::IsHost ? layout::kIsHost : layout::kIsVisitor; }

// `ldrb wReg, [xN, #0x90]` (unsigned offset, any base register). The mask keeps size/opc (31..22), imm12 (21..10) and Rt (4..0)
// and drops only Rn (9..5).
constexpr bool is_session_load(uint32_t word, uint8_t reg) {
    constexpr uint32_t kLdrbImm = 0x39400000u, kOffset = static_cast<uint32_t>(layout::kStateSession) << 10;
    return (word & 0xfffffc1fu) == (kLdrbImm | kOffset | reg);
}
// `tbz / tbnz wReg, #bit, ...`: the mask keeps b5 (31, 0 for a w register) and the 011011 opcode, drops op (24: tbz / tbnz).
constexpr bool is_bit_test(uint32_t word, uint8_t reg, uint8_t bit) {
    return (word & 0xfe000000u) == 0x36000000u && ((word >> 19) & 0x1f) == bit && (word & 0x1f) == reg;
}
// main+0x4a110 / 0x4a114 (town flags): ldrb w8, [x8, #0x90] then tbnz w8, #2.
static_assert(is_session_load(0x39424108u, 8) && is_session_load(0x39424008u, 8) && !is_session_load(0x39424108u, 9) &&
              !is_session_load(0x39424508u, 8), "is_session_load: ldrb w8, [xN, #0x90] only");
static_assert(is_bit_test(0x37100288u, 8, 2) && is_bit_test(0x36100288u, 8, 2) && !is_bit_test(0x37100288u, 8, 1) &&
              !is_bit_test(0xb7100288u, 8, 2), "is_bit_test: tbz / tbnz w8, #2 only");

constexpr double kReadyLog = 60.0;   // a row waiting this long for its copy gets a line

struct State {
    site_rows::Marks<kRowCount + 1> marks;   // each row's check (once per run), this session's first override written
    std::array<double, kRowCount + 1> wait_since{};   // this session: when the row was first reached without its copy (0: not)
    std::array<bool, kRowCount + 1> wait_told{};      // its kReadyLog line was written
    bool was_open = false;                   // game thread (tick)
};
State& st() {
    static State s;
    return s;
}

// The row's copy is in this save (a row with no PKP_ROLE_READY always is).
bool ready(const Row& r) {
    for (size_t k = 0; k < kWaitCount; ++k) {
        if (kWaits[k].site != r.site) continue;
        switch (kWaits[k].what) {
        case Ready::OpenAreas: return records::applied(9);
        case Ready::ShopRows: return shoprows::applied();
        case Ready::EffectCommands: return records::applied(1);
        case Ready::TownFlags: return group::have(group::Domain::TownFlags);
        case Ready::HomeAreas: return group::have(group::Domain::HomeAreas);
        }
        return false;
    }
    return true;
}

const char* copy_name(const Row& r) {
    for (size_t k = 0; k < kWaitCount; ++k) {
        if (kWaits[k].site != r.site) continue;
        switch (kWaits[k].what) {
        case Ready::OpenAreas: return "the open areas record (9)";
        case Ready::ShopRows: return "the shop rows";
        case Ready::EffectCommands: return "the effect-command record (1)";
        case Ready::TownFlags: return "the group record's town flags";
        case Ready::HomeAreas: return "the group record's home areas";
        }
    }
    return "its copy";
}

// The row is ready; its wait (if any) logged.
bool ready_logged(State& s, size_t i, const Row& r) {
    const bool is = ready(r);
    const double now = qpc::seconds();
    if (!is) {
        if (s.wait_since[i] == 0) s.wait_since[i] = now;
        if (!s.wait_told[i] && now - s.wait_since[i] >= kReadyLog) {
            s.wait_told[i] = true;
            NXLOG_W(kTag, "Co-op role: %s at main+0x%llx still waits for %s after %.0f s: the game's visitor answer stands", r.tag,
                    static_cast<unsigned long long>(r.site), copy_name(r), now - s.wait_since[i]);
        }
    } else if (s.wait_since[i] != 0) {
        if (s.wait_told[i])
            NXLOG_I(kTag, "Co-op role: %s at main+0x%llx has %s after %.0f s", r.tag, static_cast<unsigned long long>(r.site),
                    copy_name(r), now - s.wait_since[i]);
        s.wait_since[i] = 0;
        s.wait_told[i] = false;
    }
    return is;
}

bool check_keeps(const Row& r) {
    for (size_t k = 0; k < kKeepCount; ++k) {
        const Keep& kp = kKeeps[k];
        if (kp.site != r.site) continue;
        uint32_t call = 0;
        if (guest::read(base() + kp.from - 4, call) && is_bl_to(call, kp.from - 4, kp.fn)) continue;
        NXLOG_W(kTag, "Co-op role: %s at main+0x%llx left off: its kept caller main+0x%llx is %08x, not bl main+0x%llx", r.tag,
                static_cast<unsigned long long>(r.site), static_cast<unsigned long long>(kp.from - 4), call,
                static_cast<unsigned long long>(kp.fn));
        return false;
    }
    return true;
}

// The row's function was called by a caller that keeps the game's answer (or its frame record cannot be read).
bool kept(const Row& r, const ::Ctx* c) {
    if (!has_keeps(r.site)) return false;
    const uint64_t rec = c->x[29] + kFrameCaller;
    if (!guest::ok(rec, 8)) {
        refuse::say(kFrameUnreadable, -1, "%s at main+0x%llx: the caller's frame record 0x%llx is not readable, the game's answer is kept", r.tag,
                    static_cast<unsigned long long>(r.site), static_cast<unsigned long long>(rec));
        return true;
    }
    const uint64_t from = guest::rd<uint64_t>(rec) - base();
    for (size_t k = 0; k < kKeepCount; ++k)
        if (kKeeps[k].site == r.site && kKeeps[k].from == from) return true;
    return false;
}

bool check(const Row& r) {
    if (!check_keeps(r)) return false;
    uint32_t before = 0, at = 0;
    const bool read = guest::read(base() + r.site - 4, before) && guest::read(base() + r.site, at);
    if (r.kind == Kind::SessionBit) {
        if (read && is_session_load(before, r.reg) && is_bit_test(at, r.reg, r.bit)) return true;
        NXLOG_W(kTag, "Co-op role: %s at main+0x%llx left off: %08x %08x is not ldrb w%u, [.., #0x90] then a test of its bit %u", r.tag,
                static_cast<unsigned long long>(r.site), before, at, r.reg, r.bit);
        return false;
    }
    if (read && is_bl_to(before, r.site - 4, getter_at(r.kind))) return true;
    NXLOG_W(kTag, "Co-op role: %s at main+0x%llx left off: main+0x%llx is %08x, not bl main+0x%llx", r.tag,
            static_cast<unsigned long long>(r.site), static_cast<unsigned long long>(r.site - 4), before,
            static_cast<unsigned long long>(getter_at(r.kind)));
    return false;
}

}  // namespace

int on_answer(::Ctx* c, uint64_t site) {
    if (!link::in_session() || link::is_authority()) return 0;
    const Row* r = site_rows::find(kRows.data(), kRowCount, site);
    if (!r) return 0;
    State& s = st();
    const size_t i = static_cast<size_t>(r - kRows.data());
    if (!s.marks.good(i, [r] { return check(*r); }) || kept(*r, c) || !ready_logged(s, i, *r)) return 0;
    uint64_t& reg = r->kind == Kind::SessionBit ? c->x[r->reg] : c->x[0];
    const uint64_t was = reg;
    if (r->kind == Kind::SessionBit) {
        const uint64_t mask = uint64_t{1} << r->bit;
        reg = r->bit == 1 ? reg | mask : reg & ~mask;   // bit 1 the host's: set; bit 2 the visitor's: cleared
    } else {
        reg = r->kind == Kind::IsHost ? 1 : 0;
    }
    if (s.marks.first(i)) {
        const char* what = r->kind == Kind::IsHost ? "IsHost" : r->kind == Kind::IsVisitor ? "IsVisitor" : "the session bits";
        NXLOG_I(kTag, "Co-op role: %s at main+0x%llx answers as the host (%s 0x%llx, the game's 0x%llx)", r->tag,
                static_cast<unsigned long long>(r->site), what, static_cast<unsigned long long>(reg),
                static_cast<unsigned long long>(was));
    }
    return 0;
}

void verify_sites() {
    State& s = st();
    size_t bad = 0, bits = 0;
    for (size_t i = 0; i < kRowCount; ++i) {
        const Row* r = &kRows[i];
        if (r->kind == Kind::SessionBit) ++bits;
        if (!s.marks.good(i, [r] { return check(*r); })) ++bad;   // check() warns for each row left off; its answer is kept
    }
    NXLOG_I(kTag, "Co-op role: %zu rows (%zu session-bit, %zu waiting for a copy, %zu kept callers) checked at start, %zu left off",
            kRowCount, bits, kWaitCount, kKeepCount, bad);
}

bool answers_host(uint64_t site) {
    const Row* r = site_rows::find(kRows.data(), kRowCount, site);
    return r && st().marks.good(static_cast<size_t>(r - kRows.data()), [r] { return check(*r); });
}

void tick() {
    State& s = st();
    const bool open = link::in_session();
    if (s.was_open && !open) {
        s.marks.new_session();
        s.wait_since = {};
        s.wait_told = {};
    }
    s.was_open = open;
}

void reset() {
    State& s = st();
    s.marks.reset();
    s.wait_since = {};
    s.wait_told = {};
    s.was_open = false;
}

}  // namespace nxrt::games::pkp::coop::answers

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's history census lines (pkp_coop_census.h; logs only).
#include "core/pkp_coop_census.h"

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_schema.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::census {

namespace {

constexpr const char* kTag = "pkp";

// The entry sites (main offsets) and what their lines call them.
constexpr uint64_t kCompleterA = 0x8739f8;   // vt+0x4b8 of 0x327cf68 / 0x327e248: state 0xa
constexpr uint64_t kCompleterC = 0x85ec8c;   // vt+0x4b8 of 0x327d8d8: state 0xc
constexpr uint64_t kApply = 0x862ee0;        // vt+0x428: (obj, state, force, sender)
constexpr uint64_t kCropWrite = 0x1f21b8;    // m_cropHistory's only writer
constexpr uint64_t kHoneyClaim = 0x9a8fc8;   // (species, option index): the honey gift's claim
constexpr uint8_t kStateA = 0xa;

static_assert(schema::has_block(layout::kSaveCropHistory, layout::kCropHistoryBytes, 0), "m_cropHistory is the field table's");
static_assert(schema::has_block(layout::kSaveHoneyGift, layout::kHoneyGiftBytes, 0), "m_honeyItemHistory is the field table's");
static_assert(schema::has_block(layout::kSaveRelicWatched, 1, 0), "m_RelicCompleteEventWatchedFlag is the field table's");

constexpr double kWindow = 60.0;          // an entry site's line budget: kWindowLines per kWindow seconds
constexpr unsigned kWindowLines = 20;
constexpr double kWatchEvery = 0.5;
constexpr size_t kHeldMax = 16;

enum Slot : size_t { kSlotCompleterA, kSlotCompleterC, kSlotApply, kSlotCrop, kSlotHoney, kSlotCount };
constexpr const char* kSlotName[kSlotCount] = {"completer 0x8739f8", "completer 0x85ec8c", "apply 0x862ee0", "crop write 0x1f21b8",
                                               "honey claim 0x9a8fc8"};

struct Budget {
    double from = -1e9;
    unsigned lines = 0, skipped = 0;
};

// A completer's entry, its +0x51 read again the next frame.
struct After {
    Slot slot;
    uint64_t obj;
    int8_t before;
};

// An authority apply of state 0xa or below +0x51, waiting for its commit in the same call.
struct Held {
    uint64_t obj;
    uint8_t state, force, sender;
    int8_t before;
    uint64_t lr;
    bool committed = false;
};

struct Honey {
    bool pending = false;
    uint16_t species = 0;
    int32_t option = 0;
    std::array<uint8_t, layout::kHoneyGiftBytes> own{}, mirror{};
};

struct Watch {
    bool have = false;
    uint8_t relic = 0;
    std::vector<uint8_t> crop;
    std::array<uint8_t, layout::kHoneyGiftBytes> honey{}, honey_mirror{};
    bool mirror_have = false;
};

struct State {
    Budget budget[kSlotCount];
    std::vector<After> after;
    std::vector<Held> held;
    Honey honey;
    Watch watch;
    double watch_at = -1e9;
    bool in_session = false;
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }
bool visitor() { return (session_bits() & layout::kSessionVisitor) != 0; }
const char* role() { return link::is_authority() ? "authority" : "member"; }

// The line budget of a site; on a new window the count left out of the last one is said.
bool may_log(Slot slot, double now) {
    Budget& b = st().budget[slot];
    if (now - b.from >= kWindow) {
        if (b.skipped)
            NXLOG_I(kTag, "Co-op census: %s: %u lines left out in the last %.0f s", kSlotName[slot], b.skipped, kWindow);
        b = Budget{now, 0, 0};
    }
    if (b.lines >= kWindowLines) {
        ++b.skipped;
        return false;
    }
    ++b.lines;
    return true;
}

int8_t build_state(uint64_t obj) {
    return guest::ok(obj, layout::kBuildSlot + 1) ? guest::rd<int8_t>(obj + layout::kBuildState) : int8_t{-1};
}
unsigned build_slot(uint64_t obj) {
    return guest::ok(obj, layout::kBuildSlot + 1) ? guest::rd<uint8_t>(obj + layout::kBuildSlot) : 0xffu;
}

std::string hex(const uint8_t* p, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; ++i) out += journal::fmt("%02x", static_cast<unsigned>(p[i]));
    return out;
}

bool read_honey(uint64_t root, uint64_t off, std::array<uint8_t, layout::kHoneyGiftBytes>& out) {
    if (!root || !guest::ok(root + off, layout::kHoneyGiftBytes)) return false;
    std::memcpy(out.data(), reinterpret_cast<const void*>(root + off), layout::kHoneyGiftBytes);
    return true;
}

void on_completer(::Ctx* c, Slot slot) {
    const uint64_t obj = c->x[0];
    const int8_t before = build_state(obj);
    State& s = st();
    if (s.after.size() < kHeldMax) s.after.push_back(After{slot, obj, before});
    if (!may_log(slot, qpc::seconds())) return;
    NXLOG_I(kTag, "Co-op census: %s (%s, visitor %d, stage %u): building slot %u, build state %d before, caller 0x%llx", kSlotName[slot],
            role(), visitor() ? 1 : 0, static_cast<unsigned>(session::area_stage()), build_slot(obj), before,
            static_cast<unsigned long long>(c->x[30] - base()));
}

void on_apply(::Ctx* c) {
    if (!link::is_authority()) return;
    const uint64_t obj = c->x[0];
    const uint8_t state = static_cast<uint8_t>(c->x[1]);
    const int8_t before = build_state(obj);
    if (state != kStateA && !(before >= 0 && static_cast<int8_t>(state) < before)) return;
    State& s = st();
    if (s.held.size() >= kHeldMax) return;
    s.held.push_back(Held{obj, state, static_cast<uint8_t>(c->x[2]), static_cast<uint8_t>(c->x[3]), before, c->x[30] - base()});
}

void on_crop(::Ctx* c) {
    if (!may_log(kSlotCrop, qpc::seconds())) return;
    const uint64_t p6 = c->x[6];
    const int v6 = p6 && guest::ok(p6, 2) ? guest::rd<uint16_t>(p6) : -1;
    NXLOG_I(kTag, "Co-op census: crop history writer 0x1f21b8 (%s, visitor %d, stage %u): kind %u, id %u, *x6 %d, caller 0x%llx", role(),
            visitor() ? 1 : 0, static_cast<unsigned>(session::area_stage()), static_cast<unsigned>(c->x[1] & 0xffffffffu),
            static_cast<unsigned>(c->x[2] & 0xff), v6, static_cast<unsigned long long>(c->x[30] - base()));
}

void on_honey(::Ctx* c) {
    State& s = st();
    const uint64_t root = save_root();
    Honey& h = s.honey;
    h = Honey{};
    h.species = static_cast<uint16_t>(c->x[1]);
    h.option = static_cast<int32_t>(static_cast<uint32_t>(c->x[2]));
    const bool own = read_honey(root, layout::kSaveHoneyGift, h.own);
    const bool mirror = visitor() && read_honey(root, layout::kSaveHoneyGiftMirror, h.mirror);
    h.pending = true;
    if (!may_log(kSlotHoney, qpc::seconds())) return;
    NXLOG_I(kTag, "Co-op census: honey claim 0x9a8fc8 (%s, visitor %d, stage %u): species %u, option %d; own record %s, mirror %s; "
            "caller 0x%llx", role(), visitor() ? 1 : 0, static_cast<unsigned>(session::area_stage()), static_cast<unsigned>(h.species),
            h.option, own ? hex(h.own.data(), h.own.size()).c_str() : "-", mirror ? hex(h.mirror.data(), h.mirror.size()).c_str() : "-",
            static_cast<unsigned long long>(c->x[30] - base()));
}

// The frame after: the completers' +0x51, the applies not committed, the honey record after the claim.
void settle() {
    State& s = st();
    for (const After& a : s.after)
        journal::Rec(journal::Area::Sync, "census completer")
            .in("%s slot %u", kSlotName[a.slot], build_slot(a.obj))
            .out("build state %d -> %d (%s, visitor %d)", a.before, build_state(a.obj), role(), visitor() ? 1 : 0);
    s.after.clear();
    for (const Held& h : s.held) {
        const char* verdict = h.committed ? "committed (SetBuildState ran)" : "not committed: the apply refused it";
        NXLOG_I(kTag, "Co-op census: the authority's apply 0x862ee0 of state 0x%x from m%u (force %u, caller 0x%llx): building slot %u, "
                "build state %d before, %d now: %s", static_cast<unsigned>(h.state), static_cast<unsigned>(h.sender),
                static_cast<unsigned>(h.force), static_cast<unsigned long long>(h.lr), build_slot(h.obj), h.before, build_state(h.obj),
                verdict);
        journal::Rec r(journal::Area::Sync, "census apply");
        r.in("state 0x%x from m%u force %u before %d", static_cast<unsigned>(h.state), static_cast<unsigned>(h.sender),
             static_cast<unsigned>(h.force), h.before);
        if (h.committed) r.out("committed");
        else r.refused("not committed");
    }
    s.held.clear();
    if (s.honey.pending) {
        Honey& h = s.honey;
        h.pending = false;
        const uint64_t root = save_root();
        std::array<uint8_t, layout::kHoneyGiftBytes> own{}, mirror{};
        const bool o = read_honey(root, layout::kSaveHoneyGift, own);
        const bool m = visitor() && read_honey(root, layout::kSaveHoneyGiftMirror, mirror);
        NXLOG_I(kTag, "Co-op census: after the honey claim (species %u, option %d, %s): own record %s -> %s, mirror %s -> %s",
                static_cast<unsigned>(h.species), h.option, role(), hex(h.own.data(), h.own.size()).c_str(),
                o ? hex(own.data(), own.size()).c_str() : "-", hex(h.mirror.data(), h.mirror.size()).c_str(),
                m ? hex(mirror.data(), mirror.size()).c_str() : "-");
    }
}

// The watched rows: a baseline at the session's first look, then every change.
void watch(double now) {
    State& s = st();
    if (now - s.watch_at < kWatchEvery) return;
    s.watch_at = now;
    const uint64_t root = save_root();
    if (!root || !guest::ok(root + layout::kSaveCropHistory, layout::kCropHistoryBytes) || !guest::ok(root + layout::kSaveRelicWatched, 1))
        return;
    Watch& w = s.watch;
    const uint8_t relic = guest::rd<uint8_t>(root + layout::kSaveRelicWatched);
    const uint8_t* crop = reinterpret_cast<const uint8_t*>(root + layout::kSaveCropHistory);
    std::array<uint8_t, layout::kHoneyGiftBytes> honey{}, mirror{};
    read_honey(root, layout::kSaveHoneyGift, honey);
    const bool mirror_have = visitor() && read_honey(root, layout::kSaveHoneyGiftMirror, mirror);
    const unsigned stage = session::area_stage();
    if (!w.have) {
        size_t set = 0;
        for (size_t i = 0; i < layout::kCropHistoryBytes; ++i) set += crop[i] != 0;
        NXLOG_I(kTag, "Co-op census: baseline here (%s, visitor %d, stage %u): relic-complete flag %u, crop history %zu non-zero bytes, "
                "honey record %s, mirror %s", role(), visitor() ? 1 : 0, stage, static_cast<unsigned>(relic), set,
                hex(honey.data(), honey.size()).c_str(), mirror_have ? hex(mirror.data(), mirror.size()).c_str() : "-");
    } else {
        if (relic != w.relic)
            NXLOG_I(kTag, "Co-op census: the relic-complete flag changed here (%s, visitor %d, stage %u): %u -> %u", role(),
                    visitor() ? 1 : 0, stage, static_cast<unsigned>(w.relic), static_cast<unsigned>(relic));
        if (std::memcmp(w.crop.data(), crop, layout::kCropHistoryBytes)) {
            std::string at;
            size_t n = 0;
            for (size_t i = 0; i < layout::kCropHistoryBytes; ++i) {
                if (w.crop[i] == crop[i]) continue;
                if (++n <= 8) at += journal::fmt(" [0x%zx] %02x->%02x", i, static_cast<unsigned>(w.crop[i]), static_cast<unsigned>(crop[i]));
            }
            NXLOG_I(kTag, "Co-op census: the crop history changed here (%s, visitor %d, stage %u): %zu bytes:%s%s", role(), visitor() ? 1 : 0,
                    stage, n, at.c_str(), n > 8 ? " ..." : "");
        }
        if (honey != w.honey)
            NXLOG_I(kTag, "Co-op census: the honey record changed here (%s, visitor %d, stage %u): %s -> %s", role(), visitor() ? 1 : 0,
                    stage, hex(w.honey.data(), w.honey.size()).c_str(), hex(honey.data(), honey.size()).c_str());
        if (mirror_have && w.mirror_have && mirror != w.honey_mirror)
            NXLOG_I(kTag, "Co-op census: the honey record's mirror changed here (member, stage %u): %s -> %s", stage,
                    hex(w.honey_mirror.data(), w.honey_mirror.size()).c_str(), hex(mirror.data(), mirror.size()).c_str());
    }
    w.have = true;
    w.relic = relic;
    w.crop.assign(crop, crop + layout::kCropHistoryBytes);
    w.honey = honey;
    w.honey_mirror = mirror;
    w.mirror_have = mirror_have;
}

}  // namespace

int on_site(::Ctx* c, uint64_t site) {
    if (!link::in_session()) return 0;
    switch (site) {
        case kCompleterA: on_completer(c, kSlotCompleterA); break;
        case kCompleterC: on_completer(c, kSlotCompleterC); break;
        case kApply: on_apply(c); break;
        case kCropWrite: on_crop(c); break;
        case kHoneyClaim: on_honey(c); break;
        default: break;
    }
    return 0;
}

void on_commit(::Ctx* c) {
    State& s = st();
    const uint64_t obj = c->x[0];
    const uint8_t state = static_cast<uint8_t>(c->x[1]);
    for (Held& h : s.held)
        if (h.obj == obj && h.state == state) h.committed = true;
}

void tick(::Ctx*, bool) {
    State& s = st();
    if (!link::in_session()) {
        if (s.in_session) s = State{};
        return;
    }
    s.in_session = true;
    settle();
    if (local_player()) watch(qpc::seconds());
}

void on_session_change(bool, bool) { st() = State{}; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::census

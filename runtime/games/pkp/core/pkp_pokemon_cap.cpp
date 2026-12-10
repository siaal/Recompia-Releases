// SPDX-License-Identifier: GPL-3.0-or-later
// Resident limit and active-appearance budget of the game v2.0.1a (gameplay mod pokemon_cap_50; the registry installs it only while on).
// Ported from the Eglantine cap's default (non-staged) behavior. The game has 64 actor slots, but past about 50 live creatures a new arrival
// keeps working without a drawn model (#745: the 51st and 52nd live creatures stayed invisible), so every limit stops at 50.
// #1203: 50 is a count, but the limit is engine heap bytes: a heavy set of species fails below it. A motion pack's bind 0x72cd40 (from
// 0x8d11c0, run for the pack's first user only, which counts the user even when the bind failed, so the pack stays unbound, never
// retried, until all its users are gone) returns silently when an allocation is null. Midhooks on the null checks after those
// allocations lower the objects and active budgets to the live actor count, so no further creature is admitted into a full heap.
#include "core/pkp_pokemon_cap.h"
#include "core/pkp_resident_census.h"

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "core/pkp_guest.h"
#include "core/pkp_settings.h"
#include "core/pkp_site_check.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp {
namespace {

constexpr std::uint64_t kPokemonParamsRoot = 0x36ca678;  // global in main: -> holder; holder+0x20 -> resident parameter object
constexpr std::uint64_t kParamsLink = 0x20;
constexpr std::uint64_t kLivingOffset = 0x4bc;
constexpr std::uint64_t kObjectsOffset = 0x4c0;
constexpr std::uint64_t kActiveField = 0;    // [holder+0]: active budget block
constexpr std::uint64_t kActiveBudget = 0xc; // u32, original 30
constexpr std::uint32_t kOriginalLiving = 25;
constexpr std::uint32_t kOriginalObjects = 30;
constexpr std::uint32_t kPoolSize = 64;
constexpr std::uint32_t kMaximumLiving = 64;
constexpr std::uint32_t kVisitorHeadroom = 14; // visitor slots above the residents while they fit under kDrawLimit
// Live creature actors that still get a drawn model (#745). Likely a per-species engine memory pool for motions, sized before our first
// frame, so it is not raised; objects, the active budget and the residents all stop here.
constexpr std::uint32_t kDrawLimit = 50;

// The motion pack bind 0x72cd40's null checks (midhooks, before the `cbz x0`; x19 = the motion entry, x24 = the sub-motion slot).
// Each allocation's size is in x2 before the call only (caller-saved), so it is not logged.
constexpr HookSite kBindSites[] = {
    {0x72cda4, 0xb4001a60u, false},   // cbz x0, 0x72d0f0 after bl 0x1fdd220 (the motion buffer; null: return 0)
    {0x72cdb0, 0xb4000340u, false},   // cbz x0, 0x72ce18 after bl 0x1ff94f4 (its handle; null: buffer freed, return 0)
    {0x72d040, 0xb4000360u, false},   // cbz x0, 0x72d0ac after bl 0x1fdd220 (a sub-motion buffer; null: slot left 0)
    {0x72d04c, 0xb4000360u, false},   // cbz x0, 0x72d0b8 after bl 0x1ff94f4 (its handle; null: buffer freed, slot left 0)
};
constexpr std::size_t kBindSiteCount = sizeof(kBindSites) / sizeof(kBindSites[0]);
constexpr const char* kBindStep[kBindSiteCount] = {"motion buffer", "motion handle", "sub-motion buffer", "sub-motion handle"};
constexpr bool kBindSub[kBindSiteCount] = {false, false, true, true};
constexpr std::uint64_t kBindSavedCallerX19 = 0x58;   // 0x72cd40 keeps the caller's x19 at [x29 + 0x58]: 0x8d11c0's pack set
constexpr std::uint64_t kPackList = 0x35619e8;        // global: -> list; +0x18 entries, +0x20 u16 capacity
constexpr std::uint64_t kPackEntries = 0x18, kPackCapacity = 0x20;   // entry -> {u64 set, i32 pack number (bit 31: free)}
constexpr std::uint64_t kSetMotionCount = 0xd0, kSetUsers = 0x1074;   // set +0xc8: its motion entries (u64 each)
constexpr std::uint64_t kEntryDesc = 8;                // motion entry +8: its descriptor
constexpr std::uint64_t kDescFileIds[3] = {0x26, 0x28, 0x2a};             // u16 each, >> 4: the ids 0x70f2cc names the file by
constexpr std::uint64_t kDescSubIds[4] = {0x40, 0x3e, 0x22, 0x42};        // u8: sub-motion slot 0..3's id (1..99)
constexpr std::uint32_t kBindLogFull = 16;            // failures logged in full per session, then every kBindLogEvery-th
constexpr std::uint32_t kBindLogEvery = 64;
// A budget hold ends when the actor count drops below the count it was set at, or after this long (a failure renews it).
constexpr double kHoldSeconds = 600.0;
constexpr std::uint32_t kHoldWritesLogged = 8;        // budget writes logged per hold (the game could write the fields back)

struct State {
    std::uint64_t base = 0;
    std::uint64_t params = 0;
    std::uint64_t active_block = 0;
    std::uint32_t requested = 31;
    bool limits_reported = false;
    bool active_reported = false;
    bool warned_layout = false;
    bool warned_active = false;
    // Bind failure hooks (game thread for the frame; the hooks run on whichever thread binds a pack).
    HookSet* hooks = nullptr;
    std::uint32_t ids[kBindSiteCount] = {};
    bool sites_checked = false;
    std::uint32_t hold = 0;           // 0: none; else the objects/active ceiling
    std::uint32_t hold_live = 0;      // live actors when it was set; fewer releases it
    double hold_since = 0, hold_until = 0;
    std::uint32_t hold_writes = 0;
    bool after_hold = false;          // log the writes that raise the budgets again
};
State g;

// Written by the bind hooks.
struct Shared {
    std::atomic<bool> armed{false};
    std::atomic<bool> pending{false};
    std::atomic<std::uint32_t> failed_live{0};
    std::atomic<std::uint32_t> failures{0};
    std::atomic<std::uint32_t> objects{0}, active{0};   // last budgets the frame read, for the failure line
};
Shared sh;

void reset_shared() {
    sh.armed.store(false);
    sh.pending.store(false);
    sh.failed_live.store(0);
    sh.failures.store(0);
    sh.objects.store(0);
    sh.active.store(0);
}

std::uint64_t rd64(std::uint64_t a) { return guest::ok(a, 8) ? guest::rd<std::uint64_t>(a) : 0; }

// The pack number whose list entry holds set, or -1.
std::int32_t pack_of(std::uint64_t set) {
    const auto list = rd64(g.base + kPackList);
    if (!set || !guest::ok(list, kPackCapacity + 2)) return -1;
    const auto entries = guest::rd<std::uint64_t>(list + kPackEntries);
    const std::uint32_t cap = guest::rd<std::uint16_t>(list + kPackCapacity);
    if (!guest::ok(entries, std::uint64_t{cap} * 8)) return -1;
    for (std::uint32_t i = 0; i < cap; ++i) {
        const auto e = guest::rd<std::uint64_t>(entries + std::uint64_t{i} * 8);
        if (!guest::ok(e, 12) || guest::rd<std::uint64_t>(e) != set) continue;
        const auto id = guest::rd<std::int32_t>(e + 8);
        return id < 0 ? -1 : id;
    }
    return -1;
}

int bind_failed(::Ctx* c, std::uint64_t, void* user) {
    if (c->x[0] || !sh.armed.load(std::memory_order_acquire)) return 0;   // allocated: the game's own path, untouched
    const auto step = reinterpret_cast<std::uintptr_t>(user);
    if (step >= kBindSiteCount) return 0;
    const std::uint32_t live = resident_census::live(g.base);
    if (live) {
        std::uint32_t prev = sh.failed_live.load();
        while ((!prev || live < prev) && !sh.failed_live.compare_exchange_weak(prev, live)) {}
    }
    sh.pending.store(true, std::memory_order_release);
    const std::uint32_t n = sh.failures.fetch_add(1) + 1;
    if (n > kBindLogFull && n % kBindLogEvery) return 0;
    const std::uint64_t entry = c->x[19];
    const std::uint64_t set = rd64(c->x[29] + kBindSavedCallerX19);
    const std::uint64_t desc = rd64(entry + kEntryDesc);
    std::uint32_t file[3] = {}, sub_id = 0;
    if (guest::ok(desc, 0x44)) {
        for (int i = 0; i < 3; ++i) file[i] = guest::rd<std::uint16_t>(desc + kDescFileIds[i]) >> 4;
        if (kBindSub[step] && c->x[24] < 4) sub_id = guest::rd<std::uint8_t>(desc + kDescSubIds[c->x[24]]);
    }
    const bool set_ok = guest::ok(set, kSetUsers + 2);
    NXLOG_W("pkp", "creature cap: motion bind failed (%s allocation null): pack %d set %llx users %u motions %u entry %llx "
            "file ids %u/%u/%u slot %d sub id %u; live actors %u, objects budget %u, active budget %u; failure %u "
            "(%s; the pack keeps no motion until all its users are gone, #1203)",
            kBindStep[step], pack_of(set), static_cast<unsigned long long>(set),
            set_ok ? guest::rd<std::uint16_t>(set + kSetUsers) : 0u,
            set_ok ? guest::rd<std::uint32_t>(set + kSetMotionCount) : 0u, static_cast<unsigned long long>(entry),
            file[0], file[1], file[2], kBindSub[step] ? static_cast<int>(c->x[24]) : -1, sub_id, live,
            sh.objects.load(), sh.active.load(), n,
            n > kBindLogFull ? "logging every 64th from here" : "engine heap full");
    return 0;
}

// Once main runs: every bind site as expected arms the hooks; else they are removed and the cap works by count alone.
void check_sites() {
    g.sites_checked = true;
    if (!g.hooks) return;
    std::uint32_t word = 0;
    if (const HookSite* bad = first_bad_site(g.base, kBindSites, kBindSiteCount, &word)) {
        for (auto& id : g.ids) {
            if (id) g.hooks->remove(id);
            id = 0;
        }
        NXLOG_W("pkp", "creature cap: motion bind check off: main+0x%llx is not the expected hook site (word %08x, expected %08x; %s)",
                static_cast<unsigned long long>(bad->site), word, bad->word,
                site_missing_from_lift(*bad, word) ? "pkp.exe was linked before this site: Set up again relinks it"
                                                   : "another game version");
        return;
    }
    sh.armed.store(true, std::memory_order_release);
    NXLOG_I("pkp", "creature cap: motion bind check on (%zu sites in 0x72cd40): a failed allocation holds the budgets at the live count",
            kBindSiteCount);
}

// A bind failure lowers the ceiling to the live count (never raises a hold); the hold ends when the count drops or the deadline passes.
void update_hold(std::uint32_t objects) {
    const double now = qpc::seconds();
    if (sh.pending.exchange(false, std::memory_order_acquire)) {
        std::uint32_t live = sh.failed_live.exchange(0);
        if (!live) live = std::min(objects, kDrawLimit);   // pool unreadable: hold at the current budget
        const std::uint32_t ceiling = std::max(live, kOriginalObjects);   // below the game's own 30 is the game's design, not ours
        if (!g.hold || ceiling < g.hold) {
            NXLOG_W("pkp", "creature cap: engine heap full at %u live actors: objects/active budgets held at %u (objects now %u, active %u) "
                    "until fewer than %u actors are live or %.0f s pass",
                    live, ceiling, objects, sh.active.load(), live, kHoldSeconds);
            if (!g.hold) g.hold_since = now;
            g.hold = ceiling;
            g.hold_live = live;
            g.hold_writes = 0;
        }
        g.hold_until = now + kHoldSeconds;
    }
    if (!g.hold) return;
    const std::uint32_t live = resident_census::live(g.base);
    const char* why = live && live < g.hold_live ? "the actor count dropped" : now >= g.hold_until ? "the deadline passed" : nullptr;
    if (!why) return;
    NXLOG_I("pkp", "creature cap: budget hold at %u released (%s: live actors %u, held %.0f s, %u bind failures this session); "
            "budgets go back to the normal target", g.hold, why, live, now - g.hold_since, sh.failures.load());
    g.hold = 0;
    g.hold_live = 0;
    g.after_hold = true;
    g.hold_writes = 0;
}

bool log_hold_write() { return (g.hold || g.after_hold) && g.hold_writes++ < kHoldWritesLogged; }

void game_frame(::Ctx*) {
    if (!g.base) return;
    if (!g.sites_checked) check_sites();
    resident_census::tick();

    // Pointers are guest-mapped addresses, not native process offsets.
    const auto global = g.base + kPokemonParamsRoot;
    if (!guest::ok(global, sizeof(std::uint64_t))) return;
    const auto holder = guest::rd<std::uint64_t>(global);
    if (!guest::ok(holder, kParamsLink + sizeof(std::uint64_t))) return;
    const auto params = guest::rd<std::uint64_t>(holder + kParamsLink);
    if (!guest::ok(params, kObjectsOffset + sizeof(std::uint32_t))) return;

    if (params != g.params) {
        g.params = params;
        g.limits_reported = false;
        g.warned_layout = false;
    }

    const auto living = guest::rd<std::uint32_t>(params + kLivingOffset);
    const auto objects = guest::rd<std::uint32_t>(params + kObjectsOffset);
    // Never interpret an unknown layout or not-yet-initialized parameter as a cap.
    if (living < kOriginalLiving || living > kMaximumLiving ||
        objects < kOriginalObjects || objects > kPoolSize) {
        if ((living || objects) && !g.warned_layout) {
            NXLOG_W("pkp", "creature cap: unexpected limits %u living / %u objects; untouched",
                    living, objects);
            g.warned_layout = true;
        }
        return;
    }

    sh.objects.store(objects, std::memory_order_relaxed);
    update_hold(objects);

    // Eglantine's parameter forcing with object headroom bounded by the pool:
    // never lower a previously admitted population during the same session, except under a bind failure hold (#1203).
    const auto target_living = std::max(std::min(g.requested, kDrawLimit), living);
    const auto desired_objects = std::max(objects, target_living + kVisitorHeadroom);
    auto target_objects = std::max(objects, std::min(kDrawLimit, desired_objects));
    if (g.hold) target_objects = std::min(target_objects, g.hold);
    if (living != target_living)
        guest::wr<std::uint32_t>(params + kLivingOffset, target_living);
    if (objects != target_objects) {
        guest::wr<std::uint32_t>(params + kObjectsOffset, target_objects);
        if (log_hold_write())
            NXLOG_I("pkp", "creature cap: objects budget %u -> %u (%s)", objects, target_objects,
                    g.hold ? "bind failure hold" : "hold released");
    }
    if (!g.limits_reported) {
        NXLOG_I("pkp", "creature cap: applied %u living / %u objects (previous %u/%u; drawn at most 50 of the 64 slots)",
                target_living, target_objects, living, objects);
        g.limits_reported = true;
    }

    // The separate active-appearance budget: the original 30-budget keeper parks excess actors out of the scene.
    const auto block = guest::rd<std::uint64_t>(holder + kActiveField);
    if (block != g.active_block) {
        g.active_block = block;
        g.active_reported = false;
        g.warned_active = false;
    }
    if (!guest::ok(block, kActiveBudget + sizeof(std::uint32_t))) return;
    const auto active = guest::rd<std::uint32_t>(block + kActiveBudget);
    if (active == 0 || active > kPoolSize) {
        if (active && !g.warned_active) {
            NXLOG_W("pkp", "creature cap: unexpected active budget %u; untouched", active);
            g.warned_active = true;
        }
        return;
    }
    sh.active.store(active, std::memory_order_relaxed);
    auto target_active = std::max(active, std::min(kDrawLimit, target_objects));
    if (g.hold) target_active = std::min(target_active, g.hold);
    if (active != target_active) {
        guest::wr<std::uint32_t>(block + kActiveBudget, target_active);
        if (log_hold_write())
            NXLOG_I("pkp", "creature cap: active budget %u -> %u (%s)", active, target_active,
                    g.hold ? "bind failure hold" : "hold released");
    }
    if (!g.hold && objects == target_objects && active == target_active) g.after_hold = false;
    if (!g.active_reported) {
        NXLOG_I("pkp", "creature cap: active budget %u -> %u (drawn at most 50)",
                active, target_active);
        g.active_reported = true;
    }
}

void install(const FeatureInstall& in) {
    g = {};
    reset_shared();
    g.base = in.base;
    g.requested = static_cast<std::uint32_t>(settings::get_int(settings::Key::PokemonCapLimit));
    g.hooks = &in.hooks;
    for (std::size_t i = 0; i < kBindSiteCount; ++i)
        g.ids[i] = in.hooks.add_mid(in.base + kBindSites[i].site, &bind_failed, reinterpret_cast<void*>(i));
    resident_census::start(in.base);
    NXLOG_I("pkp", "creature cap: requested %u living (physical actor pool: 64, drawn at most %u)", g.requested, kDrawLimit);
}

void remove() {   // the registry has removed the hooks
    resident_census::stop();
    reset_shared();
    g = {};
}

} // namespace

const Feature kPokemonCapFeature = {
    .name = "pokemon_cap",
    .install = &install,
    .remove = &remove,
    .game_frame = &game_frame,
};

} // namespace nxrt::games::pkp

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the one-time shop rows' repair (pkp_coop_internal.h purchases::repair; RE: modding-docs coop-v2/
// sync-overhaul/KIT-PRESENCE-RE.md). A save can hold a one-time row (LINKDATA #70: a stock, not a daily lineup row, so the restock
// 0x632380 never refills it) whose stock is spent while what it sold is nowhere: a member's kit lost with the purchase log the 0.21.0
// file format replaced (issue #1069), a kit the host's replay never placed, a recipe a write-back lost. The shop then shows it sold
// out for good: a softlock when it is the story's kit. The save's own state decides, not the purchase log (the lost purchase is not
// in it):
//   a kit        the five home rows 525 / 734 / 1029 / 1219 / 1828, each only in its own area (the walk reads the loaded stage):
//                sold out (the authority's own record, save root + 0x6ae708 + entry * 8, +2 the stock left is 0; the bought bit is
//                not asked: a member's buy the host never gave left it clear) and nowhere: the walk of the placed objects read the
//                stage, no building object of the kit's object id or the finished building's stands, the history bits of both
//                building rows are clear (unlocks::building_built), and no purchase of the entry waits in the purchase log (pending,
//                parked or a check of this player's own buy). A row whose condition (#74) does not hold yet stays hidden at stock 1;
//   a recipe     (category 0x0f) sold out and bought here (+1 bit 1; +6 u16 and a stock of 0 also mark rows never set up), its recipe not known
//                (the item's +0xc recipe id, kRecipeKnown);
//   other rows   (a bag item, a recipe set, an upgrade) are not decided here: a bag item may have been used up, so the save cannot
//                tell it was lost (the purchases' own-buy check covers them live, pkp_coop_purchases.cpp).
// Repair: the stock left is written back to 1 (the authority's own record, as pkp_coop_stock.cpp writes a member's take; its next
// look sends it to every member), so the game's own buy runs again: it places the kit, sets the bought bit and raises its events.
// A wrong "nowhere" puts the row on sale once more, never a second kit by itself (duplicates over a softlock). Each row is put back
// at most once per run of this process, and only kAfter seconds after an area entry settled, at a safe moment, on the acting
// authority, in a session (the log must be read to tell a pending purchase), off Cloud Island (its shop uses another record). Every
// decision is a "save repair" journal line with what was read.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include <bitset>
#include <cstdint>
#include <string>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::purchases::repair {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kAfter = 10.0;               // seconds after the area settled (the repairs' 8, and the kit's placement had its turn)
constexpr uint32_t kEntryMax = 0x7ff;
constexpr uint64_t kShopRecords = 0x6ae708;   // save root + entry * 8: +1 flags, +2 u8 stock left, +6 u16 the stock it was filled with
constexpr uint8_t kBoughtBit = 0x02;
constexpr uint64_t kItemCategory = 0x3a;
constexpr uint8_t kCategoryRecipe = 0x0f;
constexpr uint16_t kKitEntries[] = {525, 734, 1029, 1219, 1828};   // the kits' home rows (LINKDATA #70, verified data)

struct State {
    bool settled = false;
    bool due = false;
    uint8_t due_stage = 0;
    double due_at = 0.0;
    std::bitset<kEntryMax + 1> restocked;   // put back on sale in this run
};
State& st() {
    static State s;
    return s;
}

uint8_t category(::Ctx* c, uint32_t item) {
    const uint64_t rec = item ? items::record(c, base(), item) : 0;
    return rec && guest::ok(rec + kItemCategory, 1) ? guest::rd<uint8_t>(rec + kItemCategory) : 0;
}

int recipe_known(::Ctx* c, uint64_t root, uint32_t item) {
    const uint32_t id = world::item_payload(c, item);
    const uint64_t at = root + layout::kSaveRecipes + uint64_t{id} * layout::kRecipeSize;
    if (!id || id > layout::kRecipeMax || !guest::ok(at, layout::kRecipeSize)) return -1;
    return guest::rd<uint8_t>(at + layout::kRecipeFlags) & layout::kRecipeKnown ? 1 : 0;
}

const char* busy(::Ctx* c, bool in_game) {
    if (talk::talking()) return "a talk";
    if (travel::moving()) return "a group move";
    if (contents::current_event(c)) return "an event";
    return session::walk_block(in_game);
}

void restock(uint64_t rec, uint16_t entry, uint32_t item, const char* what) {
    State& s = st();
    guest::wr<uint8_t>(rec + 2, 1);
    s.restocked.set(entry);
    const bool held = guest::rd<uint8_t>(rec + 2) == 1;
    journal::Rec(journal::Area::Sync, "save repair")
        .in("one-time shop entry %u (item %u) sold out, %s", entry, item, what)
        .out("its stock left written back to 1: the row is on sale again (the stock's next look sends it to the members)")
        .expect("the stock reads 1")
        .ok(held);
    NXLOG_W(kTag, "Co-op purchases: repair: one-time shop entry %u (item %u) was sold out but %s; put back on sale (stock 1)", entry, item,
            what);
}

// A kit row sold out in its home area (here): put back unless something says it was delivered. A kit row is tested on its stock
// alone: a member's buy the host never gave left the host's bought bit clear, and +6 is written by the lineup's 0x5bdcd4 only.
// Stock 1 on a row whose own condition (#74) does not hold yet shows nothing (the row stays hidden): no harm.
bool kit_row(::Ctx* c, uint64_t rec, uint16_t e, const world::ShopRow& row, const world::Kit& kit, uint8_t here) {
    const uint8_t flags = guest::rd<uint8_t>(rec + 1);
    const world::KitScan scan = world::kit_scan(kit);
    const bool built = unlocks::building_built(kit.building) || unlocks::building_built(kit.done_building);
    const bool waiting = undelivered(e);
    const std::string read = journal::fmt(
        "area %u: %u building objects of %u nodes, kit objects %u (object %u), finished building objects %u (object %u), building "
        "%u/%u built %s, a purchase waiting in the log %s, flags 0x%02x",
        here, scan.buildings, scan.nodes, scan.kits, kit.object, scan.done, kit.done_object, kit.building, kit.done_building,
        built ? "yes" : "no", waiting ? "yes" : "no", flags);
    const char* why = !scan.valid || !scan.nodes ? "the placed objects could not be read"
                      : scan.kits                ? "its kit stands"
                      : scan.done                ? "its finished building stands"
                      : built                    ? "its building was built"
                      : waiting                  ? "its purchase waits in the log"
                                                 : nullptr;
    if (why) {
        NXLOG_I(kTag, "Co-op purchases: repair: kit shop entry %u (item %u) sold out, left: %s (%s)", e, row.item, why, read.c_str());
        return false;
    }
    restock(rec, e, row.item, journal::fmt("its kit is nowhere (%s)", read.c_str()).c_str());
    return true;
}

void sweep(::Ctx* c, uint64_t root, uint8_t here) {
    const uint64_t recs = root + kShopRecords;
    if (!guest::ok(recs, (kEntryMax + 1) * 8)) return;
    uint32_t kits = 0, recipes = 0, put_back = 0;
    for (const uint16_t e : kKitEntries) {   // the kits first: the softlock
        const uint64_t rec = recs + uint64_t{e} * 8;
        const world::ShopRow row = world::shop_row(c, e);
        world::Kit kit;
        if (!row.valid || !row.stock || row.daily || !world::kit_of(c, row.item, &kit)) {
            NXLOG_W(kTag, "Co-op purchases: repair: kit shop entry %u is not a kit row here (row %s, item %u)", e,
                    row.valid ? "read" : "not read", row.item);
            continue;
        }
        if (row.area != here || kit.area != here) continue;
        ++kits;
        const uint8_t left = guest::rd<uint8_t>(rec + 2);
        if (left) {
            NXLOG_I(kTag, "Co-op purchases: repair: kit shop entry %u (area %u) on sale (stock %u)", e, here, left);
            continue;
        }
        if (st().restocked.test(e)) {
            NXLOG_I(kTag, "Co-op purchases: repair: kit shop entry %u sold out again after this run put it back once; left", e);
            continue;
        }
        put_back += kit_row(c, rec, e, row, kit, here);
    }
    for (uint16_t e = 1; e <= kEntryMax; ++e) {   // recipes: spent (bought here or offered) and not known
        const uint64_t rec = recs + uint64_t{e} * 8;
        if (guest::rd<uint8_t>(rec + 2) || st().restocked.test(e)) continue;   // cheap first: on sale, or put back already
        const uint8_t flags = guest::rd<uint8_t>(rec + 1);
        const uint16_t filled = guest::rd<uint16_t>(rec + 6);
        // Bought here only: +6 is 0xffff on a row never filled and the stock left 0 on a row never set up (issue #1069's 0.22.3 log
        // put about twenty such rows on sale), so neither tells a spent row.
        if (!(flags & kBoughtBit)) continue;
        const world::ShopRow row = world::shop_row(c, e);
        if (!row.valid || !row.stock || row.daily || category(c, row.item) != kCategoryRecipe) continue;
        ++recipes;
        if (recipe_known(c, root, row.item) != 0) continue;
        restock(rec, e, row.item,
                journal::fmt("its recipe %u is not known (flags 0x%02x, filled with %u)", world::item_payload(c, row.item), flags, filled)
                    .c_str());
        ++put_back;
    }
    NXLOG_I(kTag, "Co-op purchases: repair: area %u: %u kit rows of this area, %u spent recipe rows looked at, %u put back on sale", here, kits,
            recipes, put_back);
    if (put_back) notice::post(strings::get(base(), strings::Str::CoopBuyRestocked));
}

}  // namespace

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c) return;
    const uint8_t here = session::area_stage();
    const bool settled = session::area_settled(in_game);
    if (settled && !s.settled) {
        s.due = true;
        s.due_stage = here;
        s.due_at = qpc::seconds() + kAfter;
    }
    s.settled = settled;
    if (s.due && (!settled || here != s.due_stage)) s.due = false;   // the next entry checks again
    if (!s.due || qpc::seconds() < s.due_at || entry::in_trip() || !local_player() || !link::in_session() || !link::is_authority() ||
        !log_taken() || here == layout::kStageCloudIsland || busy(c, in_game))
        return;
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (!root) return;
    s.due = false;
    sweep(c, root, here);
}

void recheck() {
    State& s = st();
    s.settled = false;   // the next settled frame is an edge again
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::purchases::repair

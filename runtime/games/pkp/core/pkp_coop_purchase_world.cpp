// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: what the shared shop purchases (pkp_coop_purchases.cpp) need to know about the world for a purchase the game does not put
// in the bag but places in the world next to the buyer (the place class: the five rebuilding kits, shop entries 525, 734, 1029, 1219,
// 1828 and the relocation rows of kit 326).
//   kIsPlaced(item)  0x787b80: true for a category 2 item whose object belongs to a building definition of kind 3; the grant then calls
//                    0xe88ec8 -> 0x78b740, which places the object next to the LOCAL player (no stage test) on the process that holds
//                    the world, and does nothing on a Link Play visitor. 0x78b740 answers true whatever the block write then did.
//   The delivery proof: placing a kit registers a cabinet record (save root + kCabinetRecords: 0x610 records of 0x10 bytes, the
//   occupied flag in byte +0xe). A kit is "there" when a record that was free before the grant is occupied after it. Only the 164 kit
//   (type 3, from a player's log) is known to register one; the other four are assumed to.
//   The shop row (LINKDATA #70, registry slot +0x230, 0x24 byte rows): u8 +0x22 is the area the row belongs to, which is the stage the
//   kit's building stands in.
//   Where it is placed (census B-S06): 0x78b740 asks 0x84f64(actor, &out) for the local player's cell (u32 x | y << 16, u16 z at
//   x29 + 0x18 / + 0x1c, read back at 0x78b808 and 0x78b81c, which makes the 48-bit cell 0x788b50 adds the facing offset to). The buyer's
//   own cell is read by the same call on its process when it buys and travels with the purchase (the Purchase message, the log); the
//   host's replay arms it for the one grant call, and the midhook 0x78b808 writes it over what 0x84f64 left: the kit goes next to the
//   buyer, not next to the host's player. Armed only when the buyer was in the kit's stage; else the game's own cell (the host's player).
//   0x78b740 tries that one cell only (0x788b50 adds the facing offset, 0x2041bc tests it once): a cell the game refuses stays refused
//   on every retry, so the replay falls back to the game's own cell after a refusal (pkp_coop_purchases.cpp).
//   Is a kit there (modding-docs coop-v2/sync-overhaul/KIT-PRESENCE-RE.md): the placed-object map [main+0x35616f0] (libc++ std::map
//   keyed by the packed cell: begin +0x46c8, end node +0x46d0 whose left is the root, size +0x46d8; a node +0 left, +8 right, +0x10
//   parent, +0x20 key, +0x28 the object; 0x7716c0 walks it) holds every placed object of the loaded stage, a building kit too (the
//   host's apply of a member's kit start, 0x221d00, finds the kit there by its cell). A building object is one of the three building
//   classes (vtables main + 0x327cf68 / 0x327d8d8 / 0x327e248); its vt+0x260 is 0x9d06d0 in all three, u16 +0x1e: the object id the
//   kit item names (item record u32 +0xc; vt+0x5a8 maps it to the building row through 0x788340). The five kits and the buildings they
//   become are rows 1..10 of LINKDATA #51 (kKits). A kit counts as there while a building object of its object id or of the finished
//   building's stands in the stage; the finished building's history bit (unlocks::building_built) says it was built.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

#include <cstdio>
#include <string>
#include <vector>

namespace nxrt::games::pkp::coop::purchases::world {

namespace {

constexpr uint64_t kIsPlaced = 0x787b80;        // (item) -> 1: a world-placed purchase
constexpr uint8_t kCategoryBuilding = 2;        // item record category of the kits (the first test of kIsPlaced)
constexpr uint64_t kShopTable = 0x230;          // the data-table manager's slot of the shop rows
constexpr uint64_t kShopRowRecord = 8;          // the lookup's row: the pointer to the row's record (the fields below are the record's)
constexpr uint64_t kShopRowSize = 0x24;
constexpr uint64_t kShopRowItem = 8;            // shop row: u16 the item (bits 0..12)
constexpr uint64_t kShopRowPrice = 0xc;         // shop row: u16 the price
constexpr uint64_t kShopRowStock = 0x1c;        // shop row: u16 the stock a record starts with (0: unlimited)
constexpr uint64_t kShopRowArea = 0x22;         // shop row: u8 the area (stage) of the row
constexpr uint64_t kShopRowFlags = 0x23;        // shop row: u8 flags, bit 1 a daily lineup row (refilled by the restock 0x632380)
constexpr uint8_t kShopRowDaily = 0x02;
constexpr uint64_t kItemPayload = 0xc;          // item record: u32 the object id (category 2), recipe id (0x0f), bundle id (0x15)

// The placed-object map and the building classes.
constexpr uint64_t kMapRoot = 0x46d0;           // [main + layout::kPlacedObjects] +: the end node, whose left (+0) is the root
constexpr uint64_t kNodeLeft = 0, kNodeRight = 8, kNodeKey = 0x20, kNodeObject = 0x28;
constexpr size_t kMaxNodes = 0x10000;           // a walk that long is a broken tree, not a world
constexpr uint64_t kBuildingClasses[] = {0x327cf68, 0x327d8d8, 0x327e248};   // main +: the three building vtables
constexpr uint64_t kObjectId = 0x1e;            // building +: u16 the object id (vt+0x260 0x9d06d0 in all three classes)
constexpr size_t kSeenMax = 24;                 // building objects named in a scan's line

// LINKDATA #51 rows (verified data): kind 3 rows 1, 3, 5, 7, 9 are the five kits (u16 +0x3a the object id), the kind 2 row after each
// is the finished building. Home areas: shop entries 525 / 734 / 1029 / 1219 / 1828 (LINKDATA #70 +0x22: 1..5).
constexpr Kit kKits[] = {{162, 1, 1032, 2, 1}, {163, 3, 1036, 4, 2}, {164, 5, 2846, 6, 3}, {165, 7, 2871, 8, 4}, {322, 9, 323, 10, 5}};
constexpr uint64_t kActorSlot = 0x1d8;          // character vt: the player's actor (0x78b740 calls it, then 0x84f64)
constexpr uint64_t kActorCell = 0x84f64;        // (actor, &out): u32 x | y << 16, u16 z, the actor's cell
constexpr uint64_t kOutCell = 0x18, kOutZ = 0x1c;   // 0x78b740's frame (x29 +): where it keeps that cell until 0x78b808 reads it

struct Armed {
    bool on = false;
    uint32_t cell = 0;
    uint16_t z = 0;
};
Armed& armed() {
    static Armed a;
    return a;
}

}  // namespace

bool buyer_cell(::Ctx* c, uint32_t* cell, uint16_t* z) {
    const uint64_t ch = local_player();
    const uint64_t vt = ch ? guest::rd<uint64_t>(ch) : 0;
    if (!vt || !guest::ok(vt + kActorSlot, 8)) return false;
    const uint64_t sp = guest::scratch(c), out = sp + 0x10;
    const uint64_t actor = guest::call(c, guest::rd<uint64_t>(vt + kActorSlot), ch, 0, 0, 0, 0, sp);
    if (!actor) return false;
    guest::wr<uint32_t>(out, 0);
    guest::wr<uint16_t>(out + 4, 0);
    guest::call(c, base() + kActorCell, actor, out, 0, 0, 0, sp);
    *cell = guest::rd<uint32_t>(out);
    *z = guest::rd<uint16_t>(out + 4);
    return true;
}

void arm(uint32_t cell, uint16_t z) { armed() = Armed{true, cell, z}; }
void disarm() { armed() = Armed{}; }

int on_place_cell(::Ctx* c) {
    const Armed& a = armed();
    if (!a.on || !guest::ok(c->x[29] + kOutZ, 2)) return 0;
    guest::wr<uint32_t>(c->x[29] + kOutCell, a.cell);
    guest::wr<uint16_t>(c->x[29] + kOutZ, a.z);
    return 0;
}

bool is_place_class(::Ctx* c, uint32_t item, uint8_t category) {
    return item && category == kCategoryBuilding && (guest::call(c, base() + kIsPlaced, item) & 1);
}

// Shop entry `entry`'s record (LINKDATA #70, 0x24 bytes), or 0 when the table or the row is not there. The table lookup gives the
// row, whose +8 points at the record, as pkp_coop_shop_rows.cpp's record() reads it; the fields were read from the row itself
// before (an item, stock and area out of the pointer and the next row: issue #1069's "not a kit row here", item 6628 for 1029).
static uint64_t shop_record(::Ctx* c, uint16_t entry) {
    const uint64_t row = tables::row(c, base(), kShopTable, entry);
    if (!row || !guest::ok(row + kShopRowRecord, 8)) return 0;
    const uint64_t rec = guest::rd<uint64_t>(row + kShopRowRecord);
    return rec && guest::ok(rec, kShopRowSize) ? rec : 0;
}

// The shop row's area, or 0 when the row cannot be read (the caller then does not place).
uint8_t shop_area(::Ctx* c, uint16_t entry) {
    const uint64_t rec = shop_record(c, entry);
    return rec ? guest::rd<uint8_t>(rec + kShopRowArea) : 0;
}

bool in_stage(uint8_t area) { return area && session::area_stage() == area && local_player(); }

Snapshot snapshot() {
    Snapshot s;
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t recs = r + layout::kCabinetRecords;
    if (!r || !guest::ok(recs, layout::kCabinetRecordCount * layout::kCabinetRecordSize)) return s;
    s.valid = true;
    for (uint32_t i = 0; i < layout::kCabinetRecordCount; ++i)
        s.occupied[i] = guest::rd<uint8_t>(recs + i * layout::kCabinetRecordSize + layout::kCabinetFlags) & layout::kCabinetOccupied;
    return s;
}

bool added_since(const Snapshot& before) {
    if (!before.valid) return false;
    const Snapshot now = snapshot();
    return now.valid && (now.occupied & ~before.occupied).any();
}

ShopRow shop_row(::Ctx* c, uint16_t entry) {
    ShopRow out;
    const uint64_t rec = shop_record(c, entry);
    if (!rec) return out;
    out.valid = true;
    out.item = guest::rd<uint16_t>(rec + kShopRowItem) & items::kIdMask;
    out.price = guest::rd<uint16_t>(rec + kShopRowPrice);
    out.stock = guest::rd<uint16_t>(rec + kShopRowStock);
    out.area = guest::rd<uint8_t>(rec + kShopRowArea);
    out.daily = guest::rd<uint8_t>(rec + kShopRowFlags) & kShopRowDaily;
    return out;
}

uint32_t item_payload(::Ctx* c, uint32_t item) {
    const uint64_t rec = item ? items::record(c, base(), item) : 0;
    return rec && guest::ok(rec + kItemPayload, 4) ? guest::rd<uint32_t>(rec + kItemPayload) : 0;
}

bool kit_of(::Ctx* c, uint32_t item, Kit* out) {
    const uint32_t object = item_payload(c, item);
    for (const Kit& k : kKits) {
        if (k.object != object) continue;
        *out = k;
        return true;
    }
    return false;
}

KitScan kit_scan(const Kit& k) {
    KitScan out;
    const uint64_t mgr = guest::deref(base() + layout::kPlacedObjects);
    if (!mgr || !guest::ok(mgr + kMapRoot, 8)) return out;
    out.valid = true;
    std::vector<uint64_t> todo;
    if (const uint64_t root = guest::rd<uint64_t>(mgr + kMapRoot)) todo.push_back(root);
    size_t named = 0;
    while (!todo.empty() && out.nodes < kMaxNodes) {
        const uint64_t node = todo.back();
        todo.pop_back();
        if (!guest::ok(node, kNodeObject + 8)) continue;
        ++out.nodes;
        if (const uint64_t l = guest::rd<uint64_t>(node + kNodeLeft)) todo.push_back(l);
        if (const uint64_t r = guest::rd<uint64_t>(node + kNodeRight)) todo.push_back(r);
        const uint64_t obj = guest::rd<uint64_t>(node + kNodeObject);
        if (!obj || !guest::ok(obj, layout::kBuildSlot + 1)) continue;
        const uint64_t vt = guest::rd<uint64_t>(obj);
        bool building = false;
        for (const uint64_t cls : kBuildingClasses) building = building || vt == base() + cls;
        if (!building) continue;
        ++out.buildings;
        const uint16_t id = guest::rd<uint16_t>(obj + kObjectId);
        const int state = guest::rd<int8_t>(obj + layout::kBuildState);
        if (id == k.object) ++out.kits;
        if (id == k.done_object) ++out.done;
        if (named < kSeenMax) {
            char one[64];
            std::snprintf(one, sizeof one, "%s%u@%d(key %012llx)", named ? ", " : "", static_cast<unsigned>(id), state,
                          static_cast<unsigned long long>(guest::rd<uint64_t>(node + kNodeKey) & 0xffffffffffffull));
            out.seen += one;
            ++named;
        }
    }
    if (out.buildings > named) out.seen += " ...";
    return out;
}

}  // namespace nxrt::games::pkp::coop::purchases::world

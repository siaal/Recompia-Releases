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
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

namespace nxrt::games::pkp::coop::purchases::world {

namespace {

constexpr uint64_t kIsPlaced = 0x787b80;        // (item) -> 1: a world-placed purchase
constexpr uint8_t kCategoryBuilding = 2;        // item record category of the kits (the first test of kIsPlaced)
constexpr uint64_t kShopTable = 0x230;          // the data-table manager's slot of the shop rows
constexpr uint64_t kShopRowArea = 0x22;         // shop row: u8 the area (stage) of the row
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

// The shop row's area, or 0 when the row cannot be read (the caller then does not place).
uint8_t shop_area(::Ctx* c, uint16_t entry) {
    const uint64_t row = tables::row(c, base(), kShopTable, entry);
    return row && guest::ok(row + kShopRowArea, 1) ? guest::rd<uint8_t>(row + kShopRowArea) : 0;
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

}  // namespace nxrt::games::pkp::coop::purchases::world

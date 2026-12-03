// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's shared shop purchases (pkp_coop_internal.h). What one member buys in a shop (an item, an upgrade, a
// recipe, anything) is given to every member too, and to every member that joins the group later; only the buyer pays.
//
// The game, 2.0.1 (modding-docs coop-v2/SHOP-STOCK-RE.md):
//   kGrant(slot, entry, count, flag)  the purchase's give, after the price and the stock were taken: by the item's category it learns
//                                     the recipe (0x2e7240), adds the item to the bag, or queues the upgrade's scripted event
//                                     (0x4676c0: events 0xea8 / 0x107e / 0xea7 / 0x108f, the Backpack Upgrade family); 1 when given.
//                                     Its two callers are the two ways one purchase ends on the buyer's process: the shop's buy
//                                     0xe88868 (tail call), and on a visitor the host's answer to the visitor's buy (0x550b08 ->
//                                     0x226280, which takes the price there and calls kGrant(0, entry, count, 0)). So a purchase passes
//                                     the entry of kGrant once, on the buyer's process only.
//   kBought(entry)                    the purchase record's bought bit (save root + 0x6ae709 + entry * 8, bit 1; CMNDAT). The buy sets it
//                                     only when kVisitorCheck is 0, and so does a received purchase here.
//   The stock: the group's is the authority's (pkp_coop_stock.cpp), which a member's buy takes from; a received purchase leaves it.
//   A member's bought bit comes from the authority's records there, as the authority sets it here for every purchase in the log.
//   kOfflineOnly(entry)               the shop row's byte +0x23 bit 2 (shop rows: LINKDATA #70). Its only two callers, the shop's
//                                     listing tests 0xe86494 (@0xe86674) and 0xe87424 (@0xe87628), hide such a row whenever IsOnline
//                                     (0x207b0) is set: Packing Tips (the bag upgrades, items 0xf91..0xf94), PP Up, the handy bag and
//                                     28 more rows (issue #780: the host's shop lacked them in co-op). In a co-op session it answers 0,
//                                     so the shop lists them as offline. A member's shop lists its rows and their items as the host's
//                                     does (role rows 0xe85e0c / 0xe86520 / 0x63e450, pkp_coop_role_table.inc); what another player
//                                     buys reaches it below.
//   kShopTile()                       0xe8d428, the PC menu's shop tile test for a visitor (only caller 0xeff7a0, tile 1, with entry
//                                     0): 1 when mask bit 23 (the per-row visitor lock) is set, online, not Cloud Island, a visitor.
//                                     The tile's other way in, 0xe88524, wants the host. A member's mask has bit 23 cleared
//                                     (pkp_coop_story.cpp); in a session it answers 1. Tile 1 first needs one row listed (0xe86494
//                                     over entries 1..0x7fe), which on a member needs the shop rows' role row 0xe85e0c.
// Rules:
//   - every purchase on a process in the session (the entry hook, not our own replays) goes to the log: the authority appends its
//     own at once, a member sends it (Purchase) and the authority appends it. The log is the authority's, numbered from 1, kept in a
//     file next to its save (<save dir>/account/<key>.coop_purchases), so a later session still has it; each entry holds the buyer's
//     member key (the launch's 32 hex digits, the same on every launch of that player);
//   - every new entry goes to every member (PurchaseLog); a member asks for what it lacks (PurchaseAsk: the log it knows and the
//     last entry it applied) when it joins a session and when it sees a gap, and gets the rest from the authority. An ask that no
//     PurchaseLog answered (the member still knows no log: the answer was lost, census B-W16) is asked again every kAskEvery, at
//     most kAskMax times, then given up with a line (refuse "purchases.ask_unanswered");
//   - every process (the authority too) applies the log, one entry per safe moment (it can walk, talks to no one): its own
//     purchases are skipped, another's are given here through kGrant (no price), then the bought bit as the buy would. A bag give
//     that fails (a full bag) is tried again later, kTries times, then skipped with a line. Each entry has its own tries and retry
//     time (Retry): purchases do not depend on one another (each is its own item, recipe or upgrade), so a stuck entry never holds
//     the later ones back;
//   - a recipe give (categories 0x0f, 0x15) that returns 0 has nothing left to give (every recipe known): it is done, not a failure;
//   - the place class (pkp_coop_purchase_world.cpp: the rebuilding kits, which the game places next to the host's local player): a
//     member never calls kGrant for one (the game answers 1 there and places nothing; the host's world decides). The host (or an
//     offline process) replays one only while its player exists and stands in the shop row's area, waiting without a try and
//     without holding the later entries back, and counts it as given only when a cabinet record is occupied after the call that was
//     free before (kGrant's 1 is true even when the block write failed); not there: tried again later. A kit the game refused to place
//     (kGrant's 0: no room next to the player) is tried again without a limit: it cannot be bought a second time. A kit placed in
//     this world (a replayed one once verified, or this process's own buy in a session at its grant) owes a written save at once
//     (pkp_coop_savenow.cpp): the game wrote nothing after a placement until its next autosave, so a session that ended first lost
//     the kit and its mark together (modding-docs coop-v2/SHOP-PLACED-ITEMS-RE.md 1(d));
//   - a kit is placed next to its buyer (census B-S06): the buyer's cell and stage (the game's 0x84f64 on its own player, read when it
//     bought a place-class entry) travel with the purchase and sit in the log, and the host's replay of it arms that cell for the
//     one grant call (pkp_coop_purchase_world.cpp) when the buyer stood in the kit's stage; otherwise the game's own cell (the
//     host's player) as before. The game tries that one cell only, so a buyer's cell it refused (a wall, the counter, a chunk the
//     host has not loaded) is refused again on every retry: after one refusal the kit's later tries use the game's own cell (before,
//     such a kit was tried at the refused cell for good and never appeared);
//   - a kit is given once: a replay whose kit (an object of its object id, or of the building it becomes) already stands in the
//     stage, or whose building was built (in the kit's home area), is done without a grant; one counts as placed when a cabinet
//     record was taken or a building object appeared (pkp_coop_purchase_world.cpp kit_scan). One still not placed after kTries
//     answered 1 is skipped as before; the one-time rows' repair puts its row back on sale when no kit stands;
//   - this player's own buy of a one-time row (stock-limited, not a daily row) is checked once it had kCheckAfter to land: a bag item
//     in the bag (its count grew by the count bought), a recipe known, every recipe of a recipe set known. One that did not land is
//     given again here by the game's own grant (kTries, kRetryAfter apart), logged; a kit is the host world's (a member's is the
//     log's; the authority's own is looked at by the one-time rows' repair, pkp_coop_purchase_repair.cpp);
//   - a member whose game is in the host's world but whose channel is not up yet (link::Standing::Joining) logs its purchase too: it
//     waits in `unsent` until the channel is up;
//   - a kit that waited for its area or was refused for kParkAfter is parked (census B-W17: it held the mark, and every purchase
//     more than kWindow after it was never applied): it moves out of the window into the parked list of this save (below), the mark
//     moves over it, and it is still tried whenever its area is reached (one parked give per safe moment, before the window's). At
//     most kParkSlots are parked; a full list leaves the kit in the window, as before, with a line;
//   - the entries applied are kept in this player's own save, in unused elements of the unique request record array
//     (layout::kSaveUniqueRequests; pkp_coop_outcomes.cpp uses 201..208, readers check id <= 200): element 209 kMarkMagic, 210 the
//     mark (every entry up to it is applied), 211..212 the log id; 213 kDoneMagic, 214 the entries applied past the mark (bit i =
//     entry mark + 1 + i; at most kWindow ahead), 215 the mark that bitmap is relative to (a bitmap of another mark is not read). An
//     old save has no 213 and reads as no entries past its mark; an old build reads the mark alone. 216 kParkMagic, 217 the low
//     word of the log id the parked entries belong to, 218..225 the parked entries (0: a free slot). It is saved with the bag AND
//     the world, so a give, a placed kit and the mark are kept or lost together: a kit lost with an unsaved session is replayed with
//     its mark, and a save that lost one that way recovers by the normal replay (no side file of placed kits is needed). Another log
//     (a new group's, or the authority's file lost) starts over at its first entry.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_journal.h"
#include "core/pkp_strings.h"
#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_layout.h"
#include "core/pkp_save_files.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <vector>

#include "nxrt/file_write.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::purchases {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kGrant = 0xe889f8;         // (slot, entry, count, flag) -> 1: given
constexpr uint64_t kBought = 0x5bdc5c;        // (entry): the purchase record's bought bit
constexpr uint64_t kVisitorCheck = layout::kOnline;   // () -> bit 0; the buy sets the bought bit only when it is 0 (0xe889a8)
constexpr uint64_t kEntryToItem = 0x63e3b8;   // (shop manager, entry) -> the entry's item (bits 0..12)
constexpr uint64_t kShopManager = layout::kChallengeManager;   // main + : the manager that also holds the shop's stock
constexpr uint32_t kEntryMax = 0x7ff;         // entries 1..0x7ff (the grant's own check)
constexpr uint64_t kShopRecords = 0x6ae708;   // save root + : the own shop records, 8 bytes per entry (pkp_coop_stock.cpp)
constexpr uint8_t kShopBoughtBit = 0x02;      // record +1: the bought bit kBought sets
constexpr uint32_t kCountMax = 999;
constexpr uint64_t kItemCategory = 0x3a;      // item record + : u8 category (the grant's switch, 0x0e..0x15)
constexpr uint8_t kCategoryEvent = 0x12;      // the grant queues the item's scripted event (PP Up, the handy bag, Packing Tips)
constexpr double kEventQuiet = 30.0;          // seconds after such a give in which the event's own item gives are not shared again
constexpr uint8_t kCategoryRecipe = 0x0f;     // the grant learns a recipe (0 when known: not a failure to retry)
constexpr uint8_t kCategoryRecipeBundle = 0x15;   // the grant learns a bundle's recipes (0 when all are known: the same)

// The mark in this player's save: elements of the unique request record array (4 bytes each).
constexpr uint32_t kRecordCount = 256;
constexpr uint32_t kMarkMagicAt = 209, kMarkSeqAt = 210, kMarkLogAt = 211;   // 211..212: the log id
constexpr uint32_t kMarkMagic = 0x706f6873;   // "shop"; the default element is 01 01 00 00
constexpr uint32_t kDoneMagicAt = 213, kDoneBitsAt = 214, kDoneBaseAt = 215;   // the entries applied past the mark
constexpr uint32_t kDoneMagic = 0x656e6f64;   // "done"
constexpr uint32_t kWindow = 32;              // entries past the mark that are applied (the bitmap's width)
constexpr uint32_t kParkMagicAt = 216, kParkLogAt = 217, kParkAt = 218;   // the parked kits
constexpr uint32_t kParkMagic = 0x6b726170;   // "park"
constexpr uint32_t kParkSlots = 8;            // 218..225
constexpr double kParkAfter = 300.0;          // a kit waiting or refused this long is parked

constexpr size_t kKeyBytes = kMemberKeyBytes;
constexpr size_t kEntryBytes = 4 + kKeyBytes + 2 + 2 + 4 + 2 + 1;   // seq, buyer, entry, count, the buyer's cell, z, its stage
constexpr size_t kPerMessage = 32;                     // entries in one PurchaseLog
constexpr char kFileMagic[8] = {'P', 'K', 'P', 'C', 'P', 'U', 'R', '2'};
constexpr char kFileMagicV1[8] = {'P', 'K', 'P', 'C', 'P', 'U', 'R', '1'};   // builds before 0.21.0
constexpr size_t kEntryBytesV1 = 4 + kKeyBytes + 2 + 2;                      // seq, buyer, entry, count
constexpr double kAskEvery = 10.0;   // seconds between two asks while a gap stays
constexpr uint32_t kAskMax = 18;     // asks in a row that no PurchaseLog answered before they stop (3 min)
constexpr double kRetryAfter = 30.0;
constexpr int kTries = 5;
constexpr double kCheckAfter = 4.0;  // seconds after this player's own one-time buy before it is checked
constexpr int kHandTries = 1;        // hand deliveries of one own buy that did not land (a bag item, a kit): duplicates over a softlock

struct Entry {
    uint32_t seq = 0;
    uint8_t buyer[kKeyBytes] = {};
    uint16_t entry = 0, count = 0;
    uint32_t cell = 0;    // a kit: the buyer's cell when it bought (u32 x | y << 16, u16 z), in the stage `stage`; stage 0: none
    uint16_t cell_z = 0;
    uint8_t stage = 0;
};

// One entry's own tries (a stuck entry never holds another back).
struct Retry {
    int tries = 0;
    double retry_at = 0.0;
    bool waiting_logged = false;   // the "waits for its stage" line was written
    bool refused_noticed = false;  // the "not placed by the game" line and notice were written
    double since = 0.0;            // a kit: first waited for its area or refused at (0: neither yet)
    bool park_full_logged = false; // the "parked list is full" line was written
    bool own_cell = false;         // a kit: the game refused the buyer's cell once; later tries use the game's own cell
};

// This player's own buy of a one-time row, checked once it had time to land (the header's rule).
enum class Lands { Bag, Recipe, Bundle, World, Unchecked };
struct Check {
    uint16_t entry = 0, count = 0;
    uint32_t item = 0;
    uint8_t cat = 0;
    Lands lands = Lands::Unchecked;
    int before = -1;      // a bag item: the bag's count of it at the grant (-1: not readable then)
    world::Kit kit;       // a kit: which, its objects in the stage at the grant, and the cabinet records then
    uint32_t kits_before = 0, buildings_before = 0;
    world::Snapshot cabinet;
    double due = 0.0;
    int tries = 0;        // hand deliveries made
};

struct State {
    int remote = 0;                    // > 0 while our own give runs: not logged again
    // the authority
    bool log_loaded = false;
    uint64_t log_id = 0;
    std::vector<Entry> log;            // seq i + 1 at index i
    std::string log_path;
    // this player
    std::vector<Entry> unsent;         // a member's purchases not yet with the authority
    uint64_t known_log = 0;            // the log the authority last named (0: none yet)
    uint32_t known_end = 0;            // its last entry, as the authority last said
    std::map<uint32_t, Entry> pending; // received, not applied yet
    std::map<uint32_t, Retry> retries; // by seq: the tries of the entries that did not go through
    bool ask = true;
    double asked_at = -1e9;
    uint32_t asks = 0;                 // asks since the last PurchaseLog
    double quiet_until = 0.0;          // a received upgrade's scripted event may still run until then
    std::vector<Check> checks;         // this player's own one-time buys, to be checked
};
State& st() {
    static State s;
    return s;
}

// ---- this player's mark ----

uint64_t records() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return r && guest::ok(r + layout::kSaveUniqueRequests, kRecordCount * 4) ? r + layout::kSaveUniqueRequests : 0;
}

// The last entry applied of log `id` here (0: none of that log).
uint32_t applied(uint64_t id) {
    const uint64_t recs = records();
    if (!recs || guest::rd<uint32_t>(recs + kMarkMagicAt * 4) != kMarkMagic) return 0;
    const uint64_t have = guest::rd<uint32_t>(recs + kMarkLogAt * 4) | uint64_t{guest::rd<uint32_t>(recs + (kMarkLogAt + 1) * 4)} << 32;
    return have == id ? guest::rd<uint32_t>(recs + kMarkSeqAt * 4) : 0;
}

// The log this player's mark belongs to (0: no mark).
uint64_t marked_log() {
    const uint64_t recs = records();
    if (!recs || guest::rd<uint32_t>(recs + kMarkMagicAt * 4) != kMarkMagic) return 0;
    return guest::rd<uint32_t>(recs + kMarkLogAt * 4) | uint64_t{guest::rd<uint32_t>(recs + (kMarkLogAt + 1) * 4)} << 32;
}

// The entries of log `id` applied past the mark (bit i: entry mark + 1 + i); 0 when there are none or they belong to another mark.
uint32_t done_bits(uint64_t id) {
    const uint64_t recs = records();
    if (!recs || marked_log() != id || guest::rd<uint32_t>(recs + kDoneMagicAt * 4) != kDoneMagic) return 0;
    return guest::rd<uint32_t>(recs + kDoneBaseAt * 4) == applied(id) ? guest::rd<uint32_t>(recs + kDoneBitsAt * 4) : 0;
}

void write_mark(uint64_t id, uint32_t mark, uint32_t bits) {
    const uint64_t recs = records();
    if (!recs) return;
    guest::wr<uint32_t>(recs + kMarkMagicAt * 4, kMarkMagic);
    guest::wr<uint32_t>(recs + kMarkSeqAt * 4, mark);
    guest::wr<uint32_t>(recs + kMarkLogAt * 4, static_cast<uint32_t>(id));
    guest::wr<uint32_t>(recs + (kMarkLogAt + 1) * 4, static_cast<uint32_t>(id >> 32));
    guest::wr<uint32_t>(recs + kDoneMagicAt * 4, kDoneMagic);
    guest::wr<uint32_t>(recs + kDoneBitsAt * 4, bits);
    guest::wr<uint32_t>(recs + kDoneBaseAt * 4, mark);
}

// Entry `seq` of log `id` is applied: the mark moves up over every entry that is now done in a row.
void set_applied(uint64_t id, uint32_t seq) {
    uint32_t mark = applied(id), bits = done_bits(id);
    if (seq <= mark || seq - mark > kWindow) return;
    bits |= 1u << (seq - mark - 1);
    for (; bits & 1; bits >>= 1) ++mark;
    write_mark(id, mark, bits);
}

// The parked kits of log `id` in this save (empty when the list belongs to another log).
std::vector<uint32_t> parked(uint64_t id) {
    std::vector<uint32_t> out;
    const uint64_t recs = records();
    if (!recs || guest::rd<uint32_t>(recs + kParkMagicAt * 4) != kParkMagic ||
        guest::rd<uint32_t>(recs + kParkLogAt * 4) != static_cast<uint32_t>(id))
        return out;
    for (uint32_t i = 0; i < kParkSlots; ++i)
        if (const uint32_t seq = guest::rd<uint32_t>(recs + (kParkAt + i) * 4)) out.push_back(seq);
    return out;
}

void write_parked(uint64_t id, const std::vector<uint32_t>& seqs) {
    const uint64_t recs = records();
    if (!recs) return;
    guest::wr<uint32_t>(recs + kParkMagicAt * 4, kParkMagic);
    guest::wr<uint32_t>(recs + kParkLogAt * 4, static_cast<uint32_t>(id));
    for (uint32_t i = 0; i < kParkSlots; ++i) guest::wr<uint32_t>(recs + (kParkAt + i) * 4, i < seqs.size() ? seqs[i] : 0);
}

bool mine(const Entry& e) {
    return std::memcmp(e.buyer, member_key_bytes(), kKeyBytes) == 0;
}

// ---- the authority's log ----

void put_entry(std::string& out, const Entry& e) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>(e.seq >> (8 * i));
    out.append(reinterpret_cast<const char*>(e.buyer), kKeyBytes);
    out += static_cast<char>(e.entry);
    out += static_cast<char>(e.entry >> 8);
    out += static_cast<char>(e.count);
    out += static_cast<char>(e.count >> 8);
    for (int i = 0; i < 4; ++i) out += static_cast<char>(e.cell >> (8 * i));
    out += static_cast<char>(e.cell_z);
    out += static_cast<char>(e.cell_z >> 8);
    out += static_cast<char>(e.stage);
}

bool get_entry(const uint8_t* p, Entry* e) {
    e->seq = p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
    std::memcpy(e->buyer, p + 4, kKeyBytes);
    e->entry = static_cast<uint16_t>(p[20] | p[21] << 8);
    e->count = static_cast<uint16_t>(p[22] | p[23] << 8);
    e->cell = p[24] | p[25] << 8 | p[26] << 16 | static_cast<uint32_t>(p[27]) << 24;
    e->cell_z = static_cast<uint16_t>(p[28] | p[29] << 8);
    e->stage = p[30];
    return e->seq && e->entry >= 1 && e->entry <= kEntryMax && e->count >= 1 && e->count <= kCountMax;
}

void save_log() {
    State& s = st();
    std::string out(kFileMagic, sizeof kFileMagic);
    for (int i = 0; i < 8; ++i) out += static_cast<char>(s.log_id >> (8 * i));
    for (const Entry& e : s.log) put_entry(out, e);
    std::string err;
    if (!write_file_atomic(s.log_path, out, &err)) NXLOG_W(kTag, "Co-op purchases: the log is not written: %s", err.c_str());
}

// A new, empty log with a new id (every member then starts at its first entry).
void new_log() {
    State& s = st();
    std::random_device rd;
    s.log_id = (uint64_t{rd()} << 32 | rd()) | 1;
    s.log.clear();
    save_log();
    NXLOG_I(kTag, "Co-op purchases: a new purchase log for this world");
}

// The authority's log, read from its file once (a new log, with a new id, when there is none).
void load_log() {
    State& s = st();
    if (s.log_loaded) return;
    s.log_loaded = true;
    s.log_path = save_files::u8(save_files::save_dir() / "account" / (save_files::account_key() + ".coop_purchases"));
    std::string text;
    if (std::ifstream in{save_files::from_u8(s.log_path), std::ios::binary}) text.assign(std::istreambuf_iterator<char>(in), {});
    const auto* p = reinterpret_cast<const uint8_t*>(text.data());
    // The file of builds before 0.21.0 (PKPCPUR1: entries without the buyer's cell) is read too, so its purchases still not given
    // stay in the log with the same log id (the save's mark and parked list name it). 0.21.0 replaced it with an empty log, and a
    // purchase pending in it (a member's kit the host had not placed yet) was lost for good (issue #1069).
    const bool v2 = text.size() >= 16 && std::memcmp(p, kFileMagic, sizeof kFileMagic) == 0;
    const bool v1 = text.size() >= 16 && std::memcmp(p, kFileMagicV1, sizeof kFileMagicV1) == 0;
    if (v2 || v1) {
        const size_t size = v2 ? kEntryBytes : kEntryBytesV1;
        for (int i = 0; i < 8; ++i) s.log_id |= uint64_t{p[8 + i]} << (8 * i);
        for (size_t at = 16; at + size <= text.size(); at += size) {
            uint8_t raw[kEntryBytes] = {};   // a PUR1 entry: no cell, no stage (stage 0: placed next to the host's player)
            std::memcpy(raw, p + at, size);
            Entry e;
            if (!get_entry(raw, &e) || e.seq != s.log.size() + 1) {
                NXLOG_W(kTag, "Co-op purchases: the log file is cut at entry %zu (not in order)", s.log.size() + 1);
                break;
            }
            s.log.push_back(e);
        }
        if (v1) {
            NXLOG_W(kTag, "Co-op purchases: the purchase log file is of an older build (PKPCPUR1, %zu purchases); read and written again "
                          "in this build's form", s.log.size());
            if (s.log_id) save_log();
        }
    } else if (!text.empty()) {
        // A file this build cannot read is kept aside, never written over: a newer build's or a broken one still holds purchases.
        const std::string aside = s.log_path + ".unread";
        std::string err;
        const bool kept = write_file_atomic(aside, text, &err);
        NXLOG_W(kTag, "Co-op purchases: the purchase log file (%zu bytes) is not one this build reads; %s, and a new log is started",
                text.size(), kept ? journal::fmt("kept as %s", aside.c_str()).c_str() : journal::fmt("not kept: %s", err.c_str()).c_str());
    }
    if (!s.log_id) {
        new_log();
    } else {
        NXLOG_I(kTag, "Co-op purchases: the purchase log holds %zu purchases", s.log.size());
    }
}

std::vector<uint8_t> log_message(size_t from, size_t to) {
    const State& s = st();
    wire::Writer w(link::self());
    for (int i = 0; i < 8; ++i) w.u8(static_cast<uint8_t>(s.log_id >> (8 * i)));
    w.u32(static_cast<uint32_t>(s.log.size())).u16(static_cast<uint16_t>(to - from));
    for (size_t i = from; i < to; ++i) {
        const Entry& e = s.log[i];
        w.u32(e.seq).bytes(e.buyer, kKeyBytes).u16(e.entry).u16(e.count).u32(e.cell).u16(e.cell_z).u8(e.stage);
    }
    return w.take();
}

// The authority: a purchase into the log, then to every member (and to this process's own apply).
void append(Entry e) {
    State& s = st();
    load_log();
    e.seq = static_cast<uint32_t>(s.log.size() + 1);
    s.log.push_back(e);
    save_log();
    link::to_members(wire::Type::PurchaseLog, log_message(s.log.size() - 1, s.log.size()));
    s.known_log = s.log_id;
    s.known_end = e.seq;
    s.pending[e.seq] = e;
    NXLOG_I(kTag, "Co-op purchases: purchase %u: shop entry %u x%u%s", e.seq, e.entry, e.count,
            e.stage ? journal::fmt(" (the buyer stood in area %u at cell %u,%u,%u)", e.stage, e.cell & 0xffff, e.cell >> 16, e.cell_z).c_str() : "");
}

// How many of the log's purchases this save's own shop records mark bought (save root + 0x6ae709 + entry * 8, bit 1: kBought's bit).
uint32_t bought_here() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (!r || !guest::ok(r + kShopRecords, (kEntryMax + 1) * 8)) return 0;
    uint32_t n = 0;
    for (const Entry& e : st().log)
        if (guest::rd<uint8_t>(r + kShopRecords + uint64_t{e.entry} * 8 + 1) & kShopBoughtBit) ++n;
    return n;
}

// ---- applying ----

// The item a shop entry sells (0 when the shop is not there).
uint32_t entry_item(::Ctx* c, uint16_t entry) {
    const uint64_t mgr = guest::rd<uint64_t>(base() + kShopManager);
    return mgr ? static_cast<uint32_t>(guest::call(c, base() + kEntryToItem, mgr, entry)) & items::kIdMask : 0;
}

uint8_t category(::Ctx* c, uint32_t item) {
    const uint64_t rec = item ? items::record(c, base(), item) : 0;
    return rec && guest::ok(rec + kItemCategory, 1) ? guest::rd<uint8_t>(rec + kItemCategory) : 0;
}

std::string item_name(::Ctx* c, uint32_t item) {
    std::string name = item ? items::name(c, base(), item) : std::string();
    if (name.find('<') != std::string::npos) name.clear();   // markup: not shown raw
    return name;
}

// A member in the host's world (link::visiting): the game gives a world-placed purchase to the process that holds the world, not
// to this one.
bool member_in_session() { return link::visiting(); }

enum class Result { Done, Retry, Wait };

// Gives entry e here (not this player's own). Done: applied (given, or given up); Retry: failed, its own retry time is set; Wait:
// not now (a place-class entry before its stage), no try counted.
Result give(::Ctx* c, const Entry& e) {
    State& s = st();
    Retry& r = s.retries[e.seq];
    const uint32_t item = entry_item(c, e.entry);
    const uint8_t cat = category(c, item);
    const bool placed = world::is_place_class(c, item, cat);
    world::Snapshot before;
    world::Kit kit;
    const bool known_kit = placed && world::kit_of(c, item, &kit);
    world::KitScan scan_before;
    bool armed_buyer = false;
    if (placed) {
        if (member_in_session()) {   // the host's world places it; this process only records it as applied
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is placed by the host's world, not given here", e.seq, e.entry);
            return Result::Done;
        }
        const uint8_t area = world::shop_area(c, e.entry);
        if (!world::in_stage(area)) {
            if (r.since == 0.0) r.since = qpc::seconds();
            if (!r.waiting_logged) {
                r.waiting_logged = true;
                NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is placed in area %u; it waits until the player is there", e.seq,
                        e.entry, area);
            }
            return Result::Wait;
        }
        if (known_kit) {   // given once: a kit of this building that stands already, or its building built, ends the replay
            scan_before = world::kit_scan(kit);
            // The history bit is the building's, one per kit: it says "this kit's purchase is spent" only in the kit's home area (the
            // rows of areas 12 and 17 that sell the area-1 kit again do not end on it).
            const bool built = kit.area == area && unlocks::building_built(kit.done_building);
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u, kit object %u, building %u -> %u) before the grant: building %u "
                          "built %s, %u building objects of %u nodes, kit objects %u, finished building objects %u: %s",
                    e.seq, e.entry, kit.object, kit.building, kit.done_building, kit.done_building, built ? "yes" : "no",
                    scan_before.buildings, scan_before.nodes, scan_before.kits, scan_before.done,
                    scan_before.valid ? scan_before.seen.c_str() : "the placed-object map is not there");
            if (built || (scan_before.valid && (scan_before.kits || scan_before.done))) {
                if (!(guest::call(c, base() + kVisitorCheck, 0) & 1)) guest::call(c, base() + kBought, e.entry);
                NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is not placed again: %s", e.seq, e.entry,
                        built ? "its building was built" : "a kit of its building stands in this area already");
                return Result::Done;
            }
        }
        before = world::snapshot();
        if (e.stage == area && !r.own_cell) {   // next to its buyer (B-S06): the buyer stood in the kit's own area when it bought
            world::arm(e.cell, e.cell_z);
            armed_buyer = true;
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is placed next to its buyer's cell %u,%u,%u (area %u)", e.seq, e.entry,
                    e.cell & 0xffff, e.cell >> 16, e.cell_z, area);
        } else if (e.stage == area) {
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is placed next to this player: the game refused its buyer's cell "
                          "%u,%u,%u before", e.seq, e.entry, e.cell & 0xffff, e.cell >> 16, e.cell_z);
        } else {
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) is placed next to this player: the buyer's area was %u, the kit's is "
                    "%u", e.seq, e.entry, e.stage, area);
        }
    }
    ++s.remote;
    bags::gain_begin(c);   // a bag give is credited to the bag record (no write-back takes it away)
    const bool called = guest::call(c, base() + kGrant, 0, e.entry, e.count, 0) & 1;
    bags::gain_end(c);
    --s.remote;
    world::disarm();
    if (called && cat == kCategoryEvent) s.quiet_until = qpc::seconds() + kEventQuiet;
    // A recipe give that returns 0 had nothing left to give: done. A kit counts only when it is in the world after the call: a cabinet
    // record taken, or a kit object more than before.
    const bool nothing_to_give = !called && (cat == kCategoryRecipe || cat == kCategoryRecipeBundle);
    const bool cabinet = placed && world::added_since(before);
    const world::KitScan scan_after = known_kit ? world::kit_scan(kit) : world::KitScan{};
    // A building object more than before counts too, whatever its id reads (the id field is read as the game's vt+0x260 reads it; a
    // wrong read must never place a kit again and again).
    const bool both = known_kit && scan_before.valid && scan_after.valid;
    const bool object = both && (scan_after.kits > scan_before.kits || scan_after.buildings > scan_before.buildings);
    if (placed)
        NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) grant answered %d (%s cell); cabinet record taken %s; kit objects %u -> %u, "
                      "building objects %u -> %u: %s",
                e.seq, e.entry, called ? 1 : 0, armed_buyer ? "the buyer's" : "this player's", cabinet ? "yes" : "no", scan_before.kits,
                scan_after.kits, scan_before.buildings, scan_after.buildings, scan_after.valid ? scan_after.seen.c_str() : "no walk");
    const bool given = placed ? called && (cabinet || object) : called;
    if (!given && !nothing_to_give) {
        // A kit the game refused to place (no room next to the player) is not in the world and cannot be bought again: it is never
        // given up, and its tries are not counted. A kit the walk of the placed objects reads as not there after a grant that answered
        // 1 is the same (before, it was skipped as done after kTries and lost). Only a call that answered 1 with no new object while
        // the walk could not be read counts its tries (the object may be there).
        if (known_kit && called && scan_after.valid)
            NXLOG_W(kTag, "Co-op purchases: purchase %u (shop entry %u): the grant answered 1 but no cabinet record and no new building "
                          "object (kit objects %u, %u building objects: %s)",
                    e.seq, e.entry, scan_after.kits, scan_after.buildings, scan_after.seen.c_str());
        const bool refused = placed && !called;
        if (refused && armed_buyer && !r.own_cell) {
            r.own_cell = true;
            NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u): the game refused the buyer's cell %u,%u,%u; the next tries use this "
                          "player's own cell", e.seq, e.entry, e.cell & 0xffff, e.cell >> 16, e.cell_z);
        }
        if (refused && r.since == 0.0) r.since = qpc::seconds();
        if (refused || ++r.tries < kTries) {
            r.retry_at = qpc::seconds() + kRetryAfter;
            if (refused ? !r.refused_noticed : r.tries == 1) notice::post(strings::get(base(), strings::Str::CoopBuyRetry));
            if (refused) {
                if (!r.refused_noticed)
                    NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) was not placed by the game here; tried again until it is",
                            e.seq, e.entry);
                r.refused_noticed = true;
            } else if (placed)
                NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u) not verified in the world (no new object), tried again later (try %d of %d)",
                        e.seq, e.entry, r.tries, kTries);
            else
                NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u x%u) not given here (try %d of %d)", e.seq, e.entry, e.count,
                        r.tries, kTries);
            return Result::Retry;
        }
        NXLOG_W(kTag, "Co-op purchases: purchase %u (shop entry %u x%u) not given here after %d tries, skipped%s", e.seq, e.entry,
                e.count, kTries, placed ? " (a kit: if none stands, the one-time rows' repair puts its row back on sale)" : "");
        notice::post(strings::get(base(), strings::Str::CoopBuyFailed));
        return Result::Done;
    }
    if (!(guest::call(c, base() + kVisitorCheck, 0) & 1)) guest::call(c, base() + kBought, e.entry);
    if (nothing_to_give) {
        NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u, category 0x%x) had nothing left to give here", e.seq, e.entry, cat);
        return Result::Done;
    }
    const std::string name = item_name(c, item);
    using strings::Str;
    if (name.empty())
        notice::post(e.count > 1 ? strings::fmt(base(), Str::CoopBoughtSomethingCount, e.count) : strings::get(base(), Str::CoopBoughtSomething));
    else notice::post(e.count > 1 ? strings::fmt(base(), Str::CoopBoughtCount, name, e.count) : strings::fmt(base(), Str::CoopBought, name));
    if (placed) {   // the kit and the mark set below live in the world and the save: a written save is owed at once
        const uint32_t n = savenow::owe();
        NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u x%u, category 0x%x) placed and verified in the world; the game save is "
                      "owed (change %u)", e.seq, e.entry, e.count, cat, n);
    } else {
        NXLOG_I(kTag, "Co-op purchases: purchase %u (shop entry %u x%u, category 0x%x) given here", e.seq, e.entry, e.count, cat);
    }
    return Result::Done;
}

// ---- this player's own one-time buys (the header's rule) ----

// Where a give of this item lands, for the check. A kit is checked only where this process holds the world (a member's kit is the
// host's replay); an upgrade's scripted event (0x12) leaves nothing to read.
Lands lands_of(::Ctx* c, uint32_t item, uint8_t cat) {
    if (world::is_place_class(c, item, cat)) return member_in_session() ? Lands::Unchecked : Lands::World;
    if (cat == kCategoryRecipe) return Lands::Recipe;
    if (cat == kCategoryRecipeBundle) return Lands::Bundle;
    if (cat == kCategoryEvent || cat == 0) return Lands::Unchecked;
    return Lands::Bag;
}

// A recipe item's recipe is known here (the item record's +0xc is its recipe id, 0xa3dc2c); -1 when it cannot be read.
int recipe_known(::Ctx* c, uint32_t item) {
    const uint32_t id = world::item_payload(c, item);
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (!id || id > layout::kRecipeMax || !r || !guest::ok(r + layout::kSaveRecipes + id * layout::kRecipeSize, layout::kRecipeSize))
        return -1;
    return guest::rd<uint8_t>(r + layout::kSaveRecipes + id * layout::kRecipeSize + layout::kRecipeFlags) & layout::kRecipeKnown ? 1 : 0;
}

const char* lands_name(Lands l) {
    switch (l) {
    case Lands::Bag: return "the bag";
    case Lands::Recipe: return "a recipe";
    case Lands::Bundle: return "a recipe set";
    case Lands::World: return "the world";
    default: return "nothing checkable";
    }
}

// Did it land: true / false, or -1 while it cannot be told (the bag not readable now).
int landed(::Ctx* c, const Check& k, std::string* what) {
    switch (k.lands) {
    case Lands::Bag: {
        const int now = bags::count(c, k.item);
        *what = journal::fmt("bag count %d at the grant, %d now, %u bought", k.before, now, k.count);
        if (now < 0 || k.before < 0) return -1;
        return now >= k.before + static_cast<int>(k.count) ? 1 : 0;
    }
    case Lands::Recipe: {
        const int known = recipe_known(c, k.item);
        *what = journal::fmt("recipe %u known %d", world::item_payload(c, k.item), known);
        return known;
    }
    case Lands::Bundle:   // a set's recipes are not read one by one: the grant again learns what is missing (0: nothing was)
        *what = "a recipe set: the grant is asked again, it answers 0 when every recipe of it is known";
        return 0;
    case Lands::World: {
        const uint8_t area = world::shop_area(c, k.entry);
        if (!world::in_stage(area)) {   // the walk reads the loaded stage only: wait for the kit's area
            *what = "not in the kit's area";
            return -1;
        }
        const world::KitScan now = world::kit_scan(k.kit);
        const bool built = k.kit.area == area && unlocks::building_built(k.kit.done_building);
        const bool cabinet = world::added_since(k.cabinet);
        *what = journal::fmt("kit objects %u at the grant, %u now, finished building objects %u, building %u built %s, cabinet record "
                             "taken %s: %s",
                             k.kits_before, now.kits, now.done, k.kit.done_building, built ? "yes" : "no", cabinet ? "yes" : "no",
                             now.valid ? now.seen.c_str() : "no walk");
        if (!now.valid) return -1;
        return built || cabinet || now.kits > k.kits_before || now.buildings > k.buildings_before || now.done ? 1 : 0;
    }
    default: return 1;
    }
}

void tick_checks(::Ctx* c, bool in_game) {
    State& s = st();
    if (s.checks.empty() || !session::can_walk(in_game) || talk::talking()) return;
    const double now = qpc::seconds();
    for (size_t i = 0; i < s.checks.size(); ++i) {
        Check& k = s.checks[i];
        if (now < k.due) continue;
        std::string what;
        const int got = landed(c, k, &what);
        if (got < 0) {
            k.due = now + 1.0;
            continue;
        }
        if (got == 1) {
            if (k.tries)
                NXLOG_W(kTag, "Co-op purchases: fallback: own buy of shop entry %u (item %u, %s) landed after %d hand deliveries: %s", k.entry,
                        k.item, lands_name(k.lands), k.tries, what.c_str());
            else
                NXLOG_I(kTag, "Co-op purchases: own buy of shop entry %u (item %u, category 0x%x, %s) landed: %s", k.entry, k.item, k.cat,
                        lands_name(k.lands), what.c_str());
            s.checks.erase(s.checks.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
        const int most = k.lands == Lands::Recipe || k.lands == Lands::Bundle ? kTries : kHandTries;
        if (k.tries >= most) {
            NXLOG_W(kTag, "Co-op purchases: fallback: own buy of shop entry %u (item %u, %s) still did not land after %d hand deliveries (%s); "
                          "left to the one-time rows' repair",
                    k.entry, k.item, lands_name(k.lands), k.tries, what.c_str());
            s.checks.erase(s.checks.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
        // Not there: the game's own grant again, as a replay (not shared again; a bag gain is credited to the bag record). A recipe set
        // asked again answers 0 when it had nothing left: that is a landing, not a failure.
        const int bag_before = k.lands == Lands::Bag ? bags::count(c, k.item) : -1;
        const world::KitScan kits_before = k.lands == Lands::World ? world::kit_scan(k.kit) : world::KitScan{};
        const world::Snapshot cabinet_before = k.lands == Lands::World ? world::snapshot() : world::Snapshot{};
        ++s.remote;
        bags::gain_begin(c);
        const bool called = guest::call(c, base() + kGrant, 0, k.entry, k.count, 0) & 1;
        bags::gain_end(c);
        --s.remote;
        if (k.lands == Lands::Bundle) {   // one ask: 0 says every recipe of it was known (landed), 1 that the grant taught missing ones
            if (called)
                NXLOG_W(kTag, "Co-op purchases: the normal delivery failed: own buy of shop entry %u (item %u, a recipe set) left recipes "
                              "unknown; the game's grant asked again taught them (fallback delivery)", k.entry, k.item);
            else
                NXLOG_I(kTag, "Co-op purchases: own buy of shop entry %u (item %u, a recipe set) landed: every recipe of it is known",
                        k.entry, k.item);
            s.checks.erase(s.checks.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
        NXLOG_W(kTag, "Co-op purchases: the normal delivery failed: own buy of shop entry %u (item %u, category 0x%x) did not land in %s "
                      "(%s); given again by hand through the game's grant (fallback delivery %d of %d): it answered %d",
                k.entry, k.item, k.cat, lands_name(k.lands), what.c_str(), k.tries + 1, most, called ? 1 : 0);
        ++k.tries;
        k.due = now + (called ? kCheckAfter : kRetryAfter);
        if (k.lands == Lands::Bag) k.before = bag_before;
        if (k.lands == Lands::World) {
            k.kits_before = kits_before.kits;
            k.buildings_before = kits_before.buildings;
            k.cabinet = cabinet_before;
        }
        return;
    }
}

// The authority: a kit that waited or was refused for kParkAfter leaves the window (the header's rule); true when it was parked.
bool park(uint32_t seq) {
    State& s = st();
    if (!link::is_authority()) return false;
    Retry& r = s.retries[seq];
    const double now = qpc::seconds();
    if (r.since == 0.0 || now - r.since < kParkAfter) return false;
    std::vector<uint32_t> list = parked(s.known_log);
    if (list.size() >= kParkSlots) {
        if (!r.park_full_logged)
            NXLOG_W(kTag, "Co-op purchases: purchase %u waited %.0f s, but %u kits are parked already; it holds the window", seq,
                    now - r.since, kParkSlots);
        r.park_full_logged = true;
        return false;
    }
    list.push_back(seq);
    write_parked(s.known_log, list);
    set_applied(s.known_log, seq);
    s.pending.erase(seq);
    NXLOG_W(kTag, "Co-op purchases: purchase %u (a kit) waited %.0f s; parked (%zu parked): the later purchases go on, it is still "
                  "placed once its area is reached", seq, now - r.since, list.size());
    return true;
}

// The authority: one parked kit given when its area is here (true when the grant was called: this safe moment is used).
bool tick_parked(::Ctx* c) {
    State& s = st();
    if (!link::is_authority()) return false;
    std::vector<uint32_t> list = parked(s.known_log);
    const double now = qpc::seconds();
    for (size_t i = 0; i < list.size(); ++i) {
        const uint32_t seq = list[i];
        if (seq == 0 || seq > s.log.size()) {
            NXLOG_W(kTag, "Co-op purchases: parked purchase %u is not in the log (%zu entries); dropped", seq, s.log.size());
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            write_parked(s.known_log, list);
            return false;
        }
        const auto r = s.retries.find(seq);
        if (r != s.retries.end() && now < r->second.retry_at) continue;
        const Result res = give(c, s.log[seq - 1]);
        if (res == Result::Wait) continue;
        if (res == Result::Done) {
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            write_parked(s.known_log, list);
            s.retries.erase(seq);
            NXLOG_I(kTag, "Co-op purchases: parked purchase %u applied (%zu still parked)", seq, list.size());
        }
        return true;
    }
    return false;
}

// One entry per call. The mark and the entries past it (set_applied) say what is applied; an entry that fails or waits never holds the
// later ones back.
void tick_apply(::Ctx* c, bool in_game) {
    State& s = st();
    if (!s.known_log || !records()) return;
    const uint32_t mark = applied(s.known_log), bits = done_bits(s.known_log);
    // Entries this player has applied already, or of another log, are dropped.
    for (auto it = s.pending.begin(); it != s.pending.end();) {
        const uint32_t seq = it->first;
        const bool done = seq <= mark || (seq - mark <= kWindow && (bits >> (seq - mark - 1) & 1));
        if (done) s.retries.erase(seq);
        it = done ? s.pending.erase(it) : std::next(it);
    }
    if (s.known_end > mark && !s.pending.count(mark + 1)) s.ask = true;   // a gap: the rest is asked for
    const bool safe = session::can_walk(in_game) && !talk::talking();
    const double now = qpc::seconds();
    if (safe && tick_parked(c)) return;
    for (const auto& item : s.pending) {
        const uint32_t seq = item.first;
        const Entry e = item.second;
        if (seq - mark > kWindow) break;
        const bool own = mine(e);
        if (!own) {
            if (!safe) return;
            const auto r = s.retries.find(seq);
            if (r != s.retries.end() && now < r->second.retry_at) continue;   // its own retry time: the next entry goes on
            const Result res = give(c, e);
            if (res != Result::Done && park(seq)) return;   // pending changed: the loop ends here
            if (res == Result::Wait) continue;
            if (res == Result::Retry) return;
        }
        set_applied(s.known_log, seq);
        s.pending.erase(seq);
        s.retries.erase(seq);
        return;
    }
}

void tick_send() {
    State& s = st();
    if (link::is_authority()) {
        for (const Entry& e : s.unsent) append(e);
        s.unsent.clear();
        return;
    }
    while (!s.unsent.empty()) {
        const Entry& e = s.unsent.front();
        if (!link::to_authority(wire::Type::Purchase, wire::Writer(link::self()).u16(e.entry).u16(e.count).bytes(e.buyer, kKeyBytes)
                                                          .u32(e.cell).u16(e.cell_z).u8(e.stage).take()))
            return;
        s.unsent.erase(s.unsent.begin());
    }
}

constexpr refuse::Reason kAskUnanswered{"purchases.ask_unanswered", journal::Area::Sync, 0.0};

void tick_ask() {
    State& s = st();
    if (link::is_authority()) return;
    const bool unanswered = !s.ask && !s.known_log;   // asked, and no PurchaseLog came: its answer was lost
    if (!s.ask && !unanswered) return;
    if (unanswered && entry::in_trip()) return;   // the answer may be held by this process's own window (a join's): not lost
    const double now = qpc::seconds();
    if (now - s.asked_at < kAskEvery) return;
    if (unanswered) {
        if (s.asks == kAskMax)
            refuse::say(kAskUnanswered, -1, "%u asks for the purchase log, no answer: no shared purchase reaches this player this session",
                        s.asks);
        if (s.asks >= kAskMax) {
            s.asks = kAskMax + 1;   // said once
            return;
        }
        NXLOG_I(kTag, "Co-op purchases: no purchase log from the authority %.0f s after the ask; asked again (%u of %u)",
                now - s.asked_at, s.asks + 1, kAskMax);
    }
    const uint64_t id = s.known_log ? s.known_log : marked_log();   // the log this player knows: only what it lacks is sent
    const uint32_t done = id ? applied(id) : 0;
    wire::Writer w(link::self());
    for (int i = 0; i < 8; ++i) w.u8(static_cast<uint8_t>(id >> (8 * i)));
    if (!link::to_authority(wire::Type::PurchaseAsk, w.u32(done).take())) return;
    s.ask = false;
    s.asked_at = now;
    ++s.asks;
}

}  // namespace

bool replaying() {
    const State& s = st();
    return s.remote > 0 || qpc::seconds() < s.quiet_until;
}

int on_offline_only(::Ctx* c) {
    if (!(session_bits() & layout::kSessionOnline)) return 0;
    c->x[0] = 0;
    return 1;   // the function returns x0
}

int on_shop_tile(::Ctx* c) {
    if (!link::visiting()) return 0;
    c->x[0] = 1;
    return 1;   // the function returns x0
}

int on_grant(::Ctx* c) {
    State& s = st();
    if (s.remote) return 0;
    // A member whose game is in the host's world while its channel is not up (Joining: a join, a reconnect) buys from the host's game
    // all the same: the purchase waits in `unsent` (before, it was not logged at all, and the group never gave it).
    const bool joining = !link::in_session() && link::standing() == link::Standing::Joining;
    if (!link::in_session() && !joining) return 0;
    const uint32_t entry = static_cast<uint32_t>(c->x[1]) & 0xffff;
    const uint32_t count = static_cast<uint32_t>(c->x[2]) & 0xffff;
    if (entry < 1 || entry > kEntryMax || count < 1 || count > kCountMax) return 0;
    if (joining)
        NXLOG_W(kTag, "Co-op purchases: shop entry %u x%u bought while the channel is not up (joining); it is sent once it is", entry, count);
    Entry e;
    std::memcpy(e.buyer, member_key_bytes(), kKeyBytes);
    e.entry = static_cast<uint16_t>(entry);
    e.count = static_cast<uint16_t>(count);
    // This process's own kit in a session: the game's grant places it in the host's world right after this entry if it has room next
    // to the player, so a written save is owed for it as for a replayed one (a save starts only at a later frame, after the grant).
    // The buyer's place travels with it (the host's replay puts the kit next to it).
    const uint32_t item = entry_item(c, e.entry);
    const bool kit = world::is_place_class(c, item, category(c, item));
    if (kit && world::buyer_cell(c, &e.cell, &e.cell_z)) e.stage = session::area_stage();
    s.unsent.push_back(e);
    NXLOG_I(kTag, "Co-op purchases: bought shop entry %u x%u here; shared with the group%s", entry, count,
            e.stage ? journal::fmt(" (a kit, bought in area %u at cell %u,%u,%u)", e.stage, e.cell & 0xffff, e.cell >> 16, e.cell_z).c_str() : "");
    if (!member_in_session() && kit) {
        const uint32_t n = savenow::owe();
        NXLOG_I(kTag, "Co-op purchases: shop entry %u is a kit the game places next to this player if it has room; the game save is owed "
                "(change %u)", entry, n);
    }
    // A one-time row (a stock, not a daily lineup row): checked once it had time to land (the header's rule). The grant runs after
    // this entry hook, so what is read here is the state before it.
    const world::ShopRow row = world::shop_row(c, e.entry);
    if (row.valid && row.stock && !row.daily) {
        Check k;
        k.entry = e.entry;
        k.count = e.count;
        k.item = item;
        k.cat = category(c, item);
        k.lands = lands_of(c, item, k.cat);
        k.due = qpc::seconds() + kCheckAfter;
        if (k.lands == Lands::World && !world::kit_of(c, item, &k.kit)) k.lands = Lands::Unchecked;
        if (k.lands == Lands::Bag) k.before = bags::count(c, item);
        if (k.lands == Lands::World) {
            const world::KitScan scan = world::kit_scan(k.kit);
            k.kits_before = scan.kits;
            k.buildings_before = scan.buildings;
            k.cabinet = world::snapshot();
        }
        NXLOG_I(kTag, "Co-op purchases: shop entry %u is a one-time row (stock %u, area %u, item %u, category 0x%x): checked in %.0f s "
                      "that it landed in %s%s",
                e.entry, row.stock, row.area, item, k.cat, kCheckAfter, lands_name(k.lands),
                k.lands == Lands::Bag ? journal::fmt(" (bag count %d now)", k.before).c_str() : "");
        if (k.lands != Lands::Unchecked) s.checks.push_back(k);
    }
    return 0;
}

constexpr refuse::Reason kMessageDropped{"purchases.message_dropped", journal::Area::Sync, 10.0};

void on_purchase_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint16_t entry = r.u16(), count = r.u16();
    Entry e;
    r.bytes(e.buyer, kKeyBytes);
    e.cell = r.u32();
    e.cell_z = r.u16();
    e.stage = r.u8();
    if (!r.ok() || !link::is_authority() || entry < 1 || entry > kEntryMax || count < 1 || count > kCountMax) {
        refuse::say(kMessageDropped, origin, "a Purchase from node %u (entry %u x%u) is dropped: %s", origin, entry, count,
                    !r.ok() ? "short body" : !link::is_authority() ? "this process is not the authority" : "entry or count out of range");
        return;
    }
    e.entry = entry;
    e.count = count;
    NXLOG_I(kTag, "Co-op purchases: node %u bought shop entry %u x%u", origin, entry, count);
    // Its bought bit is set here when the purchase is given (kBought); leaf 0x9d3 reads it: the polled records that do run for it.
    actor::credit(actor::Domain::Purchase, entry, actor::Cause{origin, actor::Why::Shared, entry, 0});
    append(e);
}

void on_ask_message(::Ctx*, int from, uint8_t origin, wire::Reader& r) {
    State& s = st();
    uint64_t id = 0;
    for (int i = 0; i < 8; ++i) id |= uint64_t{r.u8()} << (8 * i);
    const uint32_t done = r.u32();
    if (!r.ok() || !link::is_authority()) {
        refuse::say(kMessageDropped, from, "a PurchaseAsk from node %d is dropped: %s", from, !r.ok() ? "short body" : "this process is not the authority");
        return;
    }
    load_log();
    size_t from_at = id == s.log_id ? std::min<size_t>(done, s.log.size()) : 0;
    if (from_at == s.log.size()) {   // nothing to send: the end is named, so the member knows the log
        link::to_node(from, wire::Type::PurchaseLog, log_message(from_at, from_at));
        return;
    }
    NXLOG_I(kTag, "Co-op purchases: node %u has %u of %zu purchases; the rest is sent", origin, static_cast<unsigned>(from_at),
            s.log.size());
    for (; from_at < s.log.size(); from_at = std::min(from_at + kPerMessage, s.log.size()))
        link::to_node(from, wire::Type::PurchaseLog, log_message(from_at, std::min(from_at + kPerMessage, s.log.size())));
}

void on_log_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    uint64_t id = 0;
    for (int i = 0; i < 8; ++i) id |= uint64_t{r.u8()} << (8 * i);
    const uint32_t end = r.u32();
    const uint16_t n = r.u16();
    if (!r.ok() || !id || link::is_authority()) {
        refuse::say(kMessageDropped, -1, "a PurchaseLog is dropped: %s", !r.ok() ? "short body" : !id ? "no log id" : "this process is the authority");
        return;
    }
    s.asks = 0;
    if (id != s.known_log) {
        if (s.known_log) NXLOG_I(kTag, "Co-op purchases: the authority's purchase log is another one; this player starts at its first entry");
        s.known_log = id;
        s.pending.clear();
        s.retries.clear();
    }
    s.known_end = std::max(s.known_end, end);
    for (uint16_t i = 0; i < n; ++i) {
        uint8_t raw[kEntryBytes];
        r.bytes(raw, kEntryBytes);
        Entry e;
        if (!r.ok()) return;
        if (get_entry(raw, &e)) s.pending[e.seq] = e;
    }
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c || !link::in_session()) return;
    if (link::is_authority() && !s.known_log && records()) {   // the authority applies its own log as every member does
        load_log();
        // A log whose world's save carries the mark of another log is not this world's (the co-op save was made again in this folder):
        // the authority applies every entry, its own too, so a world that has seen the log carries its mark. A save with no mark at
        // all is not taken for another world: a session that ended before the game saved left the log written and the mark not (the
        // log is applied; a purchase given twice is better than one lost).
        const uint64_t marked = marked_log();
        if (!s.log.empty() && marked != s.log_id) {
            // The old file is kept aside (never written over), so a log a session lost before the game saved can still be read.
            std::string text;
            if (std::ifstream in{save_files::from_u8(s.log_path), std::ios::binary}) text.assign(std::istreambuf_iterator<char>(in), {});
            const std::string aside = s.log_path + ".another";
            std::string err;
            const bool kept = !text.empty() && write_file_atomic(aside, text, &err);
            NXLOG_W(kTag, "Co-op purchases: the purchase log file belongs to another world (this save marks log %016llx, the file is "
                          "%016llx, %zu purchases, %u of them bought in this save); %s; a new log is started",
                    static_cast<unsigned long long>(marked), static_cast<unsigned long long>(s.log_id), s.log.size(), bought_here(),
                    kept ? journal::fmt("the file is kept as %s", aside.c_str()).c_str() : "the file is not kept");
            new_log();
        }
        s.known_log = s.log_id;
        s.known_end = static_cast<uint32_t>(s.log.size());
        for (uint32_t seq = applied(s.log_id) + 1; seq <= s.log.size(); ++seq) s.pending[seq] = s.log[seq - 1];
    }
    tick_send();
    tick_ask();
    tick_apply(c, in_game);
    tick_checks(c, in_game);
}

void on_session_change() {
    State& s = st();
    s.ask = true;
    s.asked_at = -1e9;
    s.asks = 0;
    s.known_end = 0;
    s.pending.clear();
    s.retries.clear();
    s.known_log = 0;   // learnt again: from the authority's answer, or (the authority) from its own log at the next tick
}

bool logged(uint16_t entry) {
    const State& s = st();
    if (!s.known_log || s.known_log != s.log_id) return false;   // not taken as this world's yet (load_log here could start a log)
    for (const Entry& e : s.log)
        if (e.entry == entry) return true;
    return false;
}

bool log_taken() {
    const State& s = st();
    return link::is_authority() && s.known_log && s.known_log == s.log_id;
}

bool undelivered(uint16_t entry) {
    const State& s = st();
    if (!log_taken()) return false;
    for (const auto& [seq, e] : s.pending)
        if (e.entry == entry) return true;
    for (const uint32_t seq : parked(s.known_log))
        if (seq >= 1 && seq <= s.log.size() && s.log[seq - 1].entry == entry) return true;
    for (const Check& k : s.checks)
        if (k.entry == entry) return true;
    return false;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::purchases

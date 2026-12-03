// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's follower carry (pkp_coop_internal.h): an invited follower who can come along crosses to the next
// area with its leader, as it does offline. RE: modding-docs coop-v2/wave-1127/RIDGES-RE.md sections 5 and 7.
//
// Offline the game carries them itself. The trip executor 0xbcde4 writes each follower that passes the "can come" test 0x4b1558
// (data id 0x2c always) into a table on the save root (R + 0x7400f4, 5 rows of 0x14: u16 data id, +2 the 16 bytes 0x284d20 gives for
// the creature, +0x12 0x286c48 & 1); on arrival 0x6571a0 spawns each with 0x658028 by its leader and invites it (0x657a20). Both
// sides are offline only (an online host skips the write after 0x472460, the arrival tests 0x207b0 / 0xb62e4), and the game clears
// the party lists at the stage change without a leave (0xb6320 -> 0x655dc0). So in a session no invited follower ever crossed: the
// group's move released them (pkp_coop_follow.cpp release_for_move), a host alone kept them attached up to the stage change (the
// filer 0xbd5a0 leaves only the ones that cannot come), and the departure callbacks' online rule refused every town creature
// (pkp_coop_party_table.inc, cb 0x4e / 0x50).
// Here the authority keeps the same table itself:
//   The record: every slot's invited list (party manager lists 0..3, by session slot) while the authority's player walks in an
//   area and no move runs; for each creature that is no escort (the escort record re-attaches those), passes 0x4b1558 and has the
//   16 bytes the game's write keeps (not the "none" value at main + kNoParents): data id, leader slot, the 16 bytes, the 0x286c48
//   byte. Taken again whenever the lists change, every kRefresh, and right before the group's move releases them. Frozen while a
//   move runs, a talk or event runs, or the player cannot walk, so it holds the followers of the last moment the group walked.
//   The arrival: the area stage changed. Once the authority's player walks again, each recorded creature is attached to its
//   leader's player here: the live creature when this stage has one of that data id, else one spawned by the leader with
//   0x658028 in the offline carry's mode (0, or 2 for a creature whose 0x286c48 byte is set: 0x6576b8), then the game's invite
//   0x657a20(party manager, &leader, &creature, 0, 0) and the follow module's accept (the authority's party tick 0x656200 asks
//   "will it come" 0x16570 of every new follower and drops it on a no). An entry whose leader's player is not here, or whose
//   attach did not take, is tried again every kRetry until kArriveWait.
// On a member a spawn is a request to the host (0x2c2480 with the session's net mode set sends it and returns no actor), which is
// why only the authority carries; the creature it spawns is the host's, as every creature of the group's world is.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::carry {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kCanCome = 0x4b1558;     // (&u16 actor id) -> bit 0: the creature can come along (the trip's own test)
constexpr uint64_t kParentsOf = 0x284d20;   // (&u16 actor id) -> the creature's 16 bytes the carry keeps (never null)
constexpr uint64_t kNoParents = 0x3561b40;  // main + : the 16 bytes of "none"; the game's write skips a creature that has them
constexpr uint64_t kSpecial = 0x286c48;     // (&u16 actor id) -> bit 0: its index is one of 0x400..0x40e (the carry's +0x12 byte)
constexpr uint64_t kDataIdOf = 0x27d848;    // (&u16 actor id) -> u16 the character's data id
constexpr uint64_t kFirstOf = 0x28cc60;     // (player manager, data id) -> the first live resident of that data id, or 0
constexpr uint64_t kActorById = 0x281360;   // (player manager, &u16 actor id) -> the actor, or 0
constexpr uint64_t kSpawn = 0x658028;       // (x0 -, &u16 leader id, w2 data id, w3 mode, &16 bytes; x8 &u16 out actor id)
constexpr uint64_t kInvite = 0x657a20;      // (party manager, &u16 leader id, &u16 npc id, w3 0, w4 0): as 0x6571a0 / 0x656200 call it
constexpr uint64_t kActorId = 0x27fe;       // resident actor + : u16 its actor id
// The "can come" test's inputs (can_come_inputs; f_71004b1558 in the lift).
constexpr uint64_t kIsResident = 0x1d8, kResidentPart = 0x410;   // actor vtable slots: () -> bit 0 a resident; () -> its part
constexpr uint64_t kPartDataId = 0x39f0, kPartIndex = 0x39f2;   // part + : u16 data id, u16 index (below 0x400: a character)
constexpr uint64_t kPartHouse = 0x2cd4, kPartHome = 0x3544;     // part + : u32 its house record, u32 its home record
constexpr uint64_t kTownFlag = 0x116114;                        // (&u16 actor id) -> bit 0: its town record's flag bit 0
constexpr uint64_t kTownLives = 0x115fe4;                       // (&u16 actor id) -> bit 0: it lives in the town
constexpr uint64_t kHouseRecords = 0x741a38, kHouseSize = 0x48, kHouseSet = 0xf, kHouseKey = 8;   // save root + : house records
constexpr uint64_t kHouseByKey = 0x7716c0;                      // (&6-byte key) -> the house, or 0
constexpr uint64_t kHouseAnswer = 0x548;                        // house vtable slot: () -> bit 0: the creature cannot come
constexpr uint64_t kCloudHomes = 0xadcdf8, kHomeBuildStage = 0x16;   // save root + : Cloud Island's home records; record + : u8
constexpr uint64_t kOwnTest = 0x3af938;                         // (&u16 actor id) -> bit 0: one of two data ids may not come
constexpr uint16_t kOwnTestA = 215, kOwnTestB = 206;
constexpr uint32_t kModeCarry = 0, kModeSpecial = 2;
constexpr uint16_t kDataIdMax = 0x3ff;
constexpr size_t kPlaces = 5;               // a slot's invited list holds 5
constexpr size_t kMost = layout::kPartySlotLists * kPlaces;
constexpr double kRefresh = 2.0;            // the record is taken again this often while the lists stay the same
constexpr double kRetry = 1.0;              // an arrival entry is tried again this often
constexpr double kArriveWait = 30.0;        // and given up after this long

struct Entry {
    uint16_t data = 0;
    uint8_t slot = 0;
    bool special = false;
    uint8_t parents[16] = {};
    bool tried = false;   // an attach was tried (its failure is logged once)
    uint16_t placed = 0;  // the creature this carry spawned here (0: none): a retry invites it again, never spawns a second
};

struct State {
    uint8_t stage = 0;                 // the area the record was taken in
    uint16_t seen[kMost] = {};         // the lists as last read, by slot (0: an empty place)
    double taken_at = -1e9;
    std::vector<Entry> record;         // the followers that cross with the group at the next area change
    std::vector<Entry> arriving;       // the record of the area the group came from, to attach here
    double arrived_at = 0.0;           // the first walkable try in the new area (0: not yet): kArriveWait counts from there
    double tried_at = -1e9;
    std::string told;                  // the verdict lines last logged (a record logs again only when they change)
};
State& st() {
    static State s;
    return s;
}

bool valid_id(uint16_t id) { return !(id & 0x800) && static_cast<uint32_t>((id >> 12) - 1) <= 3; }

// The authority's player walks in its area and nothing moves it: the record holds, and an arrival can be attached.
bool walking(bool in_game) { return session::can_walk(in_game) && !talk::talking() && !travel::moving(); }

// Reads every slot's invited list into ids (kPlaces per slot); true when it differs from what was read last time.
bool read_lists(State& s, uint16_t* ids) {
    for (uint8_t slot = 0; slot < layout::kPartySlotLists; ++slot) {
        uint16_t got[kPlaces];
        const size_t n = party::followers_of(slot, got, kPlaces);
        for (size_t i = 0; i < kPlaces; ++i) ids[slot * kPlaces + i] = i < n ? got[i] : 0;
    }
    return std::memcmp(ids, s.seen, sizeof(s.seen)) != 0;
}

// The inputs of the "can come" test 0x4b1558 for the follower whose u16 actor id is at sp + 0x10: the log a refusal needs (one host
// log showed a follower failing it with nothing saying why). The test (f_71004b1558 in the lift), on the creature's resident part
// (actor 0x281360 -> vt+0x1d8 a resident -> vt+0x410 the part), for an index (part +0x39f2) below 0x400:
//   town flag 0x116114(&id) (bit 0 of R + 0x4a27cc + data id; 0 on a visitor or Cloud Island) set -> the house record R +
//     0x741a38 + (part +0x2cd4) * 0x48: +0xf clear -> can come; set -> the house its key (+8 u16, +0xa u32) finds (0x7716c0) answers vt+0x548, and the creature can come when that says no (no house: can);
//   clear -> 0x115fe4(&id) false -> cannot; true -> the home record (part +0x3544) * 0x20 at R + 0xadcdf8 on Cloud Island
//     (0x77ecb0), else R + 0x8b860 (R + 0x154e468 on a visitor, 0x376c4): +0x16 in 1..31 -> cannot; else the data id (part
//     +0x39f0) 215 or 206 asks 0x3af938 (true: cannot), every other one can.
// The same reads as the game's; a call the game would not make here is not made.
std::string can_come_inputs(::Ctx* c, uint64_t sp, uint16_t data) {
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    const uint64_t actor = pm ? guest::call(c, base() + kActorById, pm, sp + 0x10, 0, 0, 0, sp) : 0;
    uint64_t part = 0;
    if (actor && guest::ok(actor, 8)) {
        const uint64_t vt = guest::rd<uint64_t>(actor);
        if (guest::ok(vt + kResidentPart, 8) && (guest::call(c, guest::rd<uint64_t>(vt + kIsResident), actor, 0, 0, 0, 0, sp) & 1))
            part = guest::call(c, guest::rd<uint64_t>(vt + kResidentPart), actor, 0, 0, 0, 0, sp);
    }
    if (!root || !part || !guest::ok(part + kPartIndex, 2) || !guest::ok(part + kPartHouse, 4) || !guest::ok(part + kPartHome, 4))
        return "no resident part to read (the test's other branch)";
    const uint16_t index = guest::rd<uint16_t>(part + kPartIndex), kind = guest::rd<uint16_t>(part + kPartDataId);
    if (index >= 0x400) {
        char line[96];
        std::snprintf(line, sizeof line, "index 0x%x (a special creature's branch), data id %u", index, kind);
        return line;
    }
    const uint32_t house_index = guest::rd<uint32_t>(part + kPartHouse), home_index = guest::rd<uint32_t>(part + kPartHome);
    const uint64_t flag_at = root + layout::kSaveTownFlags + data;   // 0x116114 keys it by the data id (0x27d848)
    const uint8_t flag = guest::ok(flag_at, 1) ? guest::rd<uint8_t>(flag_at) : 0;
    const bool town = guest::call(c, base() + kTownFlag, sp + 0x10, 0, 0, 0, 0, sp) & 1;
    char line[320];
    if (town) {
        const uint64_t house = root + kHouseRecords + (house_index < layout::kHomeCount ? house_index * kHouseSize : 0);
        const uint8_t set = guest::ok(house + kHouseSet, 1) ? guest::rd<uint8_t>(house + kHouseSet) : 0;
        const char* says = "not asked (record +0xf clear)";
        if (set && guest::ok(house + kHouseKey, 6)) {
            guest::wr<uint16_t>(sp + 0x40, guest::rd<uint16_t>(house + kHouseKey));
            guest::wr<uint32_t>(sp + 0x42, guest::rd<uint32_t>(house + kHouseKey + 2));
            const uint64_t building = guest::call(c, base() + kHouseByKey, sp + 0x40, 0, 0, 0, 0, sp);
            says = "no house by its key";
            if (building && guest::ok(building, 8) && guest::ok(guest::rd<uint64_t>(building) + kHouseAnswer, 8))
                says = (guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(building) + kHouseAnswer), building, 0, 0, 0, 0, sp) & 1)
                           ? "yes (cannot come)" : "no (can come)";
        }
        std::snprintf(line, sizeof line, "index 0x%x, town flag 0x%02x, 0x116114 1: house record %u (+0xf %u), its house vt+0x548: %s",
                      index, flag, house_index, set, says);
        return line;
    }
    const bool lives = guest::call(c, base() + kTownLives, sp + 0x10, 0, 0, 0, 0, sp) & 1;
    if (!lives) {
        std::snprintf(line, sizeof line, "index 0x%x, town flag 0x%02x, 0x116114 0, 0x115fe4 0 (cannot come)", index, flag);
        return line;
    }
    const bool cloud = guest::call(c, base() + layout::kCloudIsland, 0, 0, 0, 0, 0, sp) & 1;
    const bool visitor = !cloud && (guest::call(c, base() + layout::kIsVisitor, 0, 0, 0, 0, 0, sp) & 1);
    const uint64_t homes = cloud ? kCloudHomes : visitor ? layout::kSaveHomeMirror : layout::kSaveHome;
    const uint64_t home = root + homes + (home_index < layout::kHomeCount ? home_index * layout::kHomeSize : 0);
    const uint8_t build = guest::ok(home + kHomeBuildStage, 1) ? guest::rd<uint8_t>(home + kHomeBuildStage) : 0;
    const bool own_test = kind == kOwnTestA || kind == kOwnTestB;
    const int own = own_test ? static_cast<int>(guest::call(c, base() + kOwnTest, sp + 0x10, 0, 0, 0, 0, sp) & 1) : -1;
    std::snprintf(line, sizeof line,
                  "index 0x%x, data id %u, town flag 0x%02x, 0x116114 0, 0x115fe4 1: home record %u (%s) +0x16 %u%s, 0x3af938 %s", index,
                  kind, flag, home_index, cloud ? "Cloud Island" : visitor ? "the visitor's copy" : "own", build,
                  static_cast<uint8_t>(build - 1) < 31 ? " (1..31: cannot come)" : "", own < 0 ? "not asked" : own ? "1 (cannot come)" : "0");
    return line;
}

// One follower's line in the record's log (the game's write side, 0xbcde4, in its order).
std::string verdict_line(uint16_t id, uint16_t data, uint8_t slot, const char* verdict) {
    char line[384];
    std::snprintf(line, sizeof line, "character %u (actor 0x%x, player %u): %s", data, id, slot, verdict);
    return line;
}

// The record, from the lists in ids (the game's write side, 0xbcde4: a can-come follower with parents). Every follower's verdict is
// logged when the verdicts change, and always when `moving` (the group's move is about to release them: pkp_coop_follow.cpp).
void take(::Ctx* c, State& s, const uint16_t* ids, uint8_t stage, bool moving = false) {
    std::memcpy(s.seen, ids, sizeof(s.seen));
    s.taken_at = qpc::seconds();
    s.stage = stage;
    s.record.clear();
    const uint64_t sp = guest::scratch(c);
    std::vector<std::string> lines;
    struct Refused {
        size_t line;
        uint16_t id, data;
    };
    std::vector<Refused> refused;
    for (size_t i = 0; i < kMost; ++i) {
        if (!valid_id(ids[i])) continue;
        const uint8_t slot = static_cast<uint8_t>(i / kPlaces);
        guest::wr<uint16_t>(sp + 0x10, ids[i]);
        const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, sp + 0x10, 0, 0, 0, 0, sp));
        if (static_cast<uint16_t>(data - 1) >= kDataIdMax) {
            lines.push_back(verdict_line(ids[i], data, slot, "not a character: not carried"));
            continue;
        }
        if (follow::is_escort(data)) {
            lines.push_back(verdict_line(ids[i], data, slot, "an escort: the escort record attaches it again"));
            continue;
        }
        if (!(guest::call(c, base() + kCanCome, sp + 0x10, 0, 0, 0, 0, sp) & 1)) {
            refused.push_back({lines.size(), ids[i], data});   // its inputs are read only when the lines are logged
            lines.push_back(verdict_line(ids[i], data, slot, "cannot come (0x4b1558): not carried"));
            continue;
        }
        const uint64_t parents = guest::call(c, base() + kParentsOf, sp + 0x10, 0, 0, 0, 0, sp);
        if (!guest::ok(parents, 16) || !guest::ok(base() + kNoParents, 16)) {
            lines.push_back(verdict_line(ids[i], data, slot, "can come, its record bytes are not readable: not carried"));
            continue;
        }
        Entry e;
        e.data = data;
        e.slot = slot;
        for (size_t b = 0; b < 16; ++b) e.parents[b] = guest::rd<uint8_t>(parents + b);
        bool none = true;
        for (size_t b = 0; b < 16; ++b) none = none && e.parents[b] == guest::rd<uint8_t>(base() + kNoParents + b);
        if (none) {
            lines.push_back(verdict_line(ids[i], data, slot, "can come, but has no parents (the game's carry skips it too): not carried"));
            continue;
        }
        e.special = guest::call(c, base() + kSpecial, sp + 0x10, 0, 0, 0, 0, sp) & 1;
        lines.push_back(verdict_line(ids[i], data, slot, e.special ? "can come: carried (mode 2)" : "can come: carried"));
        s.record.push_back(e);
    }
    std::string all;
    for (const std::string& l : lines) all += l + "\n";
    if (!moving && all == s.told) return;
    s.told = all;
    for (const Refused& r : refused) {
        guest::wr<uint16_t>(sp + 0x10, r.id);
        lines[r.line] += "; " + can_come_inputs(c, sp, r.data);
    }
    NXLOG_I(kTag, "Co-op carry: %s in stage %u: %zu invited followers, %zu carried at the next area change", moving ? "the group's move"
            : "the record", stage, lines.size(), s.record.size());
    for (const std::string& l : lines) NXLOG_I(kTag, "Co-op carry:   %s", l.c_str());
}

// The u16 actor id of slot's invited follower of data id `data` here, or 0.
uint16_t followed_by(::Ctx* c, uint8_t slot, uint16_t data) {
    uint16_t ids[kPlaces];
    const size_t n = party::followers_of(slot, ids, kPlaces);
    const uint64_t sp = guest::scratch(c);
    for (size_t i = 0; i < n; ++i) {
        guest::wr<uint16_t>(sp + 0x10, ids[i]);
        if (static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, sp + 0x10, 0, 0, 0, 0, sp)) == data) return ids[i];
    }
    return 0;
}

// Attaches one arriving entry to its leader here: true once it follows (or cannot be attached at all).
bool attach(::Ctx* c, Entry& e) {
    const uint16_t leader = follow::player_actor(e.slot);
    if (!leader) return false;   // its leader's player is not in this area (yet)
    if (followed_by(c, e.slot, e.data)) return true;
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    if (!pm || !pg) return false;
    const uint64_t sp = guest::scratch(c);
    uint16_t npc = 0;
    if (e.placed) {
        guest::wr<uint16_t>(sp + 0x10, e.placed);
        if (guest::call(c, base() + kActorById, pm, sp + 0x10, 0, 0, 0, sp)) npc = e.placed;
    }
    if (!npc) {
        const uint64_t actor = guest::call(c, base() + kFirstOf, pm, e.data, 0, 0, 0, sp);
        npc = actor && guest::ok(actor + kActorId, 2) ? guest::rd<uint16_t>(actor + kActorId) : 0;
    }
    const bool spawned = !valid_id(npc);
    if (spawned) {   // as 0x6571a0 calls it: x1 &leader id, w2 data, w3 mode, x4 &the 16 bytes, x8 &out
        guest::wr<uint16_t>(sp + 0x10, leader);
        guest::wr<uint16_t>(sp + 0x14, 0x800);
        for (size_t b = 0; b < 16; ++b) guest::wr<uint8_t>(sp + 0x20 + b, e.parents[b]);
        guest::call_n<9>(c, base() + kSpawn,
                         {0, sp + 0x10, e.data, e.special ? kModeSpecial : kModeCarry, sp + 0x20, 0, 0, 0, sp + 0x14}, sp);
        npc = guest::rd<uint16_t>(sp + 0x14);
        if (valid_id(npc)) e.placed = npc;
        if (!valid_id(npc)) {
            if (!e.tried)
                NXLOG_I(kTag, "Co-op carry: character %u could not be placed by player %u in this area; tried again", e.data, e.slot);
            e.tried = true;
            return false;
        }
    }
    guest::wr<uint16_t>(sp + 0x10, leader);
    guest::wr<uint16_t>(sp + 0x14, npc);
    guest::call(c, base() + kInvite, pg, sp + 0x10, sp + 0x14, 0, 0, sp);
    guest::wr<uint16_t>(sp + 0x14, npc);
    if (followed_by(c, e.slot, e.data) == npc) follow::accept(c, sp + 0x14, leader, e.slot);
    const bool led = followed_by(c, e.slot, e.data) == npc;
    if (led || !e.tried)
        NXLOG_I(kTag, "Co-op carry: character %u (actor 0x%x, %s) %s player %u into this area", e.data, npc,
                spawned ? "placed by its leader" : npc == e.placed ? "placed earlier" : "already here", led ? "followed" : "did not attach to; tried again", e.slot);
    e.tried = !led;
    return led;
}

void arrive(::Ctx* c, State& s) {
    const double now = qpc::seconds();
    if (now - s.tried_at < kRetry) return;
    s.tried_at = now;
    if (s.arrived_at == 0.0) s.arrived_at = now;
    for (size_t i = 0; i < s.arriving.size();) {
        if (attach(c, s.arriving[i])) {
            s.arriving.erase(s.arriving.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
    if (s.arriving.empty() || now - s.arrived_at < kArriveWait) return;
    for (const Entry& e : s.arriving)
        NXLOG_W(kTag, "Co-op carry: character %u did not join player %u in this area within %.0f s; it stays where it lives", e.data,
                e.slot, kArriveWait);
    s.arriving.clear();
}

}  // namespace

void before_move(::Ctx* c) {
    if (!c || !link::in_session() || !link::is_authority()) return;
    State& s = st();
    const uint8_t stage = session::area_stage();
    if (!stage || !s.arriving.empty()) {   // still placing the last area's followers: that record stands
        NXLOG_I(kTag, "Co-op carry: the group's move in stage %u keeps the record it has (%zu arriving, %zu recorded): %s", stage,
                s.arriving.size(), s.record.size(), stage ? "the last area's followers are still being placed" : "no area stage");
        return;
    }
    uint16_t ids[kMost];
    read_lists(s, ids);
    take(c, s, ids, stage, true);
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c) return;
    if (!link::in_session() || !link::is_authority()) {
        s = State{};
        return;
    }
    const uint8_t stage = session::area_stage();
    if (!stage) return;
    if (s.stage && stage != s.stage) {   // the group changed area: the last record crosses
        if (!s.record.empty()) {   // an area passed on the way (no record taken there) keeps the arrivals it has
            NXLOG_I(kTag, "Co-op carry: the group moved from stage %u to %u; %zu followers who can come follow their leaders here",
                    s.stage, stage, s.record.size());
            s.arriving = std::move(s.record);
            s.arrived_at = 0.0;
            s.tried_at = -1e9;
        }
        s.record.clear();
        std::memset(s.seen, 0, sizeof(s.seen));
        s.stage = stage;
        s.taken_at = -1e9;
    }
    if (!walking(in_game)) return;
    if (!s.arriving.empty()) {
        arrive(c, s);
        if (!s.arriving.empty()) return;   // the record is taken again once they follow (the lists then hold them)
    }
    uint16_t ids[kMost];
    if (read_lists(s, ids) || qpc::seconds() - s.taken_at >= kRefresh) take(c, s, ids, stage);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::carry

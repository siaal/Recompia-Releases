// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's party facts (pkp_coop_internal.h): what the party as a whole has, for the checks the game makes of
// one player. The answer sites that use them are pkp_coop_party_answers.cpp (rows in pkp_coop_party_table.inc). Nothing else
// reads another player's state.
//
// The followers. The party manager PG = [main+0x35659f8] holds 11 lists of 0x28 bytes from PG+8 (list n: +0 the u16 actor ids, +8
// their count; 5 slots, an empty slot holds an id that fails the test below):
//   lists 0..3   the creatures each session player invited to follow it, by the player's session slot. The authority writes them
//                (0x6587e0 / 0x658560) and the game sends each to every member (its replication kind 4: 0x656200 raises, 0x5490ec
//                applies into lists 4..7, the member's tick 0x656880 copies them to 0..3), so every process holds all four
//   list 9       the story's followers of this process's own player (0x6599c0), never sent to anyone
//   list 10      every follower of this process's own player: its invited ones and its story ones
// The game's checks read list 10 alone, so each process knows only its own player's followers. The party's followers here are
// list 10 and lists 0..3 together: everything this process knows. A story follower is an escort in a session (pkp_coop_follow.cpp):
// it rides its leader's invited list while attached, and between an area change and its next attach it is in no list, so the
// escort record (on a member the authority's copy) answers for it too (census B-S04).
// An id is a follower when bit 11 is clear and (id >> 12) - 1 <= 3 (0x4e7a40's test).
//
// The town's creatures. A creature's friend record holds the user id of the player who befriended it (its parents, +0x8); the
// game's own tests compare it with this process's user id (save root + 0x13d3a89). Outside Cloud Island only the host's game
// writes parents, and a member reads its copy of the host's records, so on a member every creature of the group's town reads as
// somebody else's. The party's answer: a creature that has parents is the group's (owns).
//
// Where the players are (RE: modding-docs coop-v2/sync-overhaul/RE-Q12-Q15-triggers.md 1.2). The contents conditions that ask where
// "the player" is read the player manager's +0x30, this process's own player, so on the authority a member standing at the spot was
// never seen. Every session player's character is in the player manager's four slots on the authority (player_characters()), each
// with its world position at +0x20c0 (the vtable's slot 2 returns it), kept current by the game's own replication.
//   A cell is the game's own, as 0x117838 makes it: x = (pos.x + 102400) / 100, y = pos.y / 100, z = (pos.z + 102400) / 100, each
//   cut toward zero and kept as an s16.
//   0x117838(&u16 cell[3]) -> 1: this process's own player's cell, 0 while there is no player or event slot 0 (or, with slot 0 idle,
//   the next one, 0x46a620) plays one of 0xe90, 0xe99, 0xeb1, 0xeb2, 0x1070. 0x1106f0 makes the same test. That refusal is the
//   process's own scene, not a player's place: every answer below keeps it by calling 0x117838 first (positions_open).
//   A box (conditions 0xbb8, quest condition 5): u16 min x, y, z and max x, y, z; an axis whose min or max is negative as an s16 is
//   not tested; otherwise min <= cell < max.
//   0x1106f0(w0 data id, s0 radius) -> 1: the first live creature of that data id (0x28cc60 on the player manager) is within the
//   radius of the own player (squared distances of the vtable slot 2 positions). Conditions 0xc80 (0x1257cc) and 0xc81 (0x129e90).
//   0x128aa4 (condition 0xb62): the box of six s32 offsets (+8 .. +0x1c) around the own cell, then 0x128b80(u32 +0x20 the placed
//   kind, &u16 box[6]) -> 1: a placed thing of that kind in it.
//   0x1280b4 (condition 0xa41, no arguments): 0x24dd18(player, &u16 cell[3]) then 0x97b4f4(the area map, &cell) -> 1: the cell is in
//   the "kind 5 owner" area. The area map: **(main+0x3483bc8) + 0x2f42e0.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cmath>

namespace nxrt::games::pkp::coop::party {

namespace {

constexpr uint64_t kOwnCell = 0x117838;      // (&u16 cell[3]) -> 1: the own player's cell (0: none, or event slot 0 refuses)
constexpr uint64_t kFirstOf = 0x28cc60;      // (player manager, data id) -> the first live creature of that data id, or 0
constexpr uint64_t kPositionSlot = 0x10;     // actor vt + : -> its world position (3 floats)
constexpr uint64_t kPlacedIn = 0x128b80;     // (kind, &u16 box[6]) -> 1: a placed thing of that kind in the box
constexpr uint64_t kCellOf = 0x24dd18;       // (actor, &u16 cell[3]): the actor's cell
constexpr uint64_t kOwnerArea = 0x97b4f4;    // (the area map, &u16 cell[3]) -> 1: the cell is in the "kind 5 owner" area
constexpr uint64_t kAreaMapRoot = 0x3483bc8, kAreaMapOff = 0x2f42e0;
constexpr uint32_t kDataIdMaxNear = 0x3ff;   // 0x1106f0: a data id is 1..this
constexpr uint32_t kPlacedKindMax = 0xfff;   // 0x128aa4: a kind is 1..this
constexpr float kCellOrigin = 102400.0f, kCellSize = 100.0f;

constexpr uint64_t kResident = 0x286de4;    // (&u16 actor id) -> bool: a town creature (its index is none of the special ones)
constexpr uint64_t kDataIdOf = 0x27d848;    // (&u16 actor id) -> u16 the character's data id
constexpr uint64_t kAbilityOf = 0x285ad8;   // (&u16 actor id, w1 slot 0 / 1) -> u8 the creature's ability in that slot
constexpr uint32_t kDataIdMax = 0x3ff;      // a data id is 1..this; any other argument asks for "any follower" (0x1273a0)
constexpr uint32_t kAbilityMax = 0x3f;      // an ability is 1..this (0x127480)
constexpr uint64_t kListIds = 0, kListCount = 8;
constexpr uint64_t kListMost = 64;          // a count above this is no list (the game's lists hold 5 slots, 4 for its join queue)

bool follower_id(uint16_t id) { return !(id & 0x800) && static_cast<uint32_t>((id >> 12) - 1) <= 3; }

// Calls fn(guest address of a follower's u16 actor id) for every follower in party list `list`; stops at the first true and
// returns it.
template <class Fn>
bool walk_list(uint64_t list, Fn&& fn) {
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    const uint64_t at = pg + layout::kPartyLists + list * layout::kPartyListSize;
    if (!pg || !guest::ok(at, layout::kPartyListSize)) return false;
    const uint64_t ids = guest::rd<uint64_t>(at + kListIds);
    const uint64_t count = guest::rd<uint64_t>(at + kListCount);
    if (count > kListMost || !guest::ok(ids, count * 2)) return false;
    for (uint64_t i = 0; i < count; ++i)
        if (follower_id(guest::rd<uint16_t>(ids + i * 2)) && fn(ids + i * 2)) return true;
    return false;
}

// Calls fn(guest address of a follower's u16 actor id, the list is this player's own) for every follower this process knows, own
// list first; stops at the first true and returns it. *list (when given): the party list being walked when fn is called.
template <class Fn>
bool any_follower(Fn&& fn, uint64_t* list = nullptr) {
    if (list) *list = layout::kPartyOwnList;
    if (walk_list(layout::kPartyOwnList, [&](uint64_t id) { return fn(id, true); })) return true;
    for (uint64_t slot = 0; slot < layout::kPartySlotLists; ++slot) {
        if (list) *list = slot;
        if (walk_list(slot, [&](uint64_t id) { return fn(id, false); })) return true;
    }
    return false;
}

// The follower whose u16 actor id is at `id`, found in party list `list`, as a FollowerHit. Its data id is read only for a town
// creature, as 0x1273a0 does (0x27d848 is not asked about any other actor).
FollowerHit hit_of(::Ctx* c, uint64_t id, uint64_t list) {
    FollowerHit h;
    h.actor = guest::rd<uint16_t>(id);
    h.resident = guest::call(c, base() + kResident, id) & 1;
    if (h.resident) h.data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, id));
    h.list = static_cast<uint8_t>(list);
    return h;
}

// The character's world position (false: not readable).
bool position_of(uint64_t ch, float (&p)[3]) {
    return guest::read(ch + layout::kPosition, p, sizeof p);
}

// The character's cell, as 0x117838 makes the own player's.
bool cell_of(uint64_t ch, int16_t (&cell)[3]) {
    float p[3];
    if (!position_of(ch, p)) return false;
    cell[0] = static_cast<int16_t>(static_cast<int32_t>(std::trunc((p[0] + kCellOrigin) / kCellSize)));
    cell[1] = static_cast<int16_t>(static_cast<int32_t>(std::trunc(p[1] / kCellSize)));
    cell[2] = static_cast<int16_t>(static_cast<int32_t>(std::trunc((p[2] + kCellOrigin) / kCellSize)));
    return true;
}

// The game lets a condition read a player's place now: 0x117838 answers (an own player, and event slot 0 does not refuse).
bool positions_open(::Ctx* c) {
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint64_t>(sp + 0x10, 0);
    return guest::call(c, base() + kOwnCell, sp + 0x10, 0, 0, 0, 0, sp) & 1;
}

// Calls fn(character, it is this process's own) for every session player here, own first (player_characters walks from the
// manager's +0x30); stops at the first true and returns it.
template <class Fn>
bool any_player(Fn&& fn) {
    uint64_t chars[kPlayerCharacters];
    const size_t n = player_characters(chars);
    const uint64_t own = local_player();
    for (size_t i = 0; i < n; ++i)
        if (fn(chars[i], chars[i] == own)) return true;
    return false;
}

}  // namespace

bool box_holds(const int16_t (&box)[6], const int16_t (&cell)[3]) {
    for (int a = 0; a < 3; ++a) {
        const int16_t lo = box[a], hi = box[a + 3];
        if (lo < 0 || hi < 0) continue;   // the axis is not tested
        if (cell[a] < lo || cell[a] >= hi) return false;
    }
    return true;
}

bool anyone_in_box(const int16_t (&box)[6]) {
    int16_t cell[3];
    return any_player([&](uint64_t ch, bool) { return cell_of(ch, cell) && box_holds(box, cell); });
}

bool teammate_in_box(const int16_t (&box)[6], int16_t (&cell)[3]) {
    return any_player([&](uint64_t ch, bool own) { return !own && cell_of(ch, cell) && box_holds(box, cell); });
}

bool box_witness(const int16_t (&box)[6], uint8_t* index) {
    bool mine = false, other = false;
    uint8_t found = 0;
    any_player([&](uint64_t ch, bool own) {
        int16_t cell[3];
        if (!cell_of(ch, cell) || !box_holds(box, cell)) return false;
        if (own) {
            mine = true;
        } else if (!other && guest::read(ch + layout::kPlayerMemberIndex, found)) {
            other = true;
        }
        return false;
    });
    if (mine || !other) return false;
    *index = found;
    return true;
}

bool near_creature(::Ctx* c, uint32_t data, float radius, bool* own) {
    if (((data - 1) & 0xffff) >= kDataIdMaxNear) return false;
    const uint64_t pm = guest::deref(base() + layout::kPlayerManager);
    const uint64_t npc = pm ? guest::call(c, base() + kFirstOf, pm, data) : 0;
    if (!guest::ok(npc, 8) || !positions_open(c)) return false;
    const uint64_t vt = guest::rd<uint64_t>(npc);
    if (!guest::ok(vt + kPositionSlot, 8)) return false;
    const uint64_t at = guest::call(c, guest::rd<uint64_t>(vt + kPositionSlot), npc);
    float q[3];
    if (!guest::read(at, q, sizeof q)) return false;
    const float r2 = radius * radius;
    return any_player([&](uint64_t ch, bool mine) {
        float p[3];
        if (!position_of(ch, p)) return false;
        const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
        if (!(dx * dx + dy * dy + dz * dz <= r2)) return false;
        *own = mine;
        return true;
    });
}

bool placed_near(::Ctx* c, uint64_t cond, bool* own) {
    uint32_t w[7];   // +8 .. +0x20: the six offsets, then the kind
    if (!guest::read(cond + 8, w, sizeof w)) return false;
    const uint32_t kind = w[6];
    if (((kind - 1) & 0xffff) >= kPlacedKindMax || !positions_open(c)) return false;
    const uint64_t sp = guest::scratch(c);
    return any_player([&](uint64_t ch, bool mine) {
        int16_t cell[3];
        if (!cell_of(ch, cell)) return false;
        // 0x128aa4's box: cell + offsets +8, +0xc, +0x10 (min x, y, z), then +0x14, +0x18, +0x1c (max x, y, z), as u16.
        const uint16_t box[6] = {static_cast<uint16_t>(cell[0] + w[0]), static_cast<uint16_t>(cell[1] + w[1]),
                                 static_cast<uint16_t>(cell[2] + w[2]), static_cast<uint16_t>(cell[0] + w[3]),
                                 static_cast<uint16_t>(cell[1] + w[4]), static_cast<uint16_t>(cell[2] + w[5])};
        for (int i = 0; i < 6; ++i) guest::wr<uint16_t>(sp + 0x10 + i * 2, box[i]);
        if (!(guest::call(c, base() + kPlacedIn, kind, sp + 0x10, 0, 0, 0, sp) & 1)) return false;
        *own = mine;
        return true;
    });
}

bool in_owner_area(::Ctx* c, bool* own) {
    const uint64_t root = guest::deref(guest::deref(base() + kAreaMapRoot));
    if (!root) return false;
    const uint64_t map = root + kAreaMapOff;
    const uint64_t sp = guest::scratch(c);
    return any_player([&](uint64_t ch, bool mine) {
        guest::wr<uint32_t>(sp + 0x10, 0);
        guest::wr<uint16_t>(sp + 0x14, 0);
        guest::call(c, base() + kCellOf, ch, sp + 0x10, 0, 0, 0, sp);
        if (!(guest::call(c, base() + kOwnerArea, map, sp + 0x10, 0, 0, 0, sp) & 1)) return false;
        *own = mine;
        return true;
    });
}

bool follows(::Ctx* c, uint32_t data, bool* own, FollowerHit* hit) {
    const bool any = ((data - 1) & 0xffff) >= kDataIdMax;
    uint64_t list = 0;
    if (any_follower([&](uint64_t id, bool mine) {
            if (!any && (!(guest::call(c, base() + kResident, id) & 1) ||
                         (guest::call(c, base() + kDataIdOf, id) & 0xffff) != (data & 0xffff)))
                return false;
            *own = mine;
            if (hit) *hit = hit_of(c, id, list);
            return true;
        }, &list))
        return true;
    uint8_t slot = 0;
    if (!link::in_session() || !follow::escort_leader(static_cast<uint16_t>(any ? 0 : data), &slot)) return false;
    const uint64_t own_player = local_player();
    *own = guest::ok(own_player + layout::kPlayerMemberIndex, 1) && guest::rd<uint8_t>(own_player + layout::kPlayerMemberIndex) == slot;
    if (hit) {
        *hit = FollowerHit{};
        hit->data = static_cast<uint16_t>(any ? 0 : data);
        hit->list = FollowerHit::kEscort;
        hit->slot = slot;
    }
    return true;
}

size_t followers_seen(::Ctx* c, FollowerHit* out, size_t most) {
    size_t n = 0;
    uint64_t list = 0;
    any_follower([&](uint64_t id, bool) {
        if (n < most) out[n++] = hit_of(c, id, list);
        return false;
    }, &list);
    return n;
}

bool owns(::Ctx* c, uint64_t comp) {
    if (!quests::member_rules() || comp == base() + layout::kNoComponent) return false;
    // The game's "online in the host's world" state, the one its own tests read before their role tests.
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!gm || !guest::ok(gm + layout::kStateOwnBag, 1) || (guest::rd<uint8_t>(gm + layout::kStateOwnBag) & 1)) return false;
    if (guest::call(c, base() + layout::kCloudIsland, 0) & 1) return false;
    return guest::call(c, base() + layout::kHasParents, comp) & 1;
}

size_t invited(uint16_t* ids, size_t most) {
    size_t n = 0;
    any_follower([&](uint64_t id, bool own) {
        if (!own && n < most) ids[n++] = guest::rd<uint16_t>(id);
        return false;
    });
    return n;
}

size_t followers_of(uint8_t slot, uint16_t* ids, size_t most) {
    size_t n = 0;
    if (slot < layout::kPartySlotLists)
        walk_list(slot, [&](uint64_t id) {
            if (n < most) ids[n++] = guest::rd<uint16_t>(id);
            return false;
        });
    return n;
}

bool follower_ability(::Ctx* c, uint32_t ability, bool* own, FollowerHit* hit) {
    const uint8_t want = static_cast<uint8_t>(ability);
    if (static_cast<uint8_t>(want - 1) >= kAbilityMax) return false;
    uint64_t list = 0;
    return any_follower([&](uint64_t id, bool mine) {
        if (!(guest::call(c, base() + kResident, id) & 1)) return false;
        for (uint64_t slot = 0; slot < 2; ++slot) {
            if (static_cast<uint8_t>(guest::call(c, base() + kAbilityOf, id, slot)) != want) continue;
            *own = mine;
            if (hit) *hit = hit_of(c, id, list);
            return true;
        }
        return false;
    }, &list);
}

}  // namespace nxrt::games::pkp::coop::party

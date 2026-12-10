// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's escorts, what their files share (pkp_coop_follow.cpp has the whole account): the record and the module's
// state, and the few functions one file needs from another. For pkp_coop_follow*.cpp only; every other module uses the follow
// namespace of pkp_coop_internal.h.
//   pkp_coop_follow.cpp         the record: adopt, release, the looks that attach, the messages, the claims (lease kinds)
//   pkp_coop_follow_asks.cpp    a member's asks, the authority's answers, the leader's word (Part Ways, a talk)
//   pkp_coop_follow_leave.cpp   the game's leave paths: which leave an escort lets through, the story's releases, a member's leave
//   pkp_coop_follow_owner.cpp   the story step that owns an escort: content -> quest, its state, the owners between sessions
//   pkp_coop_escort_marks.cpp   the game's own story mark of an escort in the save
#pragma once
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace nxrt::games::pkp::coop::follow {

inline constexpr const char* kTag = "pkp";
inline constexpr uint64_t kDataIdOf = 0x27d848;   // (&u16 actor id) -> u16 the character's data id
inline constexpr uint16_t kDataIdMax = 0x3ff;
inline constexpr uint64_t kPlayerSlots = 4;       // player manager + kManagerPlayer + 8 * i: the session's player characters
inline constexpr uint32_t kIndexMax = 0xff;
inline constexpr double kRefusedLineGap = 30.0;

// The story step that owns an escort (pkp_coop_follow_owner.cpp): the content whose record ran its start (contents `dac <id> 3`) and
// that content's quest. RE: modding-docs coop-v2/robustness/RE-Q7-Q9.md Q7.
struct Owner {
    uint16_t content = 0;   // 0: no start was seen (a save mark with no owner in the group-state file)
    uint16_t quest = 0;     // 0: the content has no quest (contents 1..29: content 2 / #7100 starts and releases the professor)
};

struct Escort {
    uint16_t data;        // the creature's data id
    uint8_t slot;         // its leader's session slot
    uint8_t node;         // and node (the authority's own for its own player)
    uint16_t index = 0;   // the creature's save index, as read from the live creature (0: not seen yet); names its row in the save
    bool by_default = false;   // the authority: nobody's story asked for this leader (see pkp_coop_follow.cpp)
    bool from_save = false;    // the authority: found from the save's story mark, no story asked for it in this session
    bool told = false;    // the authority: a failed attach was logged
    double gone_at = 0.0; // the authority: since when its leader's player is not here, for a leader whose node is not known
    Owner owner;          // the story step that owns it (none: a save mark with no owner, a legacy mark)
    lease::Live live = lease::Live::Unknown;   // a member: the authority's check of the owner when it sent the record
    lease::Id claim = 0;  // the authority: its claim (kind escort)
    double yes_since = 0.0;   // the authority: since when its owner's quest has been at 3 without a break (0: not at 3)
};

// A member's ask of the authority, re-sent until the record answers it (census A-214): a story follow, the story's release, its
// leader's dismiss.
enum class Op : uint8_t { Follow = 0, Release = 1, Dismiss = 2 };
struct Ask {
    uint16_t data;          // the creature's data id
    Op op;
    uint8_t slot;           // the asker's session slot (Follow)
    uint16_t content = 0;   // the content whose record asked (Follow)
    lease::Id claim = 0;    // its claim (kind escort.ask, local): re-sent at each look until the record shows it
    bool sent = false;
};

struct Refused {
    uint32_t repeats = 0;   // refusals not logged since the last line
    double line_at = 0.0;
};

struct State {
    std::vector<Ask> asks;          // a member's asks not answered by the record yet
    std::vector<Escort> escorts;    // the authority: the record; a member: the authority's last copy
    std::vector<uint16_t> over;     // the authority: escorts whose claim was given up (released at the next tick, which has a Ctx)
    bool dirty = false;             // the authority: the record changed since it was sent
    bool loaded = false;            // the authority: its first look ran (the saved record of this stage is read; nothing is sent before)
    bool unmarked = false;          // the record's creatures changed since the marks were written (a member: a record arrived)
    bool member = false;            // this process is a member of the session (its marks are in the visiting copy)
    std::vector<uint64_t> ended;    // the authority: the releases its content made, as record (content entry, id) and creature
    double sent_at = -1e9, looked_at = -1e9;
    double listed_at = -1e9;        // the record's last line, and what it said (a change is logged at once)
    std::string listed;
    bool own_call = false;          // this module calls the game's leave: the guard lets it run
    // The authority's refused leaves by (asker, creature, leader): a member's game sends the same leave again at each AI state change
    // of the creature, so a repeat is counted and logged with the next line of its key (at most every kRefusedLineGap).
    std::unordered_map<uint64_t, Refused> refused;
    std::unordered_map<uint64_t, double> kept;   // the leave guard's lines by (creature, caller): one per kRefusedLineGap
};
State& st();

// 0x2a1f44's test of an id: bit 11 clear and (id >> 12) - 1 <= 3 (a player or character id, not the empty one).
inline bool valid_id(uint16_t id) { return !(id & 0x800) && static_cast<uint32_t>((id >> 12) - 1) <= 3; }

uint64_t player_manager();
// The actor id of the player this process's copy of the creature (&u16 actor id) follows, or 0 when it follows nobody here.
uint16_t leader_here(::Ctx* c, uint64_t npc);
// The session's player characters here: the actor id of the one with member index `index` (0: none), and the member index of the
// one with actor id `actor` (-1: none).
struct Players {
    uint16_t of_index = 0;
    int index_of = -1;
};
Players players(uint32_t index, uint16_t actor);
// This process's own player's session slot (kIndexMax: no player).
uint8_t own_slot();
Escort* escort_of(uint16_t data);
// The save index of the creature whose u16 actor id is at npc (0: none).
uint32_t save_index(::Ctx* c, uint64_t npc);
// The u16 actor id at npc names a creature (1..kDataIdMax): its data id, else 0.
uint16_t data_of(::Ctx* c, uint64_t npc);

// The record (pkp_coop_follow.cpp). release: out of the record, its mark and claim gone, and it leaves whoever leads it here.
// story_released: the story released it here (the authority releases it unless the "again" rule keeps it; the member that leads it
// asks the authority). dismissed: its leader's player told it to stop (Part Ways, a talk): the authority releases it when no live
// story step owns it, else refuses with the player's line; a leading member asks the authority. Both return true when the
// creature is no escort here any more.
void release(::Ctx* c, uint16_t data, const char* who);
bool story_released(::Ctx* c, uint16_t data);
// adopt: the creature becomes an escort owned by `o`, of the player that leads it here already, else of the asker (slot, node);
// by_default: nobody's choice (a start the authority ran for a member: that member's own ask leads it). who: for the line.
void adopt(::Ctx* c, uint16_t data, uint8_t slot, uint8_t node, const Owner& o, bool by_default, const std::string& who);
// Is this process's player the escort's leader: on the authority its slot; on a member its node, or its slot with no node known.
bool led_here(const Escort& e);
const char* live_name(lease::Live l);   // "on", "over", "unknown"

// The asks and the leader's word (pkp_coop_follow_asks.cpp). ask: a member's ask, sent at the next send_asks() and again until the
// record answers it; settle_asks: the record arrived, the asks it answers end.
bool dismissed(::Ctx* c, uint16_t data, const char* how);
void ask(uint16_t data, Op op, uint8_t slot, uint16_t content);
void send_asks();
void settle_asks();

// The owner (pkp_coop_follow_owner.cpp).
namespace owner {
// The content -> quest map from the game's quest table (each live quest's content id, 0x11a920): read once, when the table is there.
void learn(::Ctx* c);
// The owner of a start that runs now: the running record's content (actor::running) and its quest. content 0: no record runs.
Owner running();
// The owner of a member's start: its record's content and the quest of that content here.
Owner of_content(uint16_t content);
// Is the owner's story step still on: its quest's state on this process (the authority's save) 3 -> Yes; 4 -> No ("story step over,
// no release came"); 1 / 2 / unreadable, and an owner without a quest or without a start -> Unknown. *state the quest's state (-1).
lease::Live live(const Owner& o, int* state = nullptr);
// "content 293 (quest 224, state 3)", "content 2 (no quest)", "none (a save mark only)".
std::string text(const Owner& o);
// The owners between sessions, by the creature's save index (the group-state file's escort part): put / take one, forget one.
struct Saved {
    uint16_t data = 0;
    uint8_t slot = 0;   // its leader's session slot when it was saved
    Owner owner;
};
void put(uint16_t index, const Saved& v);
bool saved(uint16_t index, Saved* out);
void forget(uint16_t index);
}  // namespace owner

}  // namespace nxrt::games::pkp::coop::follow

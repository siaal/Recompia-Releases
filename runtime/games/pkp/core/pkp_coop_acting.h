// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's acting player (co-op improvement plan 4.6). The game has no "current player" getter: every system that
// asks "the player" reads the player manager's first slot (PM+0x30) inline (about 2,170 sites in 1,120 functions, PLAYERCAP-RE), so the
// authority's game code, run for a member, acts on the authority's own player. ActingAs swaps PM+0x30 with the slot of the member's
// character for its lifetime, so every inline read in game code that runs inside it answers the member's player, and swaps back.
// RE: modding-docs coop-v2/proto-re/ACTING-PLAYER-RE.md.
//
// Scope and limits:
//   - Only on the authority, only on its game thread, only around a synchronous apply (the intents' dispatch, a request's world part,
//     a member's RecordEffects). What the apply queues to run later (a record in the contents scheduler) runs after the swap is undone;
//     that is the actor's job (pkp_coop_actor.h), not this one.
//   - Only when the member's character is in the player manager's slots 1..3 (its member index, character +0x5a38, learned by
//     charown from its asks). Else no swap, one line says why; the apply runs as before.
//   - Co-op's own local_player() keeps answering this process's own player inside a scope (own_player()), so the co-op code that asks
//     "who is this process" is not turned around.
//   - Not what it fixes: the owner gate 0x613d5c (the save's friend record owner against the own id), the can-come test 0x4b1558 (the
//     creature's town flag and the visitor bit) and the follower condition 0x87a (the party manager's +0x198 list through 0x373f58) read
//     no PM slot; see the RE note.
//   - Nesting: the outermost swap holds; an inner scope logs and leaves it.
//
// Lines (tag "Co-op acting:"), each rate-limited per kind (the skipped ones counted): enter (kind, node, index, the slots swapped), no
// swap (why), exit (kind, how long, the slots as found), a changed table at exit.
#pragma once
#include <cstdint>

namespace nxrt::games::pkp::coop::acting {

// The member node's player index (its Link Play index, character +0x5a38), or -1 when the authority has not learned it.
int player_index(int node);

class ActingAs {
public:
    // player_index: the member's index (player_index(node)); kind and node only name the scope in the lines.
    explicit ActingAs(int player_index, const char* kind = "", int node = -1);
    ~ActingAs();
    ActingAs(const ActingAs&) = delete;
    ActingAs& operator=(const ActingAs&) = delete;

private:
    const char* kind_;
    int node_, index_;
    unsigned slot_ = 0;    // the manager slot (1..3) swapped with slot 0; 0: no swap made by this scope
    uint64_t own_ = 0, member_ = 0;
    double at_ = 0;
};

// The authority's own player while a scope is swapped (the character the manager's first slot held), else 0.
uint64_t own_player();

}  // namespace nxrt::games::pkp::coop::acting

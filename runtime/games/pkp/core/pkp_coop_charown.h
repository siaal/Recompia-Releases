// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, Link Play's character ownership answered from our claims (co-op robustness plan, stage V2, slice R3b;
// RE: modding-docs coop-v2/robustness/RE-A4-A5.md section A4).
//
// The game gives an event's characters to the process that plays it: one owner byte per character (the actor's vt+0x468 / vt+0x470,
// a resident's u8 +0x3d0c: a member's Link Play index, 0xff free), which only the host writes for everyone (its setter broadcasts
// SyncCharacterOwnership). A visitor's event setup asked the host for every free character (RequestCharacterOwnership) and its start
// waited for the answers; a teammate's talk or scene that held one made the other's start abort ("someone else is talking").
// Here every member's event setup takes the host's branch (the role rows of 0x476100, pkp_coop_role_table.inc), with no ask, and:
//   - member, at the setup's "every character ready" test: ready = every character of the event is in this world and none is held by
//     another player in our claims: a talk lock (pkp_coop_talk.cpp, lease kind talk) or a running event of another process
//     (SceneHolds, pkp_coop_scenes.cpp). A character with no lock key (no data id, census C-65) is answered from the game's own byte. The game's own answer
//     is logged when it differs.
//   - authority: a member's claim on a character (its talk grant, a character of its running event) writes the game's byte with the
//     member's index through the actor's own setter, which broadcasts it: the member's mirror then reads "mine", the host's IsMine is
//     false, and the host's apply of that member's talk-end entries (0x2197a0: 0x2cb7ec owner == sender, else the whole entry, job,
//     item take and creature changes, is skipped) accepts them. When no claim of the member holds the character any more, the byte goes
//     back to 0xff once the host applied that member's entry for it (the apply frees it itself), or after kClearAfter, only if it still
//     names that member: our end message and the game's entry travel apart, so the free waits for the entry. An "other" talk target
//     (lock key bit 31) has no owner byte in its class: nothing is written.
//   - authority, at its own setup's test, when the game said not ready: a character whose byte names a member that holds no claim on
//     it any more (its free waits for a talk-end entry, or was lost) is taken for the authority's event now, as the game takes a free
//     one, and the setup is ready when no live claim holds any of them. Before, every talk or event of a member left the byte naming
//     it until the late free (kClearAfter, 30 s), and the host's own talk or event with that character was refused by the game
//     ("busy") meanwhile (0.21.0 report, 2026-12-01). A talk-end entry of that member for it arriving after this is dropped (logged).
//   - the member's index is its own NM+0xb3381, sent with every claim ask (TalkAsk, SceneHolds).
//
// The game, 2.0.1a:
//   0x476100 (event setup)            host branch per actor (bit 11 clear, kind 1..4): 0x281360 finds it (none: not ready); IsHost at
//                                     0x47720c and 0x477264 (role rows); own = NM+0xb3381; owner == own: ok; owner 0xff: vt+0x470(own),
//                                     ok; any other owner: not ready. w28 = all ok
//   0x4774e8 (midhook)                `tbz w28, #0, 0x47750c`, x19 = the runner: clear aborts the event (+0xc = 6)
//   0x2af34c (vt+0x470, residents)    the setter (actor, &u8 idx): idx + 1 > 4 returns (0xff passes); writes +0x3d0c; on the host and
//                                     only when it changed, broadcasts SyncCharacterOwnership (0x5345a0)
//   0x21b970 (midhook, in 0x2197a0)   `tbz w0, #0, 0x21b8c8` after 0x2cb7ec(sp+0x240 &u16 actor id, x29-0x24 &u8 sender index, 0):
//                                     w0 clear skips the whole entry
//   0x21b97c (midhook, in 0x2197a0)   `tbz w8, #26`: the entry is applied; w8 its flag word. Bit 25 set came here with no test
#pragma once
#include <cstdint>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::charown {

enum class Cause : uint8_t {
    Talk = 1,    // the member holds the character's talk lock (granted or talking)
    Scene = 2,   // the character is in an event the member's runner plays now (its SceneHolds)
};

// This process's Link Play member index (NM+0xb3381), sent with every claim ask; 0xff when it cannot be read.
uint8_t own_index();

// The authority: node's Link Play index, as its asks state it (from: which ask). An index outside 0..3, or the authority's own, is
// refused with a line and the old one kept.
void learn_index(int node, uint8_t index, const char* from);
// The authority: the member node whose Link Play index (a character's member index) this is, or -1 (the authority's own, or not learned).
int node_of(uint8_t index);
// The authority: the Link Play index learned for member node (its character's member index), or -1 (not learned).
int member_index(int node);
// The authority: node holds the character (lock key, u16 actor id) for cause: the game's byte names node's index from the next frame.
void hold(int node, uint32_t key, uint16_t actor, Cause cause);
// The authority: node's hold for cause ended (why). With no cause left, the byte is freed after kClearAfter if it still names node.
void let_go(int node, uint32_t key, Cause cause, const char* why);

// The hook sites (pkp_coop.cpp).
int on_setup_ready(::Ctx* c);    // midhook 0x4774e8: a member's event setup answered from the claims; the authority's freed of stale bytes
int on_apply_test(::Ctx* c);     // midhook 0x21b970, the authority: a member's talk-end entry applied or dropped by its owner test
int on_apply_bypass(::Ctx* c);   // midhook 0x21b97c, the authority: an entry applied with no owner test (flag bit 25)

// The byte writes and frees (once a frame; the registry holds it in this process's trip window: its world is reloading).
void tick(::Ctx* c);
// The channel's member events (pkp_coop_link.cpp): a node that left lets go of everything; this process's join or leave forgets all.
void on_member(int node, bool joined, bool self);
void reset();

}  // namespace nxrt::games::pkp::coop::charown

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's history census lines (logs only; PROJECT.md 6.8). The census of the shared histories and counters
// (modding-docs coop-v2/HISTORY-CENSUS-RE.md) left rows whose writer or co-op behaviour static reading could not settle. These lines
// settle them from the next tester log; nothing here writes the game or a save.
//
//   building completers  vt+0x4b8 of the building classes, 0x8739f8 (0x327cf68 / 0x327e248: state 0xa) and 0x85ec8c (0x327d8d8:
//                        state 0xc): entry with its caller (LR), the visitor bit, the build slot and +0x51 before, and +0x51 the
//                        next frame. On a visitor both only send (vt+0x4f8); the authority applies through 0x862ee0.
//   the authority's apply 0x862ee0 (vt+0x428; x0 the building, w1 the state, w2 force, w3 the sender): every call for state 0xa or
//                        below the building's +0x51 is held for the frame; the commit 0x86322c (SetBuildState) of the same building
//                        and state marks it taken. One not taken by the next frame is a refusal, with its +0x51 and force.
//   crop history         its only writer 0x1f21b8 (x1 kind, w2 id, x6 a u16): entry with the visitor bit and LR; and the 0x400
//                        bytes of m_cropHistory R+0x6d7374 watched on every process (which process's history changes)
//   honey gift record    0x9a8fc8 (w1 species, w2 the option index, a member index): entry with the record's own copy R+0x73b1ca
//                        and a visitor's mirror R+0x17184b2 before, and after the next frame; both copies watched on every process
//   relic-complete flag  m_RelicCompleteEventWatchedFlag R+0x7416de: no writer found in the lift; its byte watched on every process
// The watches log a baseline at each session start and every change. Entry lines are rate-limited per site (kWindowLines a window),
// with the count left out.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::census {

// The entry hooks (pkp_coop.cpp, Site::Census; site: its main offset). Each returns 0: the game's own function runs.
int on_site(::Ctx* c, uint64_t site);
// The commit site 0x86322c (pkp_coop.cpp, Site::BuildCommit, before builddone's): marks a held apply as taken.
void on_commit(::Ctx* c);
// The deferred "after" lines, the refusals and the watches (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change(bool joined, bool authority);
void reset();

}  // namespace nxrt::games::pkp::coop::census

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the game's minigame state watched (lines only, PROJECT.md 6.8). Zorua's hide-and-seek ("Sneaking", #1191)
// is not settled: an online game starts with a poll of kind 4 (5 is jump rope, pkp_coop_polls.cpp), whose end 0x5820bc reaches
// 0xd8360, which writes the minigame state's +0x510 / +0x511; MinigameCommand (host 0x55177c) runs it from there. Nothing of ours relays
// that state, and a tester log could not tell whether a game started at all. So, in a session, every process logs the state's change:
// X = **(main+0x3483b90) (modding-docs coop-v2/VISITOR-SERVICES-RE.md 14a, WAVE-1206-RE.md K): the two halves' kinds +0x220 / +0x221
// (+0x10 half) and +0x350 / +0x351 (+0x240 half), +0x510 / +0x511, 0xd7818(X) (1: the +0x240 half runs a game, 0xff: neither) and
// 0x16918(X, own index) (this player is in a minigame), with the first bytes of the Sneaking save blocks (R+0x6bec06, the visitor's
// R+0x1718602). Read-only; at most one line every kMinInterval seconds (the last state is the one logged).
#pragma once

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::minigame {

// Once a frame, game thread (the parts table): the watch; out of a session it forgets what it saw.
void tick(::Ctx* c);
void reset();

}  // namespace nxrt::games::pkp::coop::minigame

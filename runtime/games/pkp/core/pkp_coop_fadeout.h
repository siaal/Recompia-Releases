// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's watch on a story event chain that ends with the picture faded out and nothing to bring it back.
//
// 46 event scripts end on a fade out (command 0x1b after their last 0x1a), and the game brings the picture back in one of three
// ways: the next event's setup 0x47ca04 fades in (its row byte +0x27 bit 0 or runner +0x2006 bit 1), a stage load the event asked
// for fades in (0x2319b0), or the event runner's cleanup 0x47f360 fades the slot in at its tail (0x480124..0x4801dc: runner +0x2006
// bit 1 clear, byte FM+0x327f19 == 0, no stage-change request, the minigame state's 0xd7818 >= 2 and +0x510 >= 2, slot == 0xbde18()
// (always 0), the slot faded out 0xaa01c8 -> 0xa9fa34(1.0, slot, 0, 0, 0)). Event 2289 (scene 1967, the sky tower's completion,
// content 693 record 10) is `1b 1.0, 1f, a1 0` and nothing follows it: only the cleanup's tail can bring the picture back. Tester
// logs (#1117's tower, 0.22.5) show it never did, on the host's own record, with a member and alone: the picture stayed black, the
// player's camera never turned again (the event hold never let go), for 34 s and 141 s until the game was closed. The cleanup's
// fade-in was never seen in any tester log. Its gates are logged at each such chain end (0x47f360 has no hook site).
//
// So, in a session, on this process's own screen (slot 0): when slot 0's runner goes idle after an event while the picture stands
// faded out, the chain end is remembered and the cleanup's gate values are logged (two as last read during the event, all as read
// now). If after kGrace seconds nothing has brought it back (no event started, no stage-change request, no talk, no time-zone fade
// owed by the clock tick 0x1f9e68, the trip window over, no fade running), the cleanup's own call is made: 0xa9fa34(1.0, 0, 0, 0, 0)
// (a talk or a running fade past the grace is named every kWaitEvery seconds). Nothing is
// saved: a save reloaded before such a scene plays it again and is lifted the same way.
// A generic watch covers slots 0 and 1 and a picture left out with no chain end seen here: faded out kGenericMax (20 s) with no event
// running, no stage-change request, no trip window, no talk and no fade running: the same fade-in (at most 3 per slot and session).
// A room watch (#1220) covers a house / the Center: the door's passage 0x7adc60 fades out (0xa9fcc4 from 0x7ae17c, state 6) and never
// fades in; the slot's room sequence does (entering 0x95a608 states 0..9, 0x95c180 -> 0xa9fa34; leaving 0x95b258 states 10..19). The
// game's visitor path waited there, with no deadline, for the host's AccessRoom_Response (sequence answer -1 until 0x95d120 sets 1);
// members now take the host's local path (role rows "room"). Backstop: a sequence kGrace seconds in one state with the picture out
// gets the same fade-in, once per state, logged with the state, room and answer it waited on.
#pragma once
#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::fadeout {

// Watches slot 0's runner and the fade once a frame; lifts a faded picture left by an ended chain.
void tick(::Ctx* c, bool in_game);
void reset();

}  // namespace nxrt::games::pkp::coop::fadeout

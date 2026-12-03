// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, native touch: the cursor walk, the fallback for a tap on a screen with no adapter (pkp_menu_walk.cpp). The game's
// selection is stepped to the touched entry with the d-pad, one step at a time, reading after each step where it went; the button
// asked for is pressed only once the game's own selection is on that entry. When that cannot be established the walk stops and presses
// nothing: a missed tap does nothing rather than act on another entry.
#pragma once
#include <cstdint>

#include "play_types.h"

namespace nxrt::games::pkp::menu_walk {

void install();   // the touch feature's install (in every touch mode)
// Main thread: walk to entry pane `pane` (a pane of the touch map's current picture, touch_map::Where::pane of an Unmapped hit), then
// press `then`. False (nothing started, logged) when no list or no way to read the selection is found. Replaces a walk under way.
bool start(uint64_t pane, play::Act then);
// Main thread, once a frame: the button to press this frame (a d-pad step or `then`), Act::None while waiting or when no walk runs.
play::Act step();
void stop();   // main thread: the walk under way presses nothing more
#if NXRT_TESTTOOLS
void set_dry_run(bool on);   // test probe: a walk that reaches its entry logs `then` and presses nothing
#endif

}  // namespace nxrt::games::pkp::menu_walk

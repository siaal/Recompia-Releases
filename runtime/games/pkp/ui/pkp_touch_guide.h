// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, the touch modes: in Full the world's bottom-left prompt list (Bag, Menu) is held shown (pkp_touch_guide.cpp), so the two
// screens a finger needs most are always reachable. The game hides the list for a few seconds after every walk or action.
#pragma once
#include <cstdint>

struct Ctx;

namespace nxrt::games::pkp::touch_guide {

// Game-frame tick only, touch mode not Off. world: no screen on player 1's stack and the player loaded (the touch map is told whether
// the list reads shown); hold: the list is held shown (touch mode Full; in Surfaces the game shows and hides it as its own).
void tick(::Ctx* c, uint64_t base, bool world, bool hold);

}  // namespace nxrt::games::pkp::touch_guide

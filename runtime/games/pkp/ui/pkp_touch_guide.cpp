// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, native touch: the world's prompt list held shown (pkp_touch_guide.h). No hook site is needed (the Android build's
// library has none there): the touch feature's tick does what the list's own frame update (main+0xf62efc) does
// when its timer runs out, whenever the list reads hidden or hiding (+kWidgetShown not 1 / 2): it runs the timer out and calls the
// game's show. Only while the update's first condition holds, kHudAllows(player) (the world HUD's widget up and active; the caller
// already requires no screen on the stack and the player loaded): where it fails the list is left alone.
// What stays the game's (at 60 fps):
// - Standing: without the timer write the update hid the list again in every frame (state 3 at each tick for seconds after the bag
//   closed); with it the list stays shown.
// - While the player's state lacks the "guide may show" bit (a walk, an action, and about 0.95 s after a screen closes) the update
//   hides the list in every frame and the tick shows it again: each restarts its animation, so a list that was shown mostly stays
//   drawn (in 5 of 6 frames during a walk) and a hidden one (after a screen) only flickers in; it is steady once the bit is back.
//   Showing it at once instead (the show with no in-animation, +0x20 = -1 around the call) drew it sliding out: not used.
// - So the list cannot be held drawn through that second (at 20 fps it stays hidden 1.05 to 1.6 s after a close: the bit comes back
//   about 1.05 s after it, the in-animation takes another 0.35 s). The tick tells the touch map when the list reads shown (state
//   2) and the touch map keeps its frames then and takes taps on them while the game hides it (ui/pkp_touch_map.h remember).
#include "ui/pkp_touch_guide.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "ui/pkp_touch_map.h"

#include "nxrt/log.h"

namespace nxrt::games::pkp::touch_guide {
namespace {

constexpr const char* kTag = "touch";

using guest::ok;
using guest::rd;

struct State {
    bool missing_logged = false;
    uint64_t shows = 0;
};
State g;

// Player 1's prompt list widget from the UI object list (entry kClassPromptList, as main+0xff121c finds class 0x8c), 0 when a link
// is missing or the vtable is another class's.
uint64_t widget(uint64_t base) {
    const uint64_t owner = guest::deref(base + layout::kUiOwner);
    if (!ok(owner, layout::kUiCount + 8) || rd<uint64_t>(owner + layout::kUiCount) <= layout::kClassPromptList) return 0;
    const uint64_t entry = guest::deref(rd<uint64_t>(owner + layout::kUiList) + layout::kClassPromptList * 8ull);
    const uint64_t holder = guest::deref(entry);
    if (!ok(holder, 16) || rd<uint64_t>(holder + 8) == 0) return 0;
    const uint64_t w = guest::deref(rd<uint64_t>(holder));
    return ok(w, layout::kPromptListTimer + 4) && rd<uint64_t>(w) == base + layout::kPromptListVtable ? w : 0;
}

}  // namespace

void tick(::Ctx* c, uint64_t base, bool world, bool hold) {
    const uint64_t w = world ? widget(base) : 0;
    touch_map::set_prompt_list_shown(w && rd<int32_t>(w + layout::kWidgetShown) == layout::kWidgetStateShown);   // the touch map keeps its frames then
    if (!world || !hold) return;
    if (!w) {
        if (!g.missing_logged) NXLOG_I(kTag, "touch guide: no prompt list widget of class 0x%x, the list is left alone", layout::kClassPromptList);
        g.missing_logged = true;
        return;
    }
    const int32_t state = rd<int32_t>(w + layout::kWidgetShown);
    if (state == layout::kWidgetShowing || state == layout::kWidgetStateShown) return;   // showing or shown: a show now would restart its animation
    const uint64_t sp = guest::scratch(c);
    const uint64_t player = guest::call(c, base + layout::kWidgetPlayer, w + layout::kWidgetPlayerArg, 0, 0, 0, 0, sp) & 0xff;
    if (!(guest::call(c, base + layout::kHudAllows, player, 0, 0, 0, 0, sp) & 1)) return;
    // The timer run out: the update leaves a shown list shown while the player stands (it hides it again only while the timer runs
    // or the player acts, and then reloads the timer itself).
    guest::wr<float>(w + layout::kPromptListTimer, 0.f);
    guest::call(c, base + layout::kWidgetShow, w, 0, 0, 0, 0, sp);
    if (g.shows++ % 600 == 0) NXLOG_I(kTag, "touch guide: prompt list shown from state %d (%llu shows so far)", state, static_cast<unsigned long long>(g.shows));
}

}  // namespace nxrt::games::pkp::touch_guide

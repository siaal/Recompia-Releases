// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, touch input: the touch mode (pkp_touch_mode.h). Logs under the tag "touch", Info: the first decision "touch mode: <m>
// (setting <s>, pads <n>, touch <0|1>)", a change "touch mode: <old> -> <new> (...)"; a setting saved with no mode change logs nothing
// and is still sent to the app (its overlay keys the pad-disconnect rule on auto).
#include "input/pkp_touch_mode.h"
#include "core/pkp_settings.h"

#include <atomic>
#include <cstdio>
#include <string>

#include "nxrt/log.h"
#include "nxrt/notices.h"

namespace nxrt::games::pkp::touch_mode {
namespace {

constexpr const char* kTag = "touch";
constexpr uint32_t kAppTouchMode = 1;                   // GameHost::app_message what: 0x8101
constexpr uint64_t kPadGoneNs = 1000ull * 1000000ull;   // auto: the pad count at 0 this long before Surfaces turns Full
constexpr const char* kSettingNames[] = {"auto", "hybrid", "full", "off"};   // in Setting order: the Spec's choices

struct State {
    std::atomic<Mode> mode{Mode::Off};
    std::atomic<uint32_t> swaps{0};
    std::atomic<bool> touch{false};
    // main thread
    bool started = false, warned = false;
    uint32_t epoch = 0, gen = 0;
    Setting setting = Setting::Off;
    uint64_t due_ns = 0;   // a pad-gone change waits until then (0: none waits)
};
State g;

Setting read_setting() {
    const std::string v = settings::get_str(settings::Key::TouchMode);
    for (int i = 0; i < 4; ++i)
        if (v == kSettingNames[i]) return static_cast<Setting>(i);
    if (!g.warned) NXLOG_W(kTag, "touch mode: [pkp] touch_mode '%s' is none of auto hybrid full off: off", v.c_str());
    g.warned = true;
    return Setting::Off;
}

Mode decide(Setting s, const play::InputDevices& d) {
    if (!d.touch) return Mode::Off;
    switch (s) {
        case Setting::Auto: return d.pads > 0 ? Mode::Surfaces : Mode::Full;
        case Setting::Hybrid: return Mode::Surfaces;
        case Setting::Full: return Mode::Full;
        case Setting::Off: break;
    }
    return Mode::Off;
}

}  // namespace

Mode now() { return g.mode.load(std::memory_order_relaxed); }
Setting setting() { return g.setting; }
bool touch_known() { return g.touch.load(std::memory_order_relaxed); }
uint32_t swaps() { return g.swaps.load(std::memory_order_relaxed); }

const char* name(Mode m) {
    static const char* const kNames[] = {"off", "surfaces", "full"};
    return kNames[static_cast<int>(m)];
}
const char* name(Setting s) { return kSettingNames[static_cast<int>(s)]; }

bool update(play::GameHost* host, uint64_t now_ns) {
    const play::InputDevices d = host->input_devices();
    const uint32_t gen = settings::generation();
    const bool moved = !g.started || d.epoch != g.epoch || gen != g.gen;
    if (!moved && !(g.due_ns && now_ns >= g.due_ns)) return false;
    const Setting before = g.setting;
    if (!g.started || gen != g.gen) g.setting = read_setting();
    g.epoch = d.epoch;
    g.gen = gen;
    g.touch.store(d.touch, std::memory_order_relaxed);
    const Mode cur = now(), want = decide(g.setting, d);
    const bool setting_moved = g.started && g.setting != before;
    const int value = static_cast<int>(want) | static_cast<int>(g.setting) << 4;
    // the pad count fell to 0 in auto (the setting unchanged): wait from the update that first saw it
    if (g.started && !setting_moved && g.setting == Setting::Auto && cur == Mode::Surfaces && want == Mode::Full) {
        if (!g.due_ns) g.due_ns = now_ns + kPadGoneNs;
        if (now_ns < g.due_ns) return false;
    }
    g.due_ns = 0;
    char facts[64];
    std::snprintf(facts, sizeof facts, "setting %s, pads %u, touch %d", name(g.setting), static_cast<unsigned>(d.pads),
                  d.touch ? 1 : 0);
    if (!g.started) {
        g.started = true;
        g.mode.store(want, std::memory_order_relaxed);
        NXLOG_I(kTag, "touch mode: %s (%s)", name(want), facts);
        host->app_message(kAppTouchMode, value);
        return false;
    }
    if (want == cur) {
        if (setting_moved) host->app_message(kAppTouchMode, value);
        return false;
    }
    g.mode.store(want, std::memory_order_relaxed);
    g.swaps.fetch_add(1, std::memory_order_relaxed);
    NXLOG_I(kTag, "touch mode: %s -> %s (%s)", name(cur), name(want), facts);
    static const char* const kNotice[] = {"Touch: off", "Touch: hybrid", "Touch: full"};
    notices::post("touch", kNotice[static_cast<int>(want)], 1.0);
    host->app_message(kAppTouchMode, value);
    return true;
}

}  // namespace nxrt::games::pkp::touch_mode

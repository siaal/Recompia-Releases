// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, native touch: press feedback (pkp_touch_feedback.h).
// The highlight is a dark press: a soft lilac-black veil grows from the finger's point over
// kGrowNs until it fills the entry's shape, stays while the finger is down and fades out over kFadeNs after the lift. Lists and slots
// get it on top of the game's own cursor, which moves to the entry as before.
// The shape is the entry's rectangle (touch_map::Where x0..y1, canvas pixels of the 1920 x 1080 UI plane) inset by kInsetPx on every
// side, rounded (a prompt, a page button or a round slot: half its shorter side, a pill or a circle; any other entry kRadiusPx), with
// a feathered edge kFeatherPx wide inside the inset: a rectangle a few pixels off the drawn button never darkens past it and never
// shows a line. The canvas draws no gradient and clips only to rectangles, so the feather is kLayers rounded fills, each kFeatherPx /
// kLayers smaller than the one before and of the alpha that sums to kAlpha in the middle; the ripple is the same layers over a rounded
// rectangle that goes from a small disc at the finger to the shape: its four edges and its corner radius are interpolated together.
// A rounded rectangle is a rectangle grown by a disc, so the interpolation of two of them is one (the Minkowski blend), and it lies
// inside the shape whenever both ends do: the start disc's centre is the finger kept in the shape's core (the shape shrunk by its
// corner radius) and its radius is at most the shape's, so the ripple never shows past the shape, on round slots and icons too.
// Canvas pixels map to the picture as the hit test maps them back (menu_picture::from_canvas; the overlay canvas is the picture
// rectangle, so its width / height is the picture's aspect), so every size here scales with the UI.
// Threads: press / release / frame on the main thread publish the state under a mutex; the presenting thread reads a copy.
#include "ui/pkp_touch_feedback.h"
#include "ui/pkp_menu_picture.h"
#include "ui/pkp_screens.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#include "nxrt/frame_limiter.h"

namespace nxrt::games::pkp::feedback {
namespace {

using touch_map::Hit;

// tuning (canvas pixels at the 1080 p UI plane)
constexpr uint32_t kTint = 0x281e4600;        // 0xRRGGBB00: deep lilac-black (40, 30, 70)
constexpr float kAlpha = 0.20f;               // at full fill, in the middle of the shape
constexpr float kInsetPx = 3.f;               // the shape: the entry's rectangle inset by this on every side
constexpr float kFeatherPx = 4.f;             // its soft edge, inside the inset
constexpr float kRadiusPx = 12.f;             // corner radius of a list entry's shape (prompts and round slots: a pill or a circle)
constexpr int kLayers = 4;                    // fills that make the feather
constexpr float kRippleStart = 0.2f;          // the ripple's half size at the press, of the shape's larger half size
constexpr uint64_t kGrowNs = 150'000'000;     // from the press to the full fill
constexpr uint64_t kFadeNs = 200'000'000;     // the fade after the finger lifts
constexpr int kTapStrength = 1, kDropStrength = 2;   // GameHost::haptic

struct Shown {
    bool on = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // canvas pixels: the shape, inset
    float radius = 0;                       // its corner radius
    float fx = 0, fy = 0;                   // the finger's point, canvas pixels, inside the shape
    uint64_t pressed_ns = 0, released_ns = 0;   // released 0 while the finger is down
};

struct State {
    play::GameHost* host = nullptr;
    screens::Top screen{};   // the top screen the highlight was pressed on (main thread)
    std::mutex m;
    Shown shown;
};
State g;

void set(const Shown& s) {
    std::lock_guard<std::mutex> lock(g.m);
    g.shown = s;
}

Shown get() {
    std::lock_guard<std::mutex> lock(g.m);
    return g.shown;
}

// Its alpha now: kAlpha while the finger is down, fading to 0 over kFadeNs after it lifted.
float alpha_of(const Shown& s, uint64_t now) {
    if (!s.on) return 0.f;
    if (!s.released_ns) return kAlpha;
    const uint64_t t = now > s.released_ns ? now - s.released_ns : 0;
    return t >= kFadeNs ? 0.f : kAlpha * (1.f - static_cast<float>(t) / kFadeNs);
}

// How far the ripple has grown, 0..1 (eased out).
float grown_of(const Shown& s, uint64_t now) {
    const float t = std::clamp(static_cast<float>(now > s.pressed_ns ? now - s.pressed_ns : 0) / kGrowNs, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t);
}

bool round_entry(const touch_map::Where& w) {
    if (w.hit == Hit::Prompt || w.hit == Hit::PageButton) return true;
    if (w.hit != Hit::Entry) return false;   // item slots, main menu icons and Pokedex cells are discs
    return w.target.family == select::Family::HudPouch || w.target.family == select::Family::MainMenu || w.target.screen == screens::Kind::Bag ||
           (w.target.screen == screens::Kind::Dex && w.target.selector == 0 &&   // a Pokedex cell (a Habitat Dex card is wider than tall)
            std::fabs((w.x1 - w.x0) - (w.y1 - w.y0)) < 0.1f * (w.x1 - w.x0));
}

}  // namespace

void install(play::GameHost* host) {
    g.host = host;
    g.screen = {};
    set({});
}

void remove() {
    g.host = nullptr;
    set({});
}

void press(const touch_map::Where& w, const screens::Top& screen, float u, float v, float aspect) {
    if (w.hit != Hit::Entry && w.hit != Hit::Prompt && w.hit != Hit::PageButton) return;
    g.screen = screen;
    Shown s;
    s.on = true;
    s.x0 = w.x0 + kInsetPx;
    s.y0 = w.y0 + kInsetPx;
    s.x1 = std::max(s.x0, w.x1 - kInsetPx);
    s.y1 = std::max(s.y0, w.y1 - kInsetPx);
    const float half = 0.5f * std::min(s.x1 - s.x0, s.y1 - s.y0);
    s.radius = w.radius >= 0.f ? std::min(w.radius, half) : round_entry(w) ? half : std::min(kRadiusPx, half);
    menu_picture::to_canvas(u, v, aspect, &s.fx, &s.fy);
    s.fx = std::clamp(s.fx, s.x0, s.x1);   // a grown margin's finger lands beside the shape
    s.fy = std::clamp(s.fy, s.y0, s.y1);
    s.pressed_ns = FrameLimiter::now_ns();
    set(s);
    if (g.host) g.host->haptic(kTapStrength);
}

void release() {
    std::lock_guard<std::mutex> lock(g.m);
    if (g.shown.on && !g.shown.released_ns) g.shown.released_ns = FrameLimiter::now_ns();
}

void dropped() {
    if (g.host) g.host->haptic(kDropStrength);
}

void frame(const screens::Top& t) {
    if (!get().on) return;
    if (t.screen != g.screen.screen || t.kind != g.screen.kind) set({});
}

bool overlay_active() { return alpha_of(get(), FrameLimiter::now_ns()) > 0.f; }

void overlay_draw(gfx::OverlayCanvas& c) {
    const Shown s = get();
    const uint64_t now = FrameLimiter::now_ns();
    const float a = alpha_of(s, now);
    if (a <= 0.f || c.height() <= 0.f) return;
    const float aspect = c.width() / c.height();
    float ox, oy, kx, ky;   // canvas -> overlay pixels: x * k + o (from_canvas is linear)
    menu_picture::from_canvas(0.f, 0.f, aspect, &ox, &oy);
    menu_picture::from_canvas(1.f, 1.f, aspect, &kx, &ky);
    const float sx = (kx - ox) * c.width(), sy = (ky - oy) * c.height();
    ox *= c.width();
    oy *= c.height();
    // the ripple: from a disc at the finger (kept in the shape's core) to the shape, edges and corner radius blended together
    const float R = s.radius, half = 0.5f * std::max(s.x1 - s.x0, s.y1 - s.y0);
    const float cx = std::clamp(s.fx, s.x0 + R, std::max(s.x0 + R, s.x1 - R)), cy = std::clamp(s.fy, s.y0 + R, std::max(s.y0 + R, s.y1 - R));
    const float r0 = std::min(R, kRippleStart * half);
    const float t = grown_of(s, now), u = 1.f - t;
    const float x0 = u * (cx - r0) + t * s.x0, x1 = u * (cx + r0) + t * s.x1;
    const float y0 = u * (cy - r0) + t * s.y0, y1 = u * (cy + r0) + t * s.y1;
    const float rad = u * r0 + t * R;
    const float layer = 1.f - std::pow(1.f - std::clamp(a, 0.f, 1.f), 1.f / kLayers);
    const uint32_t rgba = kTint | static_cast<uint32_t>(layer * 255.f + 0.5f);
    for (int k = 0; k < kLayers; ++k) {
        const float in = kFeatherPx * static_cast<float>(k) / kLayers;
        const float lx0 = x0 + in, lx1 = x1 - in, ly0 = y0 + in, ly1 = y1 - in;
        if (lx1 <= lx0 || ly1 <= ly0) break;
        const float lr = std::min({std::max(0.f, rad - in), 0.5f * (lx1 - lx0), 0.5f * (ly1 - ly0)});
        c.fill(ox + lx0 * sx, oy + ly0 * sy, ox + lx1 * sx, oy + ly1 * sy, rgba, lr * std::min(sx, sy));
    }
}

}  // namespace nxrt::games::pkp::feedback

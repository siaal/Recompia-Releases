// SPDX-License-Identifier: GPL-3.0-or-later
// Touch input (pkp_touch.h). Each frame starts with the touch mode's update (input/pkp_touch_mode.h): a swap ends every gesture under
// way, every finger still down (menu side too) presses nothing more until it lifts, a pending select is cancelled, a bag carry ends
// with B and the output is zero that frame; in Off the fingers are taken and dropped and the game-frame tick does nothing. Until the
// first game-frame tick after a swap has run (State::ticked) a finger that lands gets no side: the touch map's snapshot and picture
// are from before the swap (in Off the tick skips touch_map::tick). Play mode hands
// over every finger on the picture once a frame (play_game.h GameHost::fingers: those down, and once each one lifted since the last
// call). Each finger is logged under the tag "touch" when it lands ("finger down", with its
// picture point) and when it lifts ("finger up"); a finger that landed and lifted between two frames is logged as both.
// The game's top screen of player 1 (ui/pkp_screens.h) is read in the game-frame tick (the game thread, not the main thread; the main
// thread reads only the tick's ui/pkp_touch_map.h Snapshot) and logged when the screen, its kind or its entry count changes ("screens: top ..."; the bag's line shows the cursor it opened with,
// a cursor move logs nothing; the count catches a bag still being built, which first reads -1). The same tick runs the pending
// direct select (ui/pkp_select.h), reads what the touch map's entry rules need (ui/pkp_touch_map.h), holds the world's prompt list
// shown (ui/pkp_touch_guide.h) and captures the render view the world's finger rays go through (render/pkp_view_projection.h).
//
// A finger belongs to one side from where it lands until it lifts (this file is the one owner of the finger list):
//   menu   a screen is on player 1's stack (touch_map::Snapshot::menu_up), or in the world it landed on a HUD entry or prompt the touch map knows
//          (the handy bag row, the prompt list, the move wheel's centre): the menu gestures (ui/pkp_menu_touch.h)
//   world  no screen and anything else: the gestures below
//   photo  photo mode is the top screen and it landed on none of its buttons or prompts: look and pinch (input/pkp_touch_photo.h),
//          in both touch modes; the look is the right stick as the world camera's, lifted past the photo camera's own dead zone
//   grown  in the world on a prompt's grown thumb margin (ui/pkp_touch_map.h Where::grown): undecided until it lifts as a tap (the
//          prompt's button) or moves or is held (then the stick or the world, as it would have been without the margin)
//   edge   it landed within kEdgeBand of the picture's outer edge on no entry, prompt or page button: no gesture, no menu action (no
//          Back for a tap outside a menu's panels there). A hot, USB-connected touch panel can report hundreds of 30 to 60 ms
//          phantom contacts at its extreme edge, which would be A taps, ZR holds and camera turns; a thumb that starts the stick or
//          the camera lands further in.
// When a screen opens or closes, or the player is unloaded or loaded (a door), the gestures under way end: the menu side drops its
// gesture (screens only), the world side lets go of the sticks, the held buttons and the finger's aim, and the fingers still down
// press nothing more until they lift.
//
// World gestures (only while the local player is loaded, aim::player_live: indoors too, where play mode's "in game" is false), in
// touch mode Full:
//   stick   a finger landing in the left kStickZone of the picture, or in the margin beside it (u < kStickMargin), when none is the
//           stick yet: the left stick, centred where it landed and following a thumb that runs past its edge; pushed to the edge it
//           also holds B (run). A thumb meant for the stick lands up to u 0.41, past the zone: in the margin a tap presses nothing
//           (logged, a world A there would be a stray press) and a drag drives the stick, as a thumb there means
//   world   anywhere else, one finger at a time:
//             lifted within kTapNs without moving   a tap: A, unless it landed in the stick's margin (a second finger while
//                                                    another is the stick), or A is on a prompt (touch_map::a_on_prompt: an in-hand item's actions
//                                                    are tapped themselves, a stray tap must not press them), or it was down for
//                                                    less than kMinTapNs by its own times (a phantom contact, not a finger)
//             held still kHoldNs                     ZR held while it stays down (use the move), aimed at the block under the finger
//                                                    (aim::set_pointer; the ray follows a sliding finger)
//             moved first                            the camera: the right stick by the finger's speed
// In touch mode Surfaces the pad plays the world: no stick (a finger anywhere in the world is the world side, a grown margin's
// fallback too), a world finger that moved past the slop is the camera and nothing else (a tap presses nothing, logged "-> nothing
// (mode 1)"; a hold starts nothing); the game's own parts (the menu side above, a grown margin's tap) take taps as in Full.
// The camera's speed and inverts are [pkp] touch_camera_speed / _invert_x / _invert_y in both touch modes, read again when the
// settings' generation moved.
// A canceled finger (play::Finger::canceled) ends its gesture with no tap on either side.
// Menu-side fingers get press feedback (ui/pkp_touch_feedback.h, from the menu gestures); world gestures get none.
// Logs: "world touch: tap ...", "world touch: hold ...", "world touch: camera speed ..." (the camera keys, read at the first touch
// frame and at every settings change), "world touch: let go (...)", "world touch: release all (...)"; the aim module logs the cell an
// action starts aimed at while the finger aims.
#include "input/pkp_touch.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "input/pkp_aim.h"
#include "input/pkp_touch_mode.h"
#include "input/pkp_touch_photo.h"
#include "render/pkp_view_projection.h"
#include "ui/pkp_menu_picture.h"
#include "ui/pkp_menu_touch.h"
#include "ui/pkp_screens.h"
#include "ui/pkp_select.h"
#include "ui/pkp_touch_drag.h"
#include "ui/pkp_touch_feedback.h"
#include "ui/pkp_touch_guide.h"
#include "ui/pkp_touch_map.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "nxrt/frame_limiter.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

using play::Act;

constexpr const char* kTag = "touch";
constexpr size_t kMaxFingers = 16;   // play mode keeps at most 16 fingers (play_events.cpp)
constexpr uint64_t kMs = 1000000;
// tuning (distances in picture heights)
constexpr float kStickZone = 0.38f;          // of the picture's width: a finger landing left of it is the stick
constexpr float kStickMargin = 0.46f;        // of the width: in the margin beside the zone too; a tap there presses nothing, logged
constexpr float kStickRadius = 0.11f;        // full deflection
constexpr float kStickDead = 0.18f;          // of the radius
constexpr float kRunAt = 0.97f;              // deflection from which B (run) is held
constexpr float kSlop = touch_map::kTapSlop;   // a finger that moved less than this has not moved
constexpr uint64_t kTapNs = touch_map::kTapNs, kHoldNs = 230 * kMs;
constexpr uint64_t kAimKeepNs = 150 * kMs;   // the finger's aim outlives a hold by this (the action's start reads it)
constexpr float kCamFull = 1.2f;             // finger speed (heights per second) of a full right stick at touch_camera_speed 100
constexpr float kCamSmooth = 0.5f, kCamDead = 0.02f, kPadDead = 0.12f;
constexpr float kPhotoDead = 0.26f;          // the photo camera ignores |stick| <= 0.25 (input/pkp_photo_camera.cpp): a slow drag still turns
// Phantom contacts (see the header): the band at the picture's edge, in picture heights from each edge (16 px of a 1080 px picture,
// thinner than any finger that means to start a gesture there), and the shortest contact a world tap takes as a finger (phantoms run
// 30 to 60 ms, so the band does most of the work; a deliberate quick tap is about 50 ms and up).
constexpr float kEdgeBand = 0.015f;
constexpr uint64_t kMinTapNs = touch_map::kMinTapNs;

// Dead: no gesture (a third world finger, or one whose gesture a screen change ended); Edge: no gesture, landed in the edge band;
// Grown: in the world on a prompt's grown thumb margin, undecided: a tap there is the prompt, anything else its `fallback` side
enum class Side { Menu, Stick, World, Dead, Edge, Grown, Photo };
const char* side_name(Side s) {
    static const char* const kNames[] = {"menu", "stick", "world", "none", "edge", "grown", "photo"};
    return kNames[static_cast<int>(s)];
}
enum class Gesture { Pending, Camera, Hold };

struct Track {
    uint64_t id = 0;
    Side side = Side::Dead;
    Gesture gesture = Gesture::Pending;
    float u0 = 0, v0 = 0, u = 0, v = 0;   // where it landed (the stick's centre, moved along by a thumb past the edge), now
    uint64_t down_ns = 0;
    float lu = 0, lv = 0;                 // where it landed (kept)
    Act act = Act::None;                  // Grown: the prompt's button
    Side fallback = Side::Dead;           // Grown: the side it would have had without the grown margin
};

// What the world fingers press this frame.
struct Out {
    float lx = 0, ly = 0, tx = 0, ty = 0;
    uint64_t held = 0;
    bool dragging = false, aiming = false;
};

struct State {
    play::GameHost* host = nullptr;
    uint64_t base = 0;
    screens::Top top{};   // the top screen last logged, and its entry count (game thread only)
    int top_count = -2;   // -2: nothing logged yet (a count reads -1 when unknown)
    bool menu = false;    // a screen was on the stack at the last frame (main thread)
    bool live = false;    // the world gestures were live at the last frame (no screen, the player loaded)
    Track tracks[kMaxFingers];
    size_t count = 0;
    float cam_x = 0, cam_y = 0;
    uint64_t last_ns = 0, aim_until = 0;   // the previous frame; the finger's aim is cleared after aim_until (0: not set)
    std::mutex view_m;
    view_projection::View view;            // captured by the game-frame tick
    std::atomic<uint32_t> ticked{0};       // touch_mode::swaps() at the start of the last game-frame tick that ran in a touch mode
    float out[4] = {};                     // the last touch_output: lx, ly, rx, ry, and its held buttons (the probe's "x touch")
    uint64_t out_held = 0;
    uint32_t cam_gen = ~0u;                // settings::generation() the camera keys below were read at
    float cam_speed = 0.f, cam_sx = 1.f, cam_sy = 1.f;   // touch_camera_speed / 100 (0 until the first frame reads the keys); -1 for an inverted axis
};
State g;

bool has(Side s) {
    return std::any_of(g.tracks, g.tracks + g.count, [s](const Track& t) { return t.side == s; });
}

bool in_edge_band(const play::Finger& f) {
    const float du = kEdgeBand / f.aspect;
    return f.u < du || f.u > 1.f - du || f.v < kEdgeBand || f.v > 1.f - kEdgeBand;
}

// The side of a world finger outside the stick: the world (the camera, a tap, a hold), or none while another finger has it.
Side world_side() {
    if (has(Side::World)) return Side::Dead;
    return Side::World;
}

// A new finger's side: menu with a screen up or on a HUD part the touch map knows, else the stick (full: touch mode Full only) or
// the world, else none. In the edge band only an entry's, a prompt's or a page button's own rectangle takes it (never a grown
// margin). In the world a prompt's grown margin leaves the finger undecided (Grown): it is that prompt only if it lifts as a tap, so
// a thumb landing just above the prompt list still starts the stick there in Full (the margin is weaker than the stick a thumb aims
// at), the camera in Surfaces. In photo mode a finger on its buttons or prompts (a finger's margin too) is a menu finger, anywhere else
// the photo side.
Side side_of(const play::Finger& f, bool menu, bool photo, Track* t, bool full) {
    using touch_map::Hit;
    const bool edge = in_edge_band(f);
    if (menu && !edge && !photo) return Side::Menu;
    const touch_map::Where w = touch_map::at(f.u, f.v, f.aspect);
    if (photo) return w.hit == Hit::Prompt || w.hit == Hit::PageButton ? Side::Menu : edge ? Side::Edge : Side::Photo;
    const bool own = (w.hit == Hit::Entry || w.hit == Hit::Prompt || (menu && w.hit == Hit::PageButton)) && !w.grown;
    if (own) return Side::Menu;
    if (menu || edge) return Side::Edge;
    const Side plain = full && f.u < kStickMargin && !has(Side::Stick) ? Side::Stick : world_side();
    if (w.hit == Hit::Prompt && w.grown) {   // a grown margin, or the interaction cross (a tap on it presses, a drag from it is the world's)
        t->act = w.act;
        t->fallback = plain;
        feedback::press(w, screens::Top{0, 0, screens::Kind::None}, f.u, f.v, f.aspect);
        return Side::Grown;
    }
    return plain;
}

// A finger on a grown margin (Side::Grown): lifted as a tap (within the tap slop and time, not shorter than kMinTapNs) it presses the
// prompt's button; moved past the slop or held past a tap it becomes its fallback side from where it landed (the stick centred
// there, no jump), in this frame already. False: it was decided this frame and the caller goes on with its new side.
bool grown_finger(Track& t, const play::Finger& f, uint64_t now) {
    const uint64_t held = (f.down ? now : f.up_ns) - t.down_ns;
    const bool still = std::hypot((t.u - t.lu) * f.aspect, t.v - t.lv) <= kSlop;
    if (!f.down || !still || held > kTapNs) feedback::release();   // decided: its press ends
    if (!f.down) {
        if (still && held <= kTapNs && held >= kMinTapNs) {
            g.host->pulse(t.act);
            NXLOG_D(kTag, "world touch: tap at %.3f,%.3f on a prompt's grown margin -> %s", t.lu, t.lv, play::act_info(t.act).name);
        } else {
            NXLOG_D(kTag, "world touch: lift on a prompt's grown margin (%.1f ms, %s) -> nothing", static_cast<double>(held) / kMs,
                    still ? "still" : "moved");
        }
        return true;
    }
    if (still && held <= kTapNs) return true;
    t.side = t.fallback == Side::Stick && has(Side::Stick) ? world_side() : t.fallback;
    NXLOG_D(kTag, "world touch: the finger on a grown margin %s: %s", still ? "held" : "moved", side_name(t.side));
    return false;
}

void clear_aim() {
    if (g.aim_until) aim::clear_pointer();
    g.aim_until = 0;
}

// A screen opened or closed: every world gesture ends here, the world fingers press nothing more until they lift.
void let_go(const char* why) {
    bool any = false;
    for (size_t i = 0; i < g.count; ++i)
        if (g.tracks[i].side == Side::Stick || g.tracks[i].side == Side::World || g.tracks[i].side == Side::Grown) {
            g.tracks[i].side = Side::Dead;
            any = true;
        }
    g.cam_x = g.cam_y = 0;
    clear_aim();
    if (any) NXLOG_D(kTag, "world touch: let go (%s)", why);
}

// A touch mode swap: every finger still down, menu side included, presses nothing more until it lifts (Side::Dead is never handed
// to the menu gestures, so its lift is no tap and no Back); the camera's smoothing and the finger's aim are dropped.
void release_all(const char* why) {
    for (size_t i = 0; i < g.count; ++i) g.tracks[i].side = Side::Dead;
    g.cam_x = g.cam_y = 0;
    clear_aim();
    NXLOG_I(kTag, "world touch: release all (%s)", why);
}

void output(float lx, float ly, float rx, float ry, uint64_t held) {
    g.host->touch_output(lx, ly, rx, ry, held);
    g.out[0] = lx;
    g.out[1] = ly;
    g.out[2] = rx;
    g.out[3] = ry;
    g.out_held = held;
}

bool finger_ray(float u, float v, float o[3], float d[3]) {
    view_projection::View vw;
    {
        std::lock_guard<std::mutex> lock(g.view_m);
        vw = g.view;
    }
    return view_projection::picture_ray(vw, u, v, o, d);
}

void stick_finger(Track& t, const play::Finger& f, uint64_t now, Out& o) {
    if (!f.down) {
        const bool tap = f.up_ns - t.down_ns <= kTapNs && std::hypot((t.u - t.lu) * f.aspect, t.v - t.lv) <= kSlop;
        if (tap && t.lu >= kStickZone)
            NXLOG_D(kTag, "world touch: tap at %.3f,%.3f -> nothing (beside the stick zone, u < %.2f)", t.lu, t.lv, kStickMargin);
        return;
    }
    const float dx = (t.u - t.u0) * f.aspect, dy = t.v - t.v0, dist = std::hypot(dx, dy);
    if (dist > kStickRadius) {   // the centre follows a thumb that runs past the edge
        const float k = (dist - kStickRadius) / dist;
        t.u0 += dx * k / f.aspect;
        t.v0 += dy * k;
    }
    const float len = std::min(1.f, dist / kStickRadius);
    if (len <= kStickDead || dist <= 0) return;
    o.lx = dx / dist * len;
    o.ly = -dy / dist * len;
    if (len >= kRunAt) o.held |= 1ull << static_cast<int>(Act::BtnB);
}

// The world finger; pu, pv: its point at the previous frame (the camera turns by the finger's speed). full: touch mode Full (else
// Surfaces: no hold, no tap; a Pending finger stays Pending until it moves past the slop, however long it is down).
void world_finger(Track& t, const play::Finger& f, float pu, float pv, float dt, uint64_t now, bool full, Out& o) {
    if (t.gesture == Gesture::Pending && std::hypot((t.u - t.u0) * f.aspect, t.v - t.v0) > kSlop) t.gesture = Gesture::Camera;
    if (full && t.gesture == Gesture::Pending && f.down && now - t.down_ns >= kHoldNs) {
        t.gesture = Gesture::Hold;
        NXLOG_D(kTag, "world touch: hold at %.3f,%.3f -> ZR, the move aimed at the finger", t.u, t.v);
    }
    if (f.down) {
        if (t.gesture == Gesture::Hold) {
            float org[3], dir[3];
            if (finger_ray(t.u, t.v, org, dir)) {
                aim::set_pointer(org, dir);
                o.aiming = true;
            }
            o.held |= 1ull << static_cast<int>(Act::BtnZR);
        } else if (t.gesture == Gesture::Camera) {
            o.dragging = true;
            o.tx = (t.u - pu) * f.aspect / dt / kCamFull * g.cam_speed * g.cam_sx;
            o.ty = -(t.v - pv) / dt / kCamFull * g.cam_speed * g.cam_sy;
        }
        return;
    }
    const uint64_t held = f.up_ns - t.down_ns;
    if (!full) {
        if (t.gesture == Gesture::Pending && held <= kTapNs) NXLOG_D(kTag, "world touch: tap at %.3f,%.3f -> nothing (mode 1)", t.lu, t.lv);
    } else if (t.gesture == Gesture::Pending && held < kMinTapNs) {
        NXLOG_D(kTag, "world touch: tap at %.3f,%.3f -> nothing (down %.1f ms, under %llu ms)", t.u, t.v, static_cast<double>(held) / kMs,
                static_cast<unsigned long long>(kMinTapNs / kMs));
    } else if (t.gesture == Gesture::Pending && held <= kTapNs && t.lu < kStickMargin) {
        NXLOG_D(kTag, "world touch: tap at %.3f,%.3f -> nothing (beside the stick zone, u < %.2f)", t.lu, t.lv, kStickMargin);
    } else if (t.gesture == Gesture::Pending && held <= kTapNs) {
        const bool prompt = touch_map::a_on_prompt();
        if (!prompt) g.host->pulse(Act::BtnA);
        NXLOG_D(kTag, "world touch: tap at %.3f,%.3f (down %.0f ms) -> %s", t.u, t.v, static_cast<double>(held) / kMs,
                prompt ? "nothing (A is on a prompt, or no current picture)" : "A");
    }
}

// The right stick from the drag's speed, smoothed, and lifted past the dead zone `lift` so a slow drag still turns.
void camera(const Out& o, float lift, float* rx, float* ry) {
    float tx = o.dragging ? o.tx : 0.f, ty = o.dragging ? o.ty : 0.f;
    if (const float len = std::hypot(tx, ty); len > 1.f) { tx /= len; ty /= len; }
    g.cam_x += (tx - g.cam_x) * kCamSmooth;
    g.cam_y += (ty - g.cam_y) * kCamSmooth;
    *rx = *ry = 0;
    const float r = std::hypot(g.cam_x, g.cam_y);
    if (r < kCamDead) {
        g.cam_x = g.cam_y = 0;
        return;
    }
    const float k = (lift + (1.f - lift) * r) / r;
    *rx = std::clamp(g.cam_x * k, -1.f, 1.f);
    *ry = std::clamp(g.cam_y * k, -1.f, 1.f);
}

void frame(bool, double, play::GameFrame*) {
    if (!g.host) return;
    const uint64_t now = FrameLimiter::now_ns();
    const bool swapped = touch_mode::update(g.host, now);
    // The guard is read before the snapshot: a tick storing `ticked` after the read leaves this frame stale with a newer snapshot,
    // never fresh with the pre-swap one.
    const bool stale = g.ticked.load() != touch_mode::swaps();   // no game-frame tick since the swap: the snapshot is from before it
    const bool off = touch_mode::now() == touch_mode::Mode::Off;
    touch_map::Snapshot snap{};   // this frame's one read (none in Off, unless for the swap's carry check)
    if (swapped || !off) snap = touch_map::snapshot();
    if (swapped) {   // a swap: every gesture under way ends, nothing stays pressed
        menu_touch::reset(g.host, &snap);
        touch_photo::reset();
        select::cancel_pending();   // any requester's: in Off the tick that would run it does not run, it must not run after Off
        release_all("touch mode swap");
        output(0, 0, 0, 0, 0);
    }
    menu_picture::keep(!off);
    // Off: the fingers are still taken every frame (play mode collects them only from the first call on) and dropped, so none waits
    // for a swap; one that lands now is tracked without a gesture, so it stays without one after a swap until it lifts
    play::Finger f[kMaxFingers];
    const size_t n = g.host->fingers(f, kMaxFingers);
    if (off) {
        for (size_t i = 0; i < n; ++i) {
            Track* t = std::find_if(g.tracks, g.tracks + g.count, [&](const Track& k) { return k.id == f[i].id; });
            if (t == g.tracks + g.count && f[i].down && g.count < kMaxFingers) g.tracks[g.count++] = Track{f[i].id};
            else if (t != g.tracks + g.count && !f[i].down) *t = g.tracks[--g.count];
        }
        return;
    }
    if (const uint32_t gen = settings::generation(); gen != g.cam_gen) {
        g.cam_gen = gen;
        g.cam_speed = static_cast<float>(settings::get_int(settings::Key::TouchCameraSpeed)) / 100.f;
        g.cam_sx = settings::get_bool(settings::Key::TouchCameraInvertX) ? -1.f : 1.f;
        g.cam_sy = settings::get_bool(settings::Key::TouchCameraInvertY) ? -1.f : 1.f;
        NXLOG_I(kTag, "world touch: camera speed %.0f%%, invert x %d y %d", g.cam_speed * 100.f, g.cam_sx < 0 ? 1 : 0, g.cam_sy < 0 ? 1 : 0);
    }
    const bool full = touch_mode::now() == touch_mode::Mode::Full;
    const float dt = g.last_ns ? std::clamp(static_cast<float>(now - g.last_ns) * 1e-9f, 1.f / 240.f, 0.1f) : 1.f / 60.f;
    g.last_ns = now;
    if (const bool menu = snap.menu_up(); menu != g.menu) {
        menu_touch::reset(g.host, &snap);
        touch_photo::reset();
        let_go(menu ? "a screen opened" : "the screen closed");
        g.menu = menu;
    }
    const bool live = !g.menu && snap.player_live;
    if (live != g.live) {   // a door or area load (the player is not loaded meanwhile): a finger held through it gets no gesture
        if (!g.menu) let_go(live ? "the player is loaded" : "the player is not loaded");
        g.live = live;
    }
    touch_map::remember();
    const bool photo = snap.top.kind == screens::Kind::Photo;
    play::Finger mf[kMaxFingers], pf[kMaxFingers];
    bool landed[kMaxFingers];
    size_t mn = 0, pn = 0;
    Out o;
    for (size_t i = 0; i < n; ++i) {
        const auto id = static_cast<unsigned long long>(f[i].id);
        Track* t = std::find_if(g.tracks, g.tracks + g.count, [&](const Track& k) { return k.id == f[i].id; });
        const bool fresh = t == g.tracks + g.count;
        if (fresh) {
            if (g.count == kMaxFingers) continue;
            // where it landed, not where it is by now (a finger can move before the first frame that sees it)
            play::Finger landing = f[i];
            landing.u = f[i].down_u;
            landing.v = f[i].down_v;
            Track nt{f[i].id, Side::Dead, Gesture::Pending, landing.u, landing.v, landing.u, landing.v, f[i].down_ns, landing.u, landing.v};
            if (!stale) nt.side = side_of(landing, g.menu, photo, &nt, full);   // before the new slot counts: it still holds a lifted finger's track
            t = &g.tracks[g.count++];
            *t = nt;
            NXLOG_D(kTag, "finger down id=%llu u=%.3f v=%.3f (%s)", id, landing.u, landing.v, side_name(t->side));
        }
        if (!f[i].down) NXLOG_D(kTag, "finger %s id=%llu", f[i].canceled ? "canceled" : "up", id);
        const float pu = t->u, pv = t->v;
        t->u = f[i].u;
        t->v = f[i].v;
        if (f[i].canceled && t->side != Side::Menu) {
            // released for it (Finger::canceled): its gesture ends with no tap, a held button or stick is let go below
            if (t->side == Side::Grown) feedback::release();
        } else if (live && t->side == Side::Grown && grown_finger(*t, f[i], now)) {
            // still undecided, or lifted
        } else if (t->side == Side::Menu) {
            mf[mn] = f[i];
            landed[mn++] = fresh;
        } else if (t->side == Side::Photo) {
            if (photo) pf[pn++] = f[i];   // a screen over photo mode (its emote wheel): the finger waits, pressing nothing
        } else if (live && t->side == Side::Stick) {
            stick_finger(*t, f[i], now, o);
        } else if (live && t->side == Side::World) {
            world_finger(*t, f[i], pu, pv, dt, now, full, o);
            if (!f[i].down && t->gesture == Gesture::Hold) g.aim_until = now + kAimKeepNs;
        }
        if (!f[i].down) *t = g.tracks[--g.count];
    }
    menu_touch::frame(g.host, snap, mf, landed, mn, now);
    touch_photo::Out po;
    touch_photo::frame(pf, pn, dt, &po);
    if (po.looking) {
        o.dragging = true;
        o.tx = po.vx / kCamFull * g.cam_speed * g.cam_sx;
        o.ty = -po.vy / kCamFull * g.cam_speed * g.cam_sy;
    }
    o.held |= po.held;
    feedback::frame(snap.top);
    if (o.aiming) g.aim_until = now + kAimKeepNs;
    else if (g.aim_until && now > g.aim_until) clear_aim();
    float rx, ry;
    camera(o, photo ? kPhotoDead : kPadDead, &rx, &ry);
    output(o.lx, o.ly, rx, ry, o.held);
}

void top_line(const touch_map::Snapshot& s, char* out, size_t size) {
    const screens::Top& t = s.top;
    switch (t.kind) {
        case screens::Kind::Bag: std::snprintf(out, size, "bag sel %d count %d", s.sels[0].selected, s.sels[0].count); break;
        case screens::Kind::Title:
        case screens::Kind::Other: std::snprintf(out, size, "%s cls 0x%x", screens::kind_name(t.kind), t.cls); break;
        default: std::snprintf(out, size, "%s", screens::kind_name(t.kind)); break;
    }
}

void game_frame(::Ctx* c) {
    const uint32_t swaps = touch_mode::swaps();   // read before the mode: a swap between the two leaves the guard up one tick more
    const touch_mode::Mode mode = touch_mode::now();
    if (mode == touch_mode::Mode::Off) {
        touch_drag::tick(false);   // a swap to Off mid-drag: the count's translation goes back (once; nothing more to do after)
        return;
    }
    const bool live = aim::player_live();
    select::tick(c, g.base);
    touch_map::tick(c, g.base, live);
    const touch_map::Snapshot s = touch_map::snapshot();
    touch_drag::tick(s.top.kind == screens::Kind::Bag && s.bag_state == layout::kBagCarrying);
    touch_guide::tick(c, g.base, !s.menu_up() && live, mode == touch_mode::Mode::Full);   // the list held shown only in Full
    {
        const view_projection::View v = view_projection::capture(g.base, 0);
        std::lock_guard<std::mutex> lock(g.view_m);
        g.view = v;
    }
    const screens::Top& t = s.top;
    g.ticked.store(swaps);
    const int n = t.kind == screens::Kind::Bag ? s.sels[0].count : -1;
    if (t.screen == g.top.screen && t.kind == g.top.kind && n == g.top_count) return;
    g.top = t;
    g.top_count = n;
    char line[64];
    top_line(s, line, sizeof line);
    NXLOG_I(kTag, "screens: top %s", line);
}

void install(const FeatureInstall& in) {
    g.host = in.host;
    g.base = in.base;
    touch_map::install(in.base);
    touch_drag::install(in);
    menu_touch::install();
    feedback::install(in.host);
}

void remove() {
    menu_picture::keep(false);
    menu_touch::reset(nullptr, nullptr);
    touch_drag::remove();
    touch_photo::reset();
    feedback::remove();
    clear_aim();
    if (g.host) output(0, 0, 0, 0, 0);
    g.host = nullptr;
    g.base = 0;
    g.menu = g.live = false;
    g.count = 0;
    g.top = {};
    g.top_count = -2;
    g.cam_x = g.cam_y = 0;
    g.last_ns = 0;
    g.cam_gen = ~0u;
}

}  // namespace

play::Act system_back() {
    // Read here, not from the tick's snapshot: the snapshot is not ticked in touch mode Off, and back works in every mode.
    return screens::top(g.base, 0).kind != screens::Kind::None ? play::Act::BtnB : play::Act::None;
}

void touch_status(char* out, size_t size) {
    std::snprintf(out, size, "out %.2f %.2f %.2f %.2f held 0x%llx", g.out[0], g.out[1], g.out[2], g.out[3],
                  static_cast<unsigned long long>(g.out_held));
}

// The overlay layer is the press feedback's highlight (ui/pkp_touch_feedback.h); it never turns active in touch mode Off.
const Feature kTouchFeature = {.name = "touch",
                               .install = &install,
                               .remove = &remove,
                               .frame = &frame,
                               .game_frame = &game_frame,
                               .overlay_active = &feedback::overlay_active,
                               .overlay_draw = &feedback::overlay_draw};

}  // namespace nxrt::games::pkp

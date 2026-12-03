// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, native touch: from a finger to a target (pkp_touch_map.h). Three sources, each read on its own thread:
// - the top screen and the numbers its entry rules need (bag ranges and page, the choice count), read in the game-frame tick (the
//   choice count needs a game call) and kept for the main thread;
// - the panes of the pane scanner's last complete picture (ui/pkp_menu_picture.h, main thread);
// - which button each key guide part stands for, recorded by part layout when the game fills the part (key guide client, guest
//   thread); the parts themselves are panes of the kept picture.
// Entry rules (every family proven except where marked): bag grid NN -> grid first + NN % 30
// when NN / 30 is the page shown and that is within the grid's range; handy bag row N -> handy first + N within its range (the same
// names: told apart by the layout id; no handy bag: no range, its entries refused); an open storage box's slot NN -> NN, below
// the grid's range; world HUD pouch
// N -> slot N; main menu N -> node N; choice part N -> choice_index; Requests N -> selector 0 index N; DLC tile N -> selector 0 index
// N (selector 1 must be 0 first: the caller's job), DLC button M -> selector 1 index M + 1; Pokedex list cell k (a cursor-flagged
// pane of its layout numbered k) -> the list's index (first row + shift) * columns + k (layout::kDexList), its header tab n -> the
// screen's selector 0 index n (layout::kHeaderTabStem).
#include "ui/pkp_touch_map.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "input/pkp_touch_mode.h"
#include "ui/pkp_cross_guide.h"
#include "ui/pkp_key_guide.h"
#include "ui/pkp_menu_picture.h"
#include "ui/pkp_screens.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>

#include "nxrt/log.h"

namespace nxrt::games::pkp::touch_map {
namespace {

constexpr const char* kTag = "touch";

using guest::ok;
using guest::rd;
using menu_picture::Layout;
using menu_picture::Pane;
using menu_picture::head_is;
using menu_picture::name_hash;
using menu_picture::part_number;
using menu_picture::stem_hash;
using menu_picture::trailing_number;
using play::Act;
using screens::Kind;

// What the tick read about the top screen (-1: not read / not this kind).
struct Screen {
    Kind kind = Kind::None;
    uint32_t cls = 0;                                   // its UI class (screens::Top::cls)
    uint64_t screen = 0;
    int grid_first = -1, grid_last = -1, handy_first = -1, handy_last = -1, page = -1;   // the bag (-1: a range it does not have)
    int bag_state = -1;                                 // the bag's state (layout::kBagState)
    int choices = -1;                                   // the talk window: its choice count, 0 with no choice box shown
    uint64_t list = 0;                                  // the shown child list (select::shown_list), 0 when none
    select::List list_kind = select::List::None;
    int list_first = -1, list_count = -1;               // the list's entry in cell 0 (-1 while it takes no input), its count
    int list_cols = 1, list_rows = 0;                   // its columns and visible rows
    int list_top = -1;                                  // the first row in view (the selector's own first row; cell 0 is shift rows above)
    int tabs = -1;                                      // the Pokedex's category tabs (its selector 0's count)
    bool lower_header = false;                          // the screen under the top one can draw the L / R header too
    int pc_cols[2] = {-1, -1};                     // the PC: its rows' column counts (selectors 1 and 2)
    std::chrono::steady_clock::time_point since{};      // when this screen (pointer and class) came on top
};

// The key guide parts the game filled, by part layout: the action and its button (the input manager's action table), the widget that
// filled it and in which of its passes. The widget fills its parts together (one pass, within kPassNs); a part it did not fill in its
// latest pass has been given another prompt by a path that is not hooked (the world's handy bag row sets its item prompt, the take-out
// prompt (ZL) and the use prompt (A), by itself; after a take-out only the in-hand prompt is refilled and the old take-out part shows the use prompt): its button is not known. The world's two widgets (the prompt list, the handy bag row) refill their parts in every frame, about 0.1 ms per pass.
// Eviction (both tables) never takes a record or a widget whose part layout is in the kept picture (menu_picture::drawn_layouts):
// the oldest one not drawn goes; so a drawn part always has its record and its widget, and the A guard reads drawn parts only.
// seq: the fill order of a record (the oldest one is evicted first). prev: the widget's pass before its latest one (a reader
// between two parts of one pass would see the parts not filled yet as stale: the Bag prompt would read act None about once a second).
struct Guide { uint64_t layout = 0, widget = 0, seq = 0; uint32_t pass = 0; uint16_t action = 0; int button = -1; };
struct WidgetPass { uint64_t widget = 0; uint32_t pass = 0, prev = 0; std::chrono::steady_clock::time_point at{}; };
constexpr auto kPassNs = std::chrono::milliseconds(5);
constexpr size_t kGuides = 64;   // ten screens' worth of prompt parts (six per set)
constexpr size_t kWidgets = 8;   // widgets whose latest pass is tracked

struct State {
    uint64_t base = 0;
    std::mutex m;   // screen, snap and guides
    Screen screen;
    Snapshot snap;
    Guide guides[kGuides];
    WidgetPass passes[kWidgets];   // the world shows two at once (the prompt list, the handy bag row); each screen opened adds its own
    uint32_t pass = 0;
    uint64_t seq = 0;
    // A fill was dropped (every slot of a table held a drawn part): the A guard blocks until that part is recorded or no longer drawn.
    bool full = false;
    uint64_t full_layout = 0;      // the dropped part's layout
    int page_logged = -1;          // main thread (at): the page selector last logged as disagreeing with a bag slot at rest
    uint64_t top_screen = 0;       // tick: the top screen and class last seen, and since when (Screen::since)
    uint32_t top_cls = 0;
    std::chrono::steady_clock::time_point top_since{};
#if NXRT_TESTTOOLS
    size_t guides_cap = kGuides, widgets_cap = kWidgets;   // set_test_tables: the table sizes in use
    std::atomic<bool> test_no_handy{false};                 // set_test_no_handy
#endif
};
State g;

// The game's button numbers (layout::kActionButtons) -> the play action. 0..3 (the d-pad, order unknown) are left out.
Act act_of_button(int b) {
    switch (b) {
        case 4: return Act::BtnY;
        case 5: return Act::BtnA;
        case 6: return Act::BtnX;
        case 7: return Act::BtnB;
        case 8: return Act::BtnMinus;
        case 9: return Act::BtnPlus;
        case 0xa: return Act::BtnL;
        case 0xb: return Act::BtnR;
        case 0xc: return Act::BtnZL;
        case 0xd: return Act::BtnZR;
        case 0xe: return Act::BtnLStick;
        case 0xf: return Act::BtnRStick;
        default: return Act::None;
    }
}

// Key guide client (guest thread): the part's row holds its action; the action's button is what the prompt stands for. It runs before
// the clients that edit a part (title, sort, craft, save now: later in the registry), so it records the game's own button.
void part_filled(::Ctx* c, const key_guide::Part& p) {
    const uint64_t rec = p.row && ok(p.row + 8, 8) ? rd<uint64_t>(p.row + 8) : 0;
    const uint64_t im = guest::deref(g.base + layout::kInputMgr);
    if (!ok(rec, 2) || !im || !ok(im + layout::kActionButtons, 16)) return;
    const uint16_t action = rd<uint16_t>(rec);
    const uint64_t b = rd<uint64_t>(im + layout::kActionButtons), e = rd<uint64_t>(im + layout::kActionButtons + 8);
    const int button = b && e >= b && action < (e - b) / 4 && ok(b + action * 4ull, 4) ? rd<uint8_t>(b + action * 4ull) : -1;
    const uint64_t lay = key_guide::layout_of(c, p);
    if (!lay) return;
    const std::shared_ptr<const std::vector<uint64_t>> drawn = menu_picture::drawn_layouts();
    const auto is_drawn = [&drawn](uint64_t l) { return std::binary_search(drawn->begin(), drawn->end(), l); };
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(g.m);
    if (g.full && !is_drawn(g.full_layout)) {
        g.full = false;
        NXLOG_I(kTag, "touch map: the prompt part whose fill was dropped is no longer drawn: A no longer blocked for it");
    }
#if NXRT_TESTTOOLS
    const size_t guides_cap = g.guides_cap, widgets_cap = g.widgets_cap;
#else
    constexpr size_t guides_cap = kGuides, widgets_cap = kWidgets;
#endif
    Guide* const gb = g.guides;
    Guide* const ge = g.guides + guides_cap;
    WidgetPass* const pb = g.passes;
    WidgetPass* const pe = g.passes + widgets_cap;
    const auto widget_drawn = [&](uint64_t w) { return std::any_of(gb, ge, [&](const Guide& gd) { return gd.widget == w && is_drawn(gd.layout); }); };
    // the record for this layout, else a free slot, else the oldest record whose layout is not drawn
    Guide* gd = std::find_if(gb, ge, [lay](const Guide& r) { return r.layout == lay; });
    if (gd == ge) gd = std::find_if(gb, ge, [](const Guide& r) { return r.layout == 0; });
    if (gd == ge)
        for (Guide* r = gb; r != ge; ++r)
            if (!is_drawn(r->layout) && (gd == ge || r->seq < gd->seq)) gd = r;
    WidgetPass* wp = std::find_if(pb, pe, [&p](const WidgetPass& w) { return w.widget == p.widget; });
    if (wp == pe) wp = std::find_if(pb, pe, [](const WidgetPass& w) { return w.widget == 0; });
    if (wp == pe)
        for (WidgetPass* w = pb; w != pe; ++w)
            if (!widget_drawn(w->widget) && (wp == pe || w->at < wp->at)) wp = w;
    if (gd == ge || wp == pe) {   // not expected at 64 / 8: a screen draws six parts of one widget
        if (!g.full) NXLOG_W(kTag, "touch map: every prompt record or widget slot holds a drawn part, a fill is not recorded (A blocked meanwhile)");
        if (!g.full) g.full_layout = lay;   // one episode: until this part is recorded or gone
        g.full = true;
        return;
    }
    if (g.full && lay == g.full_layout) {
        g.full = false;
        NXLOG_I(kTag, "touch map: the dropped prompt part is recorded now");
    }
    if (wp->widget != p.widget) *wp = {p.widget, ++g.pass, 0, now};
    else if (now - wp->at > kPassNs) *wp = {p.widget, ++g.pass, wp->pass, now};
    wp->at = now;
    *gd = {lay, p.widget, ++g.seq, wp->pass, action, button};
}

// The PC: its entry buttons layout::kNamePcTopRow (the top row, two) and kNamePcBottomRow (the bottom row,
// three), one per instance of their part layouts (layout::kLayPcTopRow / Bottom); the column is the
// button's place from the left among the row's buttons in the picture (a probe run 2026-11-27: two top, three bottom, as the row's
// column selector counts them).
bool pc_entry(const Pane& p, const std::vector<Pane>& panes, const int cols[2], select::Target* t) {
    int row;
    if (p.lay_id == layout::kLayPcTopRow && name_hash(p.name) == layout::kNamePcTopRow) row = 0;
    else if (p.lay_id == layout::kLayPcBottomRow && name_hash(p.name) == layout::kNamePcBottomRow) row = 1;
    else return false;
    const auto same = [&p](const Pane& q) { return q.lay_id == p.lay_id && std::strcmp(q.name, p.name) == 0; };
    const int col = static_cast<int>(std::count_if(panes.begin(), panes.end(), [&](const Pane& q) { return same(q) && q.cx() < p.cx() - 1.f; }));
    const int drawn = static_cast<int>(std::count_if(panes.begin(), panes.end(), same));
    if (drawn != cols[row]) {   // the place from the left is the column only when every button of the row is drawn
        static int logged = -2;
        if (logged != drawn * 16 + cols[row]) NXLOG_I(kTag, "touch map: PC row %d draws %d buttons, its selector counts %d: no entry", row, drawn, cols[row]);
        logged = drawn * 16 + cols[row];
        return false;
    }
    *t = {select::Family::Selector, Kind::PcTop, 1 + row, col};
    return true;
}

// The cells of the child lists (select::shown_list) that stay in place while the content scrolls through them: cell n is pane `prefix`n
// of the list's layout (the Pokedex's: a cursor-flagged pane ending in a number). -1 when p is no cell of list l.
int cell_of(const Pane& p, select::List l) {
    switch (l) {
        case select::List::Dex: return p.lay_id == layout::kLayDexList && p.cursor ? trailing_number(p.name) : -1;
        case select::List::Habitat: return p.lay_id == layout::kLayHabitatList ? part_number(p.name, layout::kStemHabitatCard) : -1;
        case select::List::Tips: return p.lay_id == layout::kLayTipsList ? part_number(p.name, layout::kStemTip) : -1;
        default: return -1;
    }
}

// Cell n shows the list's entry list_first + n (its first row shown times the columns).
bool list_cell(const Pane& p, const Screen& sc, select::Target* t) {
    int n = sc.list_first < 0 ? -1 : cell_of(p, sc.list_kind);
    if (n < 0) return false;
    n += sc.list_first;
    if (n >= sc.list_count) return false;
    *t = {select::Family::Selector, sc.kind, 0, n};
    return true;
}

// A list whose entries are instances placed by the list (no number: the Settings rows, the challenge cards): the entry pane at
// (left + col_pitch * column, top + pitch * row) of the view at rest is entry (first row in view + row) * columns + column; the row
// under the bottom edge (Settings' under its description strip, the cards' under the prompts) counts. Mid-scroll (off the places): none.
bool grid_place(const Pane& p, const Screen& sc, float left, float top, float col_pitch, float pitch, select::Target* t) {
    if (sc.list_top < 0) return false;
    const float r = (p.y0 - top) / pitch, c = (p.x0 - left) / col_pitch;
    const int row = static_cast<int>(std::lround(r)), col = static_cast<int>(std::lround(c));
    if (std::fabs(r - row) > 0.15f || std::fabs(c - col) > 0.15f || row < 0 || row > sc.list_rows || col < 0 || col >= sc.list_cols) return false;
    const int n = (sc.list_top + row) * sc.list_cols + col;
    if (n >= sc.list_count) return false;
    *t = {select::Family::Selector, sc.kind, 0, n};
    return true;
}

// The family's index of entry pane p on screen sc, false when p is no entry of it. A parts pane carries the layout id of the screen
// layout it sits in (Pane::lay_id); the PC's buttons are the part layouts' own panes.
// A choice part's number (the choice layout's parts 0..5), -1 for any other pane.
int choice_part(const Pane& p) {
    return p.lay_id == layout::kLayChoices ? part_number(p.name, layout::kStemChoicePart) : -1;
}

// The choice index a choice part stands for in a box of `count` rows, -1 when the box does not show it (layout::kChoiceParts): parts
// 0..4 are the bottom five rows, part 5 the top row of a 6-row box.
int choice_index(int part, int count) {
    constexpr int kBottom = layout::kChoiceParts - 1;
    if (part < 0 || part >= layout::kChoiceParts || count <= 0 || count > layout::kChoiceParts) return -1;
    const int n = part == kBottom ? (count == layout::kChoiceParts ? 0 : -1) : part - (kBottom - count);
    return n >= 0 && n < count ? n : -1;
}

bool entry_of(const Pane& p, const std::vector<Pane>& panes, const Screen& sc, select::Target* t) {
    using select::Family;
    t->selector = 0;
    int n;
    switch (sc.kind) {
        case Kind::None:
            if (p.lay_id != layout::kLayHandyRow || (n = part_number(p.name, layout::kStemItemSlot)) < 0 || n >= layout::kHandySlots) return false;
            *t = {Family::HudPouch, sc.kind, 0, n};
            return true;
        case Kind::Bag:   // each range checked on its own: a bag with no handy bag (an early save) has none for the row
            // An open storage box: its slot NN is selector 0's index NN, before the bag grid's range (a probe run: count 60, bag slot 0 = 20).
            // Only a standard box (grid first kBoxPageSlots): a big box's pages are not proven, its slots are no entry.
            // A big box shows one of its three pages: its slot parts are named by page, 20 * page + k (the second page's 0020..0039,
            // a phone probe 2026-12-01), and selector 0 holds the shown page's 20 slots (count 60, grid first 20 on every page). At rest
            // only the shown page's parts are in the picture; while a page slides both are, moving: none.
            if (p.lay_id == layout::kLayBoxGrid && (n = part_number(p.name, layout::kStemItemSlot)) >= 0) {
                if (sc.grid_first != layout::kBoxPageSlots || (n >= layout::kBoxPageSlots && sc.bag_state == layout::kBagPageSlide)) return false;
                n %= layout::kBoxPageSlots;
                *t = {Family::Selector, sc.kind, 0, n};
                return true;
            }
            if (p.lay_id == layout::kLayBagGrid && (n = part_number(p.name, layout::kStemItemSlot)) >= 0) {
                // While the page slides both pages' slots are drawn, moving: only the page selector's. At rest the picture holds the
                // shown page's slots only (a phone probe 2026-12-01: 0000.. on page 1, 0030.. on page 2, under the page's own base pane),
                // so a slot at rest is the shown page's whatever the page selector reads.
                if (sc.grid_first < 0) return false;
                if (n / layout::kBagPageSlots != sc.page) {
                    if (sc.bag_state == layout::kBagPageSlide) return false;
                    if (g.page_logged != sc.page) NXLOG_I(kTag, "touch map: bag slot %d at rest while the page selector reads %d: the slot's page taken", n, sc.page);
                    g.page_logged = sc.page;
                }
                n = sc.grid_first + n % layout::kBagPageSlots;
                if (n > sc.grid_last) return false;   // past the shown page's last slot (a smaller bag, a short last page)
                *t = {Family::Selector, sc.kind, 0, n};
                return true;
            }
            if (p.lay_id != layout::kLayHandyRow || (n = part_number(p.name, layout::kStemItemSlot)) < 0 || n >= layout::kHandySlots || sc.handy_first < 0) return false;
            n += sc.handy_first;
            if (n > sc.handy_last) return false;
            *t = {Family::Selector, sc.kind, 0, n};
            return true;
        case Kind::MainMenu:
            if (p.lay_id != layout::kLayMainMenu || (n = part_number(p.name, layout::kStemMainMenuNode)) < 0) return false;
            *t = {Family::MainMenu, sc.kind, 0, n};
            return true;
        case Kind::Talk:
            if ((n = choice_index(choice_part(p), sc.choices)) < 0) return false;
            *t = {Family::Choice, sc.kind, 0, n};
            return true;
        case Kind::Requests:
            if (p.lay_id != layout::kLayRequests || (n = part_number(p.name, layout::kStemRequestCard)) < 0) return false;
            *t = {Family::Selector, sc.kind, 0, n};
            return true;
        case Kind::Dex:   // a header tab: selector 1 (the screen's tabs); a list cell: no other cursor-flagged pane of its layout ends in a number
            if (p.lay_id == layout::kLayHeader && stem_hash(p.name) == layout::kHeaderTabStem && (n = trailing_number(p.name)) >= 0) {
                if (n >= sc.tabs) return false;
                *t = {Family::Selector, sc.kind, 1, n};
                return true;
            }
            if (sc.list_kind == select::List::HabitatDetails) {   // a habitat's Pokemon: a round button by its column and row
                if (p.lay_id != layout::kLayRoundButton || !head_is(p.name, layout::kHeadRoundButton) || sc.list_top < 0) return false;
                const int col = p.cx() < menu_picture::kCanvasW * 0.5f ? 0 : 1;
                const float r = (p.y0 - layout::kRoundTop) / layout::kRoundPitch;
                const int row = static_cast<int>(std::lround(r));
                if (std::fabs(r - row) > 0.15f || row < 0 || row > 2 || (n = row * 2 + col) >= sc.list_count) return false;
                *t = {Family::Selector, sc.kind, 0, n};
                return true;
            }
            if (sc.list_kind == select::List::DexPage) {   // an entry page's tab k: selector 2 (changed by L / R, ui/pkp_menu_touch.cpp)
                if (p.lay_id != layout::kLayDexPageTabs || (n = part_number(p.name, layout::kStemDexPageTab)) < 0 || n >= sc.list_count) return false;
                *t = {Family::Selector, sc.kind, 2, n};
                return true;
            }
            return list_cell(p, sc, t);
        case Kind::Tips:
            return list_cell(p, sc, t);
        case Kind::Challenges:   // a card by its place, as a Settings row
            if (sc.list_kind != select::List::Challenges || p.lay_id != layout::kLayChallengeCard ||
                !head_is(p.name, layout::kHeadChallengeCard))
                return false;
            return grid_place(p, sc, layout::kChallengeLeft, layout::kChallengeTop, layout::kChallengeColPitch, layout::kChallengePitch, t);
        case Kind::PcItems:   // a row by its place
            if (sc.list_kind != select::List::PcItems || p.lay_id != layout::kLayPcItemsRow || name_hash(p.name) != layout::kNameButton) return false;
            return grid_place(p, sc, p.x0, layout::kPcItemsTop, 1.f, layout::kPcItemsPitch, t);   // one column: its own x
        case Kind::Shop:   // a card by its place, as a challenge card
            if (sc.list_kind != select::List::Shop || p.lay_id != layout::kLayShopCard || name_hash(p.name) != layout::kNameShopCard) return false;
            return grid_place(p, sc, layout::kShopLeft, layout::kShopTop, layout::kShopColPitch, layout::kShopPitch, t);
        case Kind::Settings:   // a row by its place
            if (sc.list_kind != select::List::Settings || p.lay_id != layout::kLaySettingsRow || name_hash(p.name) != layout::kNameSettingsRow) return false;
            return grid_place(p, sc, p.x0, layout::kSettingsTop, 1.f, layout::kSettingsPitch, t);
        case Kind::Dlc:
            if (p.lay_id != layout::kLayDlc) return false;
            if ((n = part_number(p.name, layout::kStemDlcTile)) >= 0) { *t = {Family::Selector, sc.kind, 0, n}; return true; }
            if ((n = part_number(p.name, layout::kStemDlcButton)) >= 0) { *t = {Family::Selector, sc.kind, 1, n + 1}; return true; }
            return false;
        case Kind::PcTop:
            return pc_entry(p, panes, sc.pc_cols, t);
        default:
            return false;
    }
}

// The top screen may show the L / R header parts (layout::kNameHeaderL / R; Requests, DLC, Settings, Tips, the
// Pokedex and the other unmapped screens). Not the kinds that never draw them: a closing screen's header still draws for its close
// animation after the stack has popped it (Requests closing over the main menu), and the bag has its own page buttons.
bool header_kind(Kind kind) {
    return kind != Kind::None && kind != Kind::Bag && kind != Kind::MainMenu && kind != Kind::Talk && kind != Kind::Title;
}

// The kinds with no adapter for their lists (their L / R header parts are page buttons only when the screen under them draws none).
bool unmapped_kind(const Screen& sc) {
    return sc.kind == Kind::Other || sc.kind == Kind::Photo || ((sc.kind == Kind::Dex || sc.kind == Kind::Tips || sc.kind == Kind::Settings ||
                                                                 sc.kind == Kind::Challenges || sc.kind == Kind::Shop || sc.kind == Kind::PcItems) && !sc.list);
}

// A page button of the top screen: the bag's two (layout::kHeadBagPage: L left of the centre, R right of it), a Pokedex entry's
// detail page's own L / R (kNameDexPageL / R, its three tabs), and the header parts
// on a header kind (the Settings header is one: without the rule it read Unmapped and took no tap). On an unmapped kind only when the screen under
// it cannot draw the header (Settings over the main menu): the picture holds no screen identity per part, so a header drawn by the
// screen underneath (an unmapped page opened over Requests) cannot be told from the top screen's own and takes no tap.
Act page_button(const Pane& p, const Screen& sc) {
    if (sc.kind == Kind::Bag && head_is(p.name, layout::kHeadBagPage))
        return p.cx() < menu_picture::kCanvasW * 0.5f ? Act::BtnL : Act::BtnR;
    if (sc.kind == Kind::Dex && sc.list_kind != select::List::Dex) {
        if (name_hash(p.name) == layout::kNameDexPageL) return Act::BtnL;
        if (name_hash(p.name) == layout::kNameDexPageR) return Act::BtnR;
    }
    if (!header_kind(sc.kind) || (sc.kind != Kind::Requests && sc.kind != Kind::Dlc && sc.lower_header))   // the kinds once unmapped too
        return Act::None;
    const uint32_t h = name_hash(p.name);
    if (h == layout::kNameHeaderL) return Act::BtnL;
    if (h == layout::kNameHeaderR) return Act::BtnR;
    return Act::None;
}

void set_pane(Where* w, const Pane& p) {
    w->pane = p.ptr;
    w->x0 = p.x0; w->y0 = p.y0; w->x1 = p.x1; w->y1 = p.y1;
}

// The drawn shape of a prompt or page button (Where x0..y1, the press highlight's rectangle), from the panes of its layout instance:
// - a key guide part's pill (layout::kHeadKeyGuidePill), drawn kPillMargin inside its pane (the window sprite's transparent edge: drawn
//   775..1087 x 1013..1066 of the pane's 766..1096 x 1003..1075, a phone shot 2026-11-30); its frame (kNameFrame) is as wide as the
//   longest text the part may hold, wider than the pill;
// - else its button icon (kHeadKeyGlyph / kHeadKeyGlyphWide: the world's prompt list draws no pill, only the icon and a text whose drawn
//   width is not known; a page button's pane is larger than its drawn key: the Pokedex entry's 'R' 854..986 x 190..274 draws at
//   872..924 x 208..244);
// - else the pane itself.
// Returns whether the shape is a pill.
constexpr float kPillMargin = 9.f;
bool set_shape(Where* w, const Pane& part, const std::vector<Pane>& panes) {
    const Pane* icon = nullptr;
    for (const Pane& q : panes) {
        if (q.lay != part.lay || q.lay < 0) continue;
        if (head_is(q.name, layout::kHeadKeyGuidePill)) {
            w->x0 = q.x0 + kPillMargin; w->y0 = q.y0 + kPillMargin; w->x1 = q.x1 - kPillMargin; w->y1 = q.y1 - kPillMargin;
            return true;
        }
        if (!icon && (head_is(q.name, layout::kHeadKeyGlyph) || head_is(q.name, layout::kHeadKeyGlyphWide))) icon = &q;
    }
    if (icon) { w->x0 = icon->x0; w->y0 = icon->y0; w->x1 = icon->x1; w->y1 = icon->y1; }
    return false;
}

// A storage box with pages of its own (a big box) draws its own L / R buttons in its grid layout (layout::kHeadBoxPage);
// a standard box has none, and the game pages the bag whichever panel the cursor is in.
// Logs at Info once per box screen and answer: a big box whose L / R panes are not found reads as a standard box (its own page
// buttons and page swipes into the box are then off), and the log line tells the two apart in a tester log.
bool paged_box(const std::vector<Pane>& panes, uint64_t screen) {
    const bool paged = std::any_of(panes.begin(), panes.end(), [](const Pane& p) { return p.lay_id == layout::kLayBoxGrid && (head_is(p.name, layout::kHeadBoxPage) || head_is(p.name, layout::kHeadBoxPageInner)); });
    static uint64_t last_screen = 0;
    static int last = -1;
    if (screen != last_screen || static_cast<int>(paged) != last)
        NXLOG_I(kTag, "touch map: storage box: its own page buttons %s", paged ? "found (a big box)" : "not found (a standard box, or a big box whose L / R are not known: no page buttons by touch)");
    last_screen = screen;
    last = paged;
    return paged;
}

// The page button under the point, from the kept picture.
bool page_button_at(const std::vector<Pane>& panes, const Screen& sc, float px, float py, Where* w) {
    for (const Pane& p : panes) {
        if (!p.contains(px, py)) continue;
        if (const Act a = page_button(p, sc); a != Act::None) {
            w->hit = Hit::PageButton;
            w->act = a;
            // with a storage box open the game gives L / R to the panel the cursor is in: whose buttons these are
            // (both panels' buttons are instances of the same L / R part layouts: the box's sit above the bag's grid)
            if (sc.kind == Kind::Bag && sc.grid_first == layout::kBoxPageSlots && paged_box(panes, sc.screen)) {
                float bag_top = 1e9f;
                for (const Pane& q : panes)
                    if (q.lay_id == layout::kLayBagGrid) bag_top = std::min(bag_top, q.y0);
                w->box_page = p.cy() < bag_top ? 1 : 2;
            }
            set_pane(w, p);
            set_shape(w, p, panes);
            return true;
        }
    }
    return false;
}

// What a prompt part (its kNameFrame frame) stands for, from the key guide parts recorded by part_filled: not a recorded part, a part
// whose button is known (filled in its widget's latest pass), or one given another prompt since (stale: its button is not known).
struct Guides {
    Guide list[kGuides];
    WidgetPass passes[kWidgets];
    bool full = false;
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    Guides() {
        std::lock_guard<std::mutex> lock(g.m);
        std::memcpy(list, g.guides, sizeof list);
        std::copy(std::begin(g.passes), std::end(g.passes), std::begin(passes));
        full = g.full;
    }
    const Guide* of(const Pane& frame, const std::vector<Layout>& layouts) const {
        const uint64_t lay = frame.lay >= 0 && static_cast<size_t>(frame.lay) < layouts.size() ? layouts[static_cast<size_t>(frame.lay)].ptr : 0;
        for (const Guide& gd : list)
            if (lay && gd.layout == lay) return &gd;
        return nullptr;
    }
    // Fresh: filled in its widget's latest pass, or in the one before while the latest is still being filled (within kPassNs). A
    // widget no longer tracked (evicted by a newer one) is not known to have refilled the part: stale too, never fresh.
    bool stale(const Guide& gd) const {
        return std::none_of(std::begin(passes), std::end(passes), [&](const WidgetPass& w) {
            return w.widget == gd.widget && (w.pass == gd.pass || (w.prev == gd.pass && now - w.at <= kPassNs));
        });
    }
    // Its widget was evicted: whether the part still shows what was recorded is not known either way.
    bool untracked(const Guide& gd) const {
        return std::none_of(std::begin(passes), std::end(passes), [&gd](const WidgetPass& w) { return w.widget == gd.widget; });
    }
    // A fresh in-hand prompt (an item in hand) drawn in the picture: its widget, 0 when none.
    uint64_t in_hand(const std::vector<Pane>& panes, const std::vector<Layout>& layouts) const {
        for (const Pane& p : panes) {
            const Guide* gd = name_hash(p.name) == layout::kNameFrame ? of(p, layouts) : nullptr;
            if (gd && !stale(*gd) && gd->action == layout::kActionPutAway) return gd->widget;
        }
        return 0;
    }
    Act act(const Guide& gd) const { return stale(gd) ? Act::None : act_of_button(gd.button); }
};

// The prompt under the point, from the kept picture (the key guide parts are in the scanner's pools; a list the game hides is not
// drawn, so not kept). A part's frame (kNameFrame) is as wide as its longest text, so the frames of a row overlap; of the parts whose
// frame holds the point (with a finger's margin), the one whose button icon (kHeadKey) starts closest left of it (the text
// follows its icon); of icons in one column (the world's prompt list: frames 72 px high at a 46 px pitch, so each overlaps the next),
// the frame whose centre is nearest in height (the frame found first would win: a point on Bag's icon read as Focus). A stale
// part (see Guide) is a prompt with act None: a tap on it presses nothing, rather than its old button. One exception: with an item
// in hand (a fresh in-hand prompt) a stale part of the in-hand prompt's own widget is the handy bag row's item prompt, and the in-hand item's
// action is on A (use or place), so it stands for A.
bool prompt_at(const std::vector<Pane>& panes, const std::vector<Layout>& layouts, float px, float py, Where* w) {
    const Guides guides;
    const uint64_t hand = guides.in_hand(panes, layouts);
    float best_x = -1e9f, best_d = 1e9f;
    for (const Pane& frame : panes) {
        if (name_hash(frame.name) != layout::kNameFrame) continue;
        if (px < frame.x0 - 12.f || px > frame.x1 + 12.f || py < frame.y0 - 6.f || py > frame.y1 + 6.f) continue;
        const Guide* gd = guides.of(frame, layouts);
        if (!gd) continue;
        const Act act = hand && gd->widget == hand && guides.stale(*gd) ? Act::BtnA : guides.act(*gd);
        // a stale part takes its own rectangle only: through the finger's margin it would read as a grown margin with act None, and a
        // world tap there would press Act::None
        if (act == Act::None && (!guides.stale(*gd) || !frame.contains(px, py))) continue;
        if (gd->action == layout::kActionDrop && !frame.contains(px, py)) continue;   // a destructive prompt: no finger margin
        for (const Pane& icon : panes) {
            if (icon.lay != frame.lay || !head_is(icon.name, layout::kHeadKey)) continue;
            const float d = std::fabs(frame.cy() - py);
            if (icon.x0 > px + 6.f || icon.x0 < best_x - 2.f || (icon.x0 <= best_x + 2.f && d >= best_d)) break;
            best_x = icon.x0;
            best_d = d;
            w->hit = Hit::Prompt;
            w->act = act;
            w->grown = !frame.contains(px, py);   // on the finger's margin round the frame: not the own rectangle (the edge band)
            set_pane(w, frame);
            set_shape(w, frame, panes);
            w->layout = layouts[static_cast<size_t>(frame.lay)].ptr;   // frame.lay is valid: guides.of found its record
            break;
        }
    }
    return w->hit == Hit::Prompt;
}

// A thumb-sized hit area for prompts and page buttons (the prompts' own rectangles are too small to hit with a thumb): the
// part's own rectangle (a key guide part's drawn pill, not its frame: the frame is as wide as the longest text the part may hold,
// so a margin built on it reached into the empty space beside the pill, a tap 60 px left of the bag's first prompt pressed Info,
// a desktop test 2026-12-01; else the frame or the page button's pane) grown around its centre to at least kThumbH canvas pixels high (about 9 mm on a phone picture 65 mm tall) and
// kThumbW wide, sideways only up to the midpoint to a neighbour in the same row (a tap well beside a box stays outside). The grown
// margin is weaker than anything the player could have aimed at: it counts only after the own rectangles, the entries
// and the page buttons, and only outside every panel (a gap between slots or a title bar stays Nothing); never in the talk window or a
// choice box; a prompt whose button is not known does not grow, nor Drop (layout::kActionDrop: destructive), and no margin reaches over
// Drop's column. Of the grown areas holding the point the nearest centre wins; Where
// keeps the own rectangle (the highlight) and says `grown`. kMinTapNs applies to a tap through a grown margin, and the edge band takes
// none (input/pkp_touch.cpp, ui/pkp_menu_touch.cpp).
constexpr float kThumbW = 220.f, kThumbH = 150.f;

// What a prompt frame or page button stands for (None: not one, or a prompt whose button is not known).
Act part_act(const Pane& p, const std::vector<Layout>& layouts, const Guides& guides, uint64_t hand, const Screen& sc) {
    if (name_hash(p.name) != layout::kNameFrame) return page_button(p, sc);
    const Guide* gd = guides.of(p, layouts);
    if (!gd) return Act::None;
    return hand && gd->widget == hand && guides.stale(*gd) ? Act::BtnA : guides.act(*gd);
}

bool thumb_at(const std::vector<Pane>& panes, const std::vector<Layout>& layouts, const Guides& guides, const Screen& sc,
              float px, float py, Where* w) {
    // Drop's column (its drawn shape's width, the row's thumb height) is no prompt's margin: the frames of a row overlap, so a
    // neighbour's grown margin reached over it (a finger 1 mm above Drop pressed Hold to Sort, a desktop test 2026-12-01)
    for (const Pane& p : panes) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, layouts) : nullptr;
        if (!gd || gd->action != layout::kActionDrop) continue;
        Where s;
        set_pane(&s, p);
        set_shape(&s, p, panes);
        if (px >= s.x0 && px <= s.x1 && std::fabs(py - p.cy()) <= std::max(p.y1 - p.y0, kThumbH) * 0.5f) return false;
    }
    const uint64_t hand = guides.in_hand(panes, layouts);
    // the rectangle a part's margin grows from: its pill where it draws one, else its frame / pane
    auto base = [&](const Pane& q) {
        Where r;
        set_pane(&r, q);
        if (!set_shape(&r, q, panes)) set_pane(&r, q);
        return r;
    };
    float best = 1e9f;
    for (const Pane& p : panes) {
        const Act act = part_act(p, layouts, guides, hand, sc);
        if (act == Act::None) continue;
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, layouts) : nullptr;
        if (gd && gd->action == layout::kActionDrop) continue;   // a destructive prompt never grows
        const Where r = base(p);
        const float cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f;
        if (std::fabs(py - cy) > std::max(r.y1 - r.y0, kThumbH) * 0.5f) continue;
        float x0 = std::min(r.x0, cx - kThumbW * 0.5f), x1 = std::max(r.x1, cx + kThumbW * 0.5f);
        for (const Pane& n : panes) {   // a neighbour in the same row: the grown margin stops at the midpoint between the centres
            if (&n == &p || part_act(n, layouts, guides, hand, sc) == Act::None) continue;
            const Where nr = base(n);
            const float ncx = (nr.x0 + nr.x1) * 0.5f;
            if (std::fabs((nr.y0 + nr.y1) * 0.5f - cy) > 8.f) continue;
            if (ncx < cx) x0 = std::max(x0, (ncx + cx) * 0.5f);
            else x1 = std::min(x1, (ncx + cx) * 0.5f);
        }
        x0 = std::min(x0, r.x0);
        x1 = std::max(x1, r.x1);
        if (px < x0 || px > x1) continue;
        const float d = std::hypot(cx - px, cy - py);
        if (d >= best) continue;
        best = d;
        w->hit = name_hash(p.name) == layout::kNameFrame ? Hit::Prompt : Hit::PageButton;
        w->act = act;
        w->grown = true;
        set_pane(w, p);
        set_shape(w, p, panes);
        w->layout = w->hit == Hit::Prompt ? layouts[static_cast<size_t>(p.lay)].ptr : 0;   // a prompt's part_act found its record
    }
    return best < 1e9f;
}

// The world HUD's move wheel centre under the point: ZR, the button the wheel shows (use the current move). Its sides are not taken:
// the move before / after has no button of its own (d-pad left / right in the world move the handy bag's selection).
bool move_wheel_at(const std::vector<Pane>& panes, float px, float py, Where* w) {
    for (const Pane& p : panes) {
        if (p.lay_id != layout::kLayMoveHud || name_hash(p.name) != layout::kNameMoveCentre || !p.contains(px, py)) continue;
        w->hit = Hit::Prompt;
        w->act = Act::BtnZR;
        set_pane(w, p);
        return true;
    }
    return false;
}

// The world's interaction cross under the point: its body (layout::kNameFrame) or its backdrop under the key and the text. The button is the
// game's own for the cross's action (cross_guide: the pad's places can move the large key), so a tap does what the pad's button does.
bool cross_at(const std::vector<Pane>& panes, float px, float py, Where* w) {
    for (const Pane& p : panes) {
        if (p.lay_id != layout::kLayBubbleCross || !p.contains(px, py)) continue;
        if (name_hash(p.name) != layout::kNameFrame && !head_is(p.name, layout::kHeadCrossBackdrop)) continue;
        const Act a = cross_button();
        if (a == Act::None) return false;
        w->hit = Hit::Prompt;
        w->act = a;
        w->grown = true;   // a tap presses it, a drag from it is the camera (it sits mid-picture where a look-around starts)
        set_pane(w, p);
        // its shape: the pill from the large key to the backdrop's end, drawn 5 px inside them (929..1127 x 766..826 for the key
        // 924..996 x 761..833 and the backdrop's right edge 1132, a phone shot 2026-11-30)
        const Pane* key = nullptr;
        const Pane* back = nullptr;
        for (const Pane& q : panes) {
            if (q.lay != p.lay) continue;
            if (head_is(q.name, layout::kHeadKeyGlyphWide) && q.alpha == 255) key = &q;
            if (head_is(q.name, layout::kHeadCrossBackdrop)) back = &q;
        }
        if (key && back) {
            constexpr float kIn = 5.f;
            w->x0 = key->x0 + kIn; w->y0 = key->y0 + kIn; w->x1 = back->x1 - kIn; w->y1 = key->y1 - kIn;
        }
        return true;
    }
    return false;
}

// Photo mode's round buttons (layout::kLayPhotoButtons): the instances with a glyph. The shutter (A) is the one drawn with
// layout::kNamePhotoShutterDisc; the others, right to left, are X (selfie) and Y (frame; hidden while the selfie camera is on). Each
// takes the point on its drawn disc (its largest disc pane), which is also its shape (Where x0..y1).
bool photo_button_at(const std::vector<Pane>& panes, float px, float py, Where* w) {
    constexpr int kMax = 3;   // the glyph buttons: A (shutter), X (selfie), Y (frame); the two small buttons carry no glyph
    const Pane* disc[kMax] = {};
    bool shutter[kMax] = {};
    int n = 0;
    for (const Pane& g : panes) {
        if (g.lay_id != layout::kLayPhotoButtons || !head_is(g.name, layout::kHeadKeyGlyphWide)) continue;
        const Pane* d = nullptr;   // the instance's largest drawn disc
        for (const Pane& p : panes) {
            const uint32_t h = p.lay == g.lay ? name_hash(p.name) : 0;
            if ((h == layout::kNamePhotoDisc || h == layout::kNamePhotoShutterDisc) && (!d || p.area() > d->area())) d = &p;
        }
        if (!d) {   // per tap only: a renamed or new disc pane turns every photo button off, and this line shows it
            NXLOG_I(kTag, "touch map: photo button with no known disc pane (glyph at %.0f,%.0f): photo buttons off", g.cx(), g.cy());
            return false;
        }
        if (n == kMax) return false;
        shutter[n] = name_hash(d->name) == layout::kNamePhotoShutterDisc;
        disc[n++] = d;
    }
    // A first, then the rest right to left
    int order[kMax], m = 0;
    for (int i = 0; i < n; ++i)
        if (shutter[i]) order[m++] = i;
    if (m != 1) return false;
    for (int i = 0; i < n; ++i)
        if (!shutter[i]) order[m++] = i;
    std::sort(order + 1, order + m, [&](int a, int b) { return disc[a]->cx() > disc[b]->cx(); });
    constexpr Act kActs[kMax] = {Act::BtnA, Act::BtnX, Act::BtnY};
    for (int k = 0; k < m; ++k) {
        const Pane* d = disc[order[k]];
        if (!d->contains(px, py)) continue;
        w->hit = Hit::Prompt;
        w->act = kActs[k];
        set_pane(w, *d);
        return true;
    }
    return false;
}

// A push button takes a tap only once its screen has been on top kButtonSettle and a picture kept after that: the buy button sits over the
// Shop cards of row 1 (774..1146 x 743..863 against y 500..808), so a quick second tap on a card, whose first tap opened the detail,
// would buy.
constexpr auto kButtonSettle = std::chrono::milliseconds(300);

// A screen's one push button, its Confirm the A prompt (layout::kLayInputButton: a PC page's button;
// layout::kLayShopBuyButton: the Shop detail's buy button): the point on it is A, when it is the only such button
// drawn (two or more are a list: the walk's).
bool push_button(const Pane& p) {
    return (p.lay_id == layout::kLayInputButton && head_is(p.name, layout::kHeadInputButton)) ||
           (p.lay_id == layout::kLayShopBuyButton && head_is(p.name, layout::kHeadBuyButton));
}
bool input_button_at(const std::vector<Pane>& panes, const Screen& sc, float px, float py, Where* w) {
    const Pane* hit = nullptr;
    int n = 0;
    for (const Pane& p : panes) {
        if (!push_button(p)) continue;
        ++n;
        if (p.contains(px, py)) hit = &p;
    }
    if (!hit || n != 1) return false;
    if (std::chrono::steady_clock::now() < sc.since + kButtonSettle || menu_picture::picture().at < sc.since + kButtonSettle) {
        NXLOG_I(kTag, "touch map: a push button of a screen just opened: no tap yet");
        w->hit = Hit::Nothing;
        return true;
    }
    w->hit = Hit::Prompt;
    w->act = Act::BtnA;
    set_pane(w, *hit);
    w->radius = 1e6f;   // a pill
    return true;
}

// The entry under the point on a screen with no adapter: the smallest entry pane ([item]) holding it that belongs to a list (at least
// one other entry of its layout id with the same name stem), not a key guide part and not a full-screen backdrop. 0 when none.
const Pane* list_entry_at(const std::vector<Pane>& panes, float px, float py) {
    constexpr float kBackdrop = 0.5f * menu_picture::kCanvasW * menu_picture::kCanvasH;
    const Pane* best = nullptr;
    for (const Pane& p : panes) {
        if (!p.item || !p.contains(px, py) || p.area() >= kBackdrop || name_hash(p.name) == layout::kNameKeyGuidePill0) continue;
        if (best && p.area() >= best->area()) continue;
        if (std::none_of(panes.begin(), panes.end(), [&p](const Pane& q) { return &q != &p && q.item && menu_picture::same_list(p, q); })) continue;
        best = &p;
    }
    return best;
}

// The frame of the game's common window (Requests, DLC, the Pokedex, the PC), in canvas pixels: the red frame is
// drawn at 60..1859 x 56..1023 (Requests) / 1012 (Pokedex) and the PC's outline at 60..1860 (phone shots at layout scale 1, a few
// pixels of slack). Its top is the canvas's: the header's tab icons stand above the frame. Beside, above or below it is outside.
bool in_window(float px, float py) { return px >= 56.f && px <= 1864.f && py >= 0.f && py <= 1028.f; }

// Inside a panel of the top screen. Bag, main menu, unmapped screens: a kept pane under the point that is not a full-screen backdrop
// (the main menu's frame covers the canvas) nor a key guide part (a prompt's own frame and icons: the prompt row is no panel).
// World: the HUD pouch only (the panes of a screen closing over it still draw for a moment). Requests, DLC, the Pokedex: drawn in a
// full-canvas window whose panes cover the canvas, so inside its frame (in_window); the PC too. Choice boxes: see choice_window.
bool in_panel(const std::vector<Pane>& panes, const std::vector<Layout>& layouts, const Guides& guides, Kind kind, float px,
              float py) {
    constexpr float kBackdrop = 0.9f * menu_picture::kCanvasW * menu_picture::kCanvasH;
    if (kind == Kind::Requests || kind == Kind::Dlc || kind == Kind::Dex || kind == Kind::PcTop || kind == Kind::Tips || kind == Kind::Settings ||
        kind == Kind::Challenges || kind == Kind::Shop || kind == Kind::PcItems)
        return in_window(px, py);
    for (const Pane& p : panes) {
        if (!p.contains(px, py) || p.area() >= kBackdrop || (kind == Kind::None && p.lay_id != layout::kLayHandyRow)) continue;
        if (kind != Kind::None && guides.of(p, layouts)) continue;   // a part of a recorded prompt
        return true;
    }
    return false;
}

// The choice box's window (layout::kHeadChoiceWindow + its count): the choice parts are as wide as the longest text a box may hold (1289..1885 for a
// Yes / No window drawn at 1258..1556), so they count only inside it, and it is the box's only panel (a tap beside it is outside).
const Pane* choice_window(const std::vector<Pane>& panes) {
    for (const Pane& p : panes)
        if (p.lay_id == layout::kLayChoices && head_is(p.name, layout::kHeadChoiceWindow)) return &p;
    return nullptr;
}

// Where an entry pane takes a finger, so that a gap between two entries hits nothing (measured on 1280 x 720 frames). Item slots: the part
// is 128 px at a 106 px pitch, its round button about 88 px: the inner 70 %. Requests cards: the part is 560 x 268 at 550 / 256 px,
// the card drawn about 488 x 224: 6 % off each side. Choices: clipped to the window. Others: the pane.
Pane hit_rect(const Pane& p, const Pane* window) {
    Pane r = p;
    float inset = 0.f;   // of the width / height, each side
    if (p.lay_id == layout::kLayBagGrid || p.lay_id == layout::kLayHandyRow || p.lay_id == layout::kLayBoxGrid) inset = 0.15f;
    if (p.lay_id == layout::kLayRequests) inset = 0.06f;
    if (p.lay_id == layout::kLayDexPageTabs) {   // a 60 px tab icon: half the 92 px pitch's gap on each side, a bit above and below
        r.x0 -= 16.f; r.x1 += 16.f; r.y0 -= 12.f; r.y1 += 12.f;
        return r;
    }
    if (inset > 0.f) {
        const float dx = (p.x1 - p.x0) * inset, dy = (p.y1 - p.y0) * inset;
        r.x0 += dx; r.x1 -= dx; r.y0 += dy; r.y1 -= dy;
    } else if (p.lay_id == layout::kLayChoices && window) {
        r.x0 = std::max(r.x0, window->x0); r.x1 = std::min(r.x1, window->x1);
        r.y0 = std::max(r.y0, window->y0); r.y1 = std::min(r.y1, window->y1);
    }
    return r;
}

// The drawn shape of an entry (Where x0..y1, the press highlight's rectangle) where it is smaller than the hit rectangle: the main
// menu's icons and the Pokedex's cells are discs about 74 % / 78 % of their 180 px parts (a phone shot 2026-11-30: 134 and 140 px),
// so 14 % off each side; a Requests card is drawn 488 x 224 in its 560 x 268 part. Item slots keep their hit rectangle (the inner
// 70 %, inside the drawn slot).
void set_entry_shape(Where* w, const Pane& p) {
    float ix = 0.f, iy = 0.f;   // of the width / height, each side
    if (p.lay_id == layout::kLayMainMenu || p.lay_id == layout::kLayDexList) ix = iy = 0.14f;
    else if (p.lay_id == layout::kLayRequests) { ix = 0.065f; iy = 0.085f; }
    else if (p.lay_id == layout::kLayHabitatList) {   // the card, a rounded blob 344 x 220 in its 344 x 240 cell: a pill well inside it
        ix = 0.08f; iy = 0.14f;
        w->radius = 1e6f;
    } else if (p.lay_id == layout::kLayChallengeCard) {   // the card drawn about 12 px inside its 608 x 344 pane (a phone shot 2026-12-01)
        w->x0 = p.x0 + 14.f; w->x1 = p.x1 - 14.f; w->y0 = p.y0 + 12.f; w->y1 = p.y1 - 12.f;
        w->radius = 30.f;
        return;
    } else if (p.lay_id == layout::kLayTipsList) {   // the cell's button at 137..792 in its 87..819 cell, 5 px in at the top
        w->x0 = p.x0 + 56.f; w->x1 = p.x1 - 33.f; w->y0 = p.y0 + 9.f; w->y1 = p.y1 - 9.f;
        w->radius = 28.f;
        return;
    } else if (p.lay_id == layout::kLaySettingsRow) {   // its frame (kNameSettingsRow) is the drawn row, its corners rounded about 45 px
        w->x0 = p.x0 + 10.f; w->x1 = p.x1 - 10.f; w->y0 = p.y0 + 10.f; w->y1 = p.y1 - 10.f;
        w->radius = 40.f;
        return;
    } else if (p.lay_id == layout::kLayDexPageTabs) {   // the tab's own 60 px hit area round its 52 px icon
        w->x0 = p.x0 + 4.f; w->x1 = p.x1 - 4.f; w->y0 = p.y0 + 4.f; w->y1 = p.y1 - 4.f;
        return;
    } else return;
    const float dx = (p.x1 - p.x0) * ix, dy = (p.y1 - p.y0) * iy;
    w->x0 = p.x0 + dx; w->x1 = p.x1 - dx; w->y0 = p.y0 + dy; w->y1 = p.y1 - dy;
}

// A Settings row's value strip under the point (layout::kLaySettingsValues, one instance inside the row): the d-pad steps from the
// current value (layout::kNameValueCursor) to the touched one, values in their order left to right. 0 when the point is on no strip (the label),
// on the current value, or the strip has no cursor drawn.
int settings_steps(const std::vector<Pane>& panes, const Pane& row, float px) {
    const Pane* strip = nullptr;
    for (const Pane& q : panes)
        if (q.lay_id == layout::kLaySettingsValues && name_hash(q.name) == layout::kNameFrame && q.cy() > row.y0 && q.cy() < row.y1 &&
            px >= q.x0 - 20.f && px <= q.x1 + 20.f)
            strip = &q;
    if (!strip) return 0;
    std::vector<float> xs;
    float cursor = -1e9f;
    for (const Pane& q : panes) {
        if (q.lay != strip->lay) continue;
        if (part_number(q.name, layout::kStemSettingsValue) >= 0) xs.push_back(q.cx());
        else if (name_hash(q.name) == layout::kNameValueCursor) cursor = q.cx();
    }
    if (xs.size() < 2 || cursor < -1e8f) return 0;
    std::sort(xs.begin(), xs.end());
    const auto nearest = [&xs](float x) {
        size_t k = 0;
        for (size_t i = 1; i < xs.size(); ++i)
            if (std::fabs(xs[i] - x) < std::fabs(xs[k] - x)) k = i;
        return static_cast<int>(k);
    };
    return nearest(px) - nearest(cursor);
}

// A Settings slider row: the bar (layout::kNameGaugeBar) and its knob (kNameGaugeKnob)
// (probe run 2026-11-30, a slider row: bar 827..1587, knob 20 px wide at 1197..1217 for 3 of 1..5).
struct Bar { float x0 = 0, x1 = 0, knob = -1.f; };
Bar bar_of(const std::vector<Pane>& panes, int lay) {
    Bar b;
    bool bar = false;
    for (const Pane& q : panes) {
        if (q.lay != lay || q.lay < 0) continue;
        if (name_hash(q.name) == layout::kNameGaugeBar) { b.x0 = q.x0; b.x1 = q.x1; bar = true; }
        else if (name_hash(q.name) == layout::kNameGaugeKnob) b.knob = q.cx();
    }
    if (!bar || b.x1 - b.x0 < 10.f || b.knob < -0.5f) return {};
    b.knob = std::clamp((b.knob - b.x0) / (b.x1 - b.x0), 0.f, 1.f);
    return b;
}
int lay_index(uint64_t layout_ptr) {
    const auto& ls = menu_picture::picture().layouts;
    for (size_t i = 0; i < ls.size(); ++i)
        if (layout_ptr && ls[i].ptr == layout_ptr) return static_cast<int>(i);
    return -1;
}

// A panel the PC draws inside its own screen is open (the environment details, the checkbox popup): its panes cover the PC's buttons,
// which stay in the picture under it, so a tap there is no button. The PC's popup 0x100 is not among them: its layout is not known
// (core/pkp_layout.h).
bool pc_panel(const std::vector<Pane>& panes) {
    return std::any_of(panes.begin(), panes.end(), [](const Pane& p) {
        return p.lay_id == layout::kLayComfortLine || p.lay_id == layout::kLayPcCheckbox;
    });
}

// The world's prompt list recalled while the game hides it (after a screen closes the list stays hidden for about 1 s at any frame
// rate, the player's state lacking its "guide may show" bit, and a tap on Bag would be a stick touch). Main thread only.
// The list is the prompt widget that shows the Menu prompt (Plus); its frames and buttons are kept from the last current world
// picture taken while the game's list read shown (state 2, set_prompt_list_shown from ui/pkp_touch_guide.cpp: while it hides or
// shows its frames slide, the Bag frame was seen at x -55). While it does not read shown and it did, or the world came back, less
// than kRecallMs ago, a point on a kept frame (no prompt of the picture took it first) is that prompt, as a grown margin
// (Where::grown: a tap presses it, a drag is what it would have been without it, the edge band and kMinTapNs apply). Its button is
// pressed as the pad would press it: the pad's X opens the bag 0.24 s after a close at 20 fps, the list still hidden.
// kRecallMs covers Full, where ui/pkp_touch_guide.cpp holds the list shown (back 1.05 to 1.6 s after a close): a list hidden longer is
// one the game hides on purpose, and a tap there is the world's. Surfaces does not hold the list (the game kept it hidden 4 to 6 s
// after a bag close on a phone) and a world tap there does nothing, so the recall has no time limit: it is off while the list reads
// shown or a screen is up, every part of the current picture is looked at first, and the frames are the list's own from its last shown
// picture. In both modes the kept frames are dropped while the player is not loaded (a door or area load: they are another place's).
constexpr auto kRecallMs = std::chrono::milliseconds(2000);
struct Recall {
    uint64_t widget = 0;
    std::vector<Pane> frames;
    std::vector<Act> acts;
    std::chrono::steady_clock::time_point seen{}, world_since{}, kept_at{};
    Kind last_kind = Kind::None;
};
Recall rc;
std::atomic<bool> g_list_shown{false};   // written by the game-frame tick (touch_guide), read on the main thread

bool recall_at(float px, float py, Where* w) {
    if (rc.frames.empty()) return false;
    const auto now = std::chrono::steady_clock::now();
    const bool timed = touch_mode::now() != touch_mode::Mode::Surfaces;
    if (g_list_shown.load(std::memory_order_relaxed) ||
        (timed && now - rc.seen > kRecallMs && now - rc.world_since > kRecallMs))
        return false;
    for (size_t i = 0; i < rc.frames.size(); ++i) {
        if (!rc.frames[i].contains(px, py)) continue;
        w->hit = Hit::Prompt;
        w->act = rc.acts[i];
        w->grown = true;
        set_pane(w, rc.frames[i]);
        // its shape: the list's button icon, 48 px at 19, 12 inside the frame (pane dump 2026-11-30: frame 30,1003, icon 49,1015)
        w->x0 = rc.frames[i].x0 + 19.f; w->y0 = rc.frames[i].y0 + 12.f; w->x1 = w->x0 + 48.f; w->y1 = w->y0 + 48.f;
        return true;
    }
    return false;
}

}  // namespace

void remember() {
    Kind kind;
    bool live;
    {
        std::lock_guard<std::mutex> lock(g.m);
        kind = g.screen.kind;
        live = g.snap.player_live;
    }
    if (!live) {
        rc.frames.clear();
        rc.acts.clear();
    }
    const auto now = std::chrono::steady_clock::now();
    if (kind != Kind::None) {
        rc.last_kind = kind;
        return;
    }
    if (rc.last_kind != Kind::None) rc.world_since = now;
    rc.last_kind = Kind::None;
    const menu_picture::Picture& s = menu_picture::picture();
    const int age = menu_picture::age_ms();
    if (!live || !g_list_shown.load(std::memory_order_relaxed) || age < 0 || age > kPictureMaxMs || s.at == rc.kept_at) return;
    rc.kept_at = s.at;
    const Guides guides;
    uint64_t widget = 0;
    for (const Pane& p : s.panes) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, s.layouts) : nullptr;
        if (gd && guides.act(*gd) == Act::BtnPlus) { widget = gd->widget; break; }
    }
    if (!widget) return;
    rc.widget = widget;
    rc.frames.clear();
    rc.acts.clear();
    for (const Pane& p : s.panes) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, s.layouts) : nullptr;
        // never an A prompt: a recalled A would skip a_on_prompt's guard (an item in hand, a stale fill), and the list's own buttons
        // (the world's other key guide prompts, on X, ZL, the right stick and +) are not A
        if (!gd || gd->widget != widget || guides.act(*gd) == Act::None || guides.act(*gd) == Act::BtnA) continue;
        rc.frames.push_back(p);
        rc.acts.push_back(guides.act(*gd));
    }
    rc.seen = now;
}

void set_prompt_list_shown(bool shown) { g_list_shown.store(shown, std::memory_order_relaxed); }

void install(uint64_t base) {
    g.base = base;
    {
        std::lock_guard<std::mutex> lock(g.m);
        g.screen = {};
        g.snap = {};
        for (Guide& gd : g.guides) gd = {};
        for (WidgetPass& w : g.passes) w = {};
        g.full = false;
    }
    key_guide::add({.name = "touch_map", .part_filled = &part_filled});
}

void tick(::Ctx* c, uint64_t base, bool player_live) {
    const screens::Top top = screens::top(base, 0);
    Snapshot sn;
    sn.top = top;
    sn.player_live = player_live;
    sn.hud_slot = select::hud_slot(base);
    for (; sn.n_sels < Snapshot::kSelectors; ++sn.n_sels) {
        const uint64_t sel = screens::selector(top.screen, sn.n_sels);
        if (!sel) break;
        sn.sels[sn.n_sels] = {sel, screens::selected(sel), screens::count(sel)};
    }
    sn.input_off = screens::input_off(sn.sels[0].ptr);
    if (top.kind == Kind::Bag && ok(top.screen + layout::kBagState, 4)) sn.bag_state = rd<int32_t>(top.screen + layout::kBagState);
    Screen sc;
    sc.kind = top.kind;
    sc.cls = top.cls;
    sc.screen = top.screen;
    sc.lower_header = header_kind(screens::top(base, 0, 1).kind);
    if (top.kind == Kind::PcTop && sn.n_sels > 2) {
        sc.pc_cols[0] = sn.sels[1].count;
        sc.pc_cols[1] = sn.sels[2].count;
    }
    if (top.kind == Kind::Bag && ok(top.screen, layout::kBagHandyLast + 4)) {
        sc.grid_first = rd<int32_t>(top.screen + layout::kBagGridFirst);
        sc.grid_last = rd<int32_t>(top.screen + layout::kBagGridLast);
        sc.handy_first = rd<int32_t>(top.screen + layout::kBagHandyFirst);
        sc.handy_last = rd<int32_t>(top.screen + layout::kBagHandyLast);
#if NXRT_TESTTOOLS
        if (g.test_no_handy) sc.handy_first = sc.handy_last = -1;
#endif
        // no page selector reads -1: page 0, as the bag's own build takes it (main+0xfee98c clamps the page at 0)
        sc.page = std::max(0, screens::selected(screens::selector(top.screen, 1)));
        sc.bag_state = sn.bag_state;
    } else if ((sc.list = select::shown_list(c, base, top, &sc.list_kind))) {
        const uint64_t sel = screens::selector(sc.list, 0);
        if (!ok(sel, layout::kSelFirstRow + 4)) {
            sc.list = 0;
            sc.list_kind = select::List::None;
        } else {
            sn.list = {sel, screens::selected(sel), screens::count(sel)};
            sn.list_kind = sc.list_kind;
            const int32_t scroll = rd<int32_t>(sel + layout::kSelScroll), row = rd<int32_t>(sel + layout::kSelFirstRow);
            // the list redraw's rule (layout::kDexRowShift), proven on the Pokedex list, taken for the other lists' cells too
            int32_t shift = 0;
            if (scroll == 3 || scroll == 12) shift = -3;
            else if (const uint64_t at = base + layout::kDexRowShift + 4 * static_cast<uint64_t>(scroll); scroll >= 0 && scroll < 12 && ok(at, 4))
                shift = rd<int32_t>(at);
            const int first = row + shift;
            sc.list_count = sn.list.count;
            sc.list_cols = std::max(1, screens::columns(sel));
            sc.list_rows = rd<int32_t>(sel + layout::kSelRows);
            sc.list_first = first >= 0 && !screens::input_off(sel) ? first * sc.list_cols : -1;
            sc.list_top = !screens::input_off(sel) ? row : -1;
            sn.list_first_row = row;
            sn.list_input_off = screens::input_off(sel);
            sn.list_cols = sc.list_cols;
            sn.list_rows = sc.list_rows;
            if (sc.list_kind == select::List::Dex) sc.tabs = sn.n_sels > 0 ? sn.sels[0].count : -1;
            static int last_first = -2, last_scroll = -1;
            if (sc.list_first != last_first || scroll != last_scroll)
                NXLOG_D(kTag, "touch map: %s list first row %d scroll %d -> cell 0 = entry %d (selected %d of %d)",
                        select::list_name(sc.list_kind), row, scroll, sc.list_first, sn.list.selected, sn.list.count);
            last_first = sc.list_first;
            last_scroll = scroll;
        }
    } else if (top.kind == Kind::Talk) {
        const uint64_t w = guest::call(c, base + layout::kTalkChoices, top.screen, 0, 0, 0, 0, guest::scratch(c));
        const int32_t shown = ok(w, layout::kWidgetShown + 4) ? rd<int32_t>(w + layout::kWidgetShown) : 0;
        sc.choices = shown == layout::kWidgetShowing || shown == layout::kWidgetStateShown ? std::max(0, screens::count(screens::selector(w, 0))) : 0;
        static int last_choices = -1;
        if (sc.choices != last_choices) {   // on a change only (a tick per frame)
            NXLOG_I(kTag, "touch: talk choices: count %d (widget state %d)", sc.choices, shown);
            if (sc.choices > layout::kChoiceParts) NXLOG_W(kTag, "touch: talk choices: count %d is past the layout's %d parts: no row takes a tap", sc.choices, layout::kChoiceParts);
        }
        last_choices = sc.choices;
    }
    std::lock_guard<std::mutex> lock(g.m);
    if (top.screen != g.top_screen || top.cls != g.top_cls) {
        g.top_screen = top.screen;
        g.top_cls = top.cls;
        g.top_since = std::chrono::steady_clock::now();
    }
    sc.since = g.top_since;
    g.screen = sc;
    g.snap = sn;
}

Snapshot snapshot() {
    std::lock_guard<std::mutex> lock(g.m);
    return g.snap;
}

Where at(float u, float v, float aspect) {
    Screen sc;
    {
        std::lock_guard<std::mutex> lock(g.m);
        sc = g.screen;
    }
    float px, py;
    menu_picture::to_canvas(u, v, aspect, &px, &py);
    Where w;
    w.target.screen = sc.kind;
    // No picture of this screen yet (the first scan after a change), or none lately: no prompt, and Nothing, never Outside.
    const int age = menu_picture::age_ms();
    const bool current = age >= 0 && age <= kPictureMaxMs;
    const std::vector<Pane>& panes = menu_picture::picture().panes;
    if (current && prompt_at(panes, menu_picture::picture().layouts, px, py, &w)) return w;
    if (current && sc.kind == Kind::None && (move_wheel_at(panes, px, py, &w) || cross_at(panes, px, py, &w))) return w;
    // Photo mode: its round buttons; anywhere else is the camera (input/pkp_touch_photo.h), Nothing here.
    if (sc.kind == Kind::Photo) {
        if (current) photo_button_at(panes, px, py, &w);
        return w;
    }
    // The title waits for A (its one action; a press there loads the save), anywhere but on its prompts.
    if (sc.kind == Kind::Title) { w.dialog = true; return w; }
    // Tips, the Habitat Dex (the Pokedex's screen with no list shown): no entry pane rule proven (Tips: its tabs are a selector, the
    // topic list a child widget); every other kind not listed has none.
    // Unmapped needs no picture: it is the answer from the first frame on; the entry under the point only from a current one. The
    // header's L / R parts are page buttons there too, from a current picture of this screen.
    if (unmapped_kind(sc)) {
        if (current && (page_button_at(panes, sc, px, py, &w) || input_button_at(panes, sc, px, py, &w))) return w;
        const Pane* p = current ? list_entry_at(panes, px, py) : nullptr;
        if (!p && current) {
            const Guides guides;
            const auto& layouts = menu_picture::picture().layouts;
            // the Pokedex's screen with no list (Habitat Dex, an entry's detail) has real panels, as before it was a kind of its own
            const Kind panels = sc.kind == Kind::Dex ? Kind::Other : sc.kind;
            if (!in_panel(panes, layouts, guides, panels, px, py) && thumb_at(panes, layouts, guides, sc, px, py, &w)) return w;
        }
        w.hit = Hit::Unmapped;
        if (p) set_pane(&w, *p);
        return w;
    }
    if (!current) {
        if (sc.kind == Kind::None) recall_at(px, py, &w);
        return w;
    }
    // The talk window with no choice box shown: no panel, no entry (Nothing). It is a text waiting for A only while its advance arrow
    // (layout::kHeadTalkArrow) is drawn: a question's choice widget reads hidden (state 0) for its first 180 to 320 ms (a quit
    // question, a travel question), and a question box never draws the arrow, so no A can pick its default choice.
    if (sc.kind == Kind::Talk && sc.choices <= 0) {
        w.dialog = std::any_of(panes.begin(), panes.end(), [](const Pane& p) { return head_is(p.name, layout::kHeadTalkArrow); });
        return w;
    }
    // The first scan after the stack changed can still show the screen before (the new one draws a frame later): the bag and the main
    // menu count only once their own layout is in the picture, else an opening bag could read a tap on the world as outside.
    const uint32_t own = sc.kind == Kind::Bag ? layout::kLayBagGrid : sc.kind == Kind::MainMenu ? layout::kLayMainMenu : 0;
    if (own && std::none_of(panes.begin(), panes.end(), [own](const Pane& p) { return p.lay_id == own; })) return w;
    // The world's first pictures after the bag closed still hold the bag's close animation, and its handy bag row has the HUD
    // pouch's layout id: no world entry while the bag grid is in the picture (a tap must never pick another entry than the touched).
    const bool closing_bag = sc.kind == Kind::None &&
                             std::any_of(panes.begin(), panes.end(), [](const Pane& p) { return p.lay_id == layout::kLayBagGrid; });
    if (sc.kind == Kind::PcTop && pc_panel(panes)) {   // its own Close prompt resolved above; B beside the window as before
        w.hit = in_window(px, py) ? Hit::Nothing : Hit::Outside;
        return w;
    }
    const Pane* window = sc.kind == Kind::Talk ? choice_window(panes) : nullptr;
    if (sc.kind == Kind::Talk) {   // on a change only (each landing, lift and re-resolve calls this): the choice window, then the part
        // under the finger and what it maps to
        static Pane last_window{};
        static int last_count = -1, last_part = -1, last_index = -2;
        const Pane cur = window ? *window : Pane{};
        if (sc.choices != last_count || cur.x0 != last_window.x0 || cur.y0 != last_window.y0 || cur.x1 != last_window.x1 || cur.y1 != last_window.y1) {
            if (window)
                NXLOG_I(kTag, "touch map: talk tap at %.0f,%.0f: window %.0f,%.0f..%.0f,%.0f, count %d", px, py, window->x0, window->y0, window->x1,
                        window->y1, sc.choices);
            else
                NXLOG_I(kTag, "touch map: talk tap at %.0f,%.0f: no choice window in the picture, count %d", px, py, sc.choices);
            last_count = sc.choices;
            last_window = cur;
            last_part = -1;
        }
        for (const Pane& p : panes) {
            const int part = choice_part(p);
            const Pane r = hit_rect(p, window);
            if (part < 0 || !r.contains(px, py)) continue;
            const int index = choice_index(part, sc.choices);
            if (part != last_part || index != last_index)
                NXLOG_I(kTag, "touch map: choice part %d rect %.0f,%.0f..%.0f,%.0f, count %d -> index %d (%s)", part, r.x0, r.y0, r.x1, r.y1,
                        sc.choices, index, index >= 0 ? "taken" : "refused: the box does not show it");
            last_part = part;
            last_index = index;
        }
    }
    // Of the entries under the point, the one whose centre is nearest (neighbouring parts overlap).
    float best_d = 1e9f;
    const Pane* best = nullptr;
    for (const Pane& p : panes) {
        if (closing_bag) break;
        select::Target t{};
        const Pane r = hit_rect(p, window);
        if (!r.contains(px, py) || !entry_of(p, panes, sc, &t)) continue;
        const float d = std::hypot(r.cx() - px, r.cy() - py);
        if (d >= best_d) continue;
        best_d = d;
        best = &p;
        w.hit = Hit::Entry;
        w.target = t;
        set_pane(&w, r);
    }
    if (best) set_entry_shape(&w, *best);
    if (best && sc.kind == Kind::Settings) {
        w.value_steps = settings_steps(panes, *best, px);
        if (const Bar b = bar_of(panes, best->lay); b.knob >= 0.f && px >= b.x0 - 40.f && px <= b.x1 + 40.f) {
            w.slider = std::clamp((px - b.x0) / (b.x1 - b.x0), 0.f, 1.f);
            constexpr float kKnobGrab = 40.f;   // canvas px either side of the 20 px knob: a thumb's grab
            w.knob = std::fabs(px - (b.x0 + b.knob * (b.x1 - b.x0))) <= kKnobGrab;
            w.row_layout = menu_picture::picture().layouts[static_cast<size_t>(best->lay)].ptr;
        }
    }
    if (w.hit == Hit::Entry || page_button_at(panes, sc, px, py, &w)) return w;
    if (sc.kind == Kind::Talk) {   // no grown margins on a choice box: a tap beside it is Outside (B), never a prompt
        w.hit = !window || window->contains(px, py) ? Hit::Nothing : Hit::Outside;
        return w;
    }
    const Guides guides;
    const auto& layouts = menu_picture::picture().layouts;
    const bool inside = in_panel(panes, layouts, guides, sc.kind, px, py);
    // The world has no panel that a margin could take from: the HUD pouch's slots are entries (looked at above) and its layout's
    // frame (190..1730 x 842..1046) covers the prompt list's right half. No grown margin while the closing bag's panes are in
    // the picture: its entries were not looked at, the HUD pouch's slots neither.
    const bool margins = sc.kind == Kind::None || !inside;
    if (margins && !closing_bag && thumb_at(panes, layouts, guides, sc, px, py, &w)) return w;
    if (sc.kind == Kind::None && recall_at(px, py, &w)) return w;
    w.hit = inside ? Hit::Nothing : Hit::Outside;
    return w;
}

bool shows_lr() {
    Screen sc;
    {
        std::lock_guard<std::mutex> lock(g.m);
        sc = g.screen;
    }
    const int age = menu_picture::age_ms();
    if (sc.kind == Kind::None || age < 0 || age > kPictureMaxMs) return false;
    const std::vector<Pane>& panes = menu_picture::picture().panes;
    return std::any_of(panes.begin(), panes.end(), [&sc](const Pane& p) { return page_button(p, sc) != Act::None; });
}

int box_panel_at(float u, float v, float aspect) {
    Screen sc;
    {
        std::lock_guard<std::mutex> lock(g.m);
        sc = g.screen;
    }
    const int age = menu_picture::age_ms();
    if (sc.kind != Kind::Bag || sc.grid_first != layout::kBoxPageSlots || age < 0 || age > kPictureMaxMs || !paged_box(menu_picture::picture().panes, sc.screen))
        return 0;
    float px, py;
    menu_picture::to_canvas(u, v, aspect, &px, &py);
    for (const Pane& p : menu_picture::picture().panes) {
        if (!p.contains(px, py)) continue;
        if (p.lay_id == layout::kLayBoxGrid) return 1;
        if (p.lay_id == layout::kLayBagGrid || p.lay_id == layout::kLayHandyRow) return 2;
    }
    return 0;
}

bool a_on_prompt() {
    const int age = menu_picture::age_ms();
    if (age < 0 || age > kPictureMaxMs) return true;   // no current picture: what is on screen is not known, so no A
    const Guides guides;
    if (guides.full) return true;   // a drawn part's fill was dropped: what it shows is not known
    const menu_picture::Picture& s = menu_picture::picture();
    // A part recorded as A or as the in-hand prompt blocks while fresh, and also while its widget is untracked (not known to be refilled since: an
    // item may still be in hand); only a part its tracked widget refilled without it is known not to be A.
    bool untracked = false;
    for (const Pane& p : s.panes) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, s.layouts) : nullptr;
        if (!gd || (act_of_button(gd->button) != Act::BtnA && gd->action != layout::kActionPutAway)) continue;
        if (!guides.stale(*gd)) return true;
        untracked = untracked || guides.untracked(*gd);
    }
    if (untracked) NXLOG_D(kTag, "touch map: A or the in-hand prompt on a prompt whose widget is no longer tracked: A blocked");
    return untracked;
}

#if NXRT_TESTTOOLS
void set_test_no_handy(bool on) { g.test_no_handy = on; }

void set_test_tables(size_t guides, size_t widgets) {
    std::lock_guard<std::mutex> lock(g.m);
    g.guides_cap = std::clamp<size_t>(guides, 1, kGuides);
    g.widgets_cap = std::clamp<size_t>(widgets, 1, kWidgets);
    for (Guide& gd : g.guides) gd = {};
    for (WidgetPass& w : g.passes) w = {};
    g.full = false;
}
#endif

Scroll list_at(float u, float v, float aspect) {
    Screen sc;
    {
        std::lock_guard<std::mutex> lock(g.m);
        sc = g.screen;
    }
    Scroll s;
    const int age = menu_picture::age_ms();
    if (age < 0 || age > kPictureMaxMs) return s;
    float px, py;
    menu_picture::to_canvas(u, v, aspect, &px, &py);
    const std::vector<Pane>& panes = menu_picture::picture().panes;
    s.screen = sc.kind;
    // the PC's environment details: its comfort lines, a line per d-pad step
    if (sc.kind == Kind::PcTop) {
        for (const Pane& p : panes)
            if (p.lay_id == layout::kLayComfortLine && name_hash(p.name) == layout::kNameFrame && py >= p.y0 - 200.f && py <= p.y1 + 200.f &&
                px >= p.x0 && px <= p.x1) {
                s.ok = s.pulses = true;
                s.pitch = layout::kComfortPitch;
                return s;
            }
        return s;
    }
    if (!sc.list || sc.list_kind == select::List::DexPage || sc.list_count <= 0) return s;
    s.cols = sc.list_cols;
    s.rows = sc.list_rows;
    s.count = sc.list_count;
    // the list's area and pitch from its cells: the cell numbered 0 and the one a row below (numbered cols)
    if (sc.list_kind == select::List::Settings || sc.list_kind == select::List::Challenges || sc.list_kind == select::List::Shop) {   // rows by place
        float x0 = layout::kSettingsLeft, x1 = layout::kSettingsRight, top = layout::kSettingsTop, pitch = layout::kSettingsPitch;
        if (sc.list_kind == select::List::Challenges) {
            x0 = layout::kChallengeLeft; x1 = x0 + 3.f * layout::kChallengeColPitch; top = layout::kChallengeTop; pitch = layout::kChallengePitch;
        } else if (sc.list_kind == select::List::Shop) {
            x0 = layout::kShopLeft; x1 = x0 + 5.f * layout::kShopColPitch; top = layout::kShopTop; pitch = layout::kShopPitch;
        }
        if (px < x0 || px > x1 || py < top || py > top + pitch * (sc.list_rows + 1)) return s;
        s.ok = true;
        s.pitch = pitch;
        return s;
    }
    // the cells of the rows in view: the first one shows the list's first row in view (cell 0 is `shift` rows above it, off the view)
    if (sc.list_first < 0 || sc.list_top < 0) return s;
    const int k0 = sc.list_top * sc.list_cols - sc.list_first;
    float x0 = 1e9f, y0 = 0.f, x1 = -1e9f, c0 = -1.f, c1 = -1.f;
    for (const Pane& p : panes) {
        const int n = cell_of(p, sc.list_kind);
        if (n < 0) continue;
        if (n == k0) { c0 = p.cy(); y0 = p.y0; }
        if (n == k0 + sc.list_cols) c1 = p.cy();
        x0 = std::min(x0, p.x0); x1 = std::max(x1, p.x1);
    }
    if (c0 < 0.f || c1 <= c0 || px < x0 || px > x1 || py < y0 || py > y0 + (c1 - c0) * std::max(1, sc.list_rows)) return s;
    s.ok = true;
    s.pitch = c1 - c0;
    return s;
}

float knob_of(uint64_t row_layout) {
    const int age = menu_picture::age_ms();
    const int lay = age >= 0 && age <= kPictureMaxMs ? lay_index(row_layout) : -1;
    return lay < 0 ? -1.f : bar_of(menu_picture::picture().panes, lay).knob;
}

float bar_at(uint64_t row_layout, float u, float v, float aspect) {
    const int age = menu_picture::age_ms();
    const int lay = age >= 0 && age <= kPictureMaxMs ? lay_index(row_layout) : -1;
    const Bar b = lay < 0 ? Bar{} : bar_of(menu_picture::picture().panes, lay);
    if (b.knob < 0.f) return -1.f;
    float px, py;
    menu_picture::to_canvas(u, v, aspect, &px, &py);
    return std::clamp((px - b.x0) / (b.x1 - b.x0), 0.f, 1.f);
}

bool prompt_drawn(Act a) {
    const int age = menu_picture::age_ms();
    if (age < 0 || age > kPictureMaxMs) return false;
    const Guides guides;
    const menu_picture::Picture& s = menu_picture::picture();
    return std::any_of(s.panes.begin(), s.panes.end(), [&](const Pane& p) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, s.layouts) : nullptr;
        return gd && guides.act(*gd) == a;
    });
}

bool action_drawn(uint16_t action, Act a) {
    const int age = menu_picture::age_ms();
    if (age < 0 || age > kPictureMaxMs) return false;
    const Guides guides;
    const menu_picture::Picture& s = menu_picture::picture();
    return std::any_of(s.panes.begin(), s.panes.end(), [&](const Pane& p) {
        const Guide* gd = name_hash(p.name) == layout::kNameFrame ? guides.of(p, s.layouts) : nullptr;
        return gd && gd->action == action && guides.act(*gd) == a;
    });
}

const char* hit_name(Hit h) {
    switch (h) {
        case Hit::Nothing: return "Nothing";
        case Hit::Entry: return "Entry";
        case Hit::Prompt: return "Prompt";
        case Hit::PageButton: return "PageButton";
        case Hit::Outside: return "Outside";
        case Hit::Unmapped: return "Unmapped";
    }
    return "?";
}

}  // namespace nxrt::games::pkp::touch_map

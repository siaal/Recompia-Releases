// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, "save now and confirm the save was written" (pkp_coop_internal.h). Other co-op parts change save state
// that the game would otherwise write only at its next autosave, and a quit or crash in between loses the change or brings back what
// another record already moved:
//   - a member's take-out of its Ordered Items or Gifts (pkp_coop_takeout.cpp) and its deposit into the story's materials drop
//     (pkp_coop_deposit.cpp): the own store is CMNDAT, the item's bag record is on disk within seconds;
//   - a rebuilding kit placed in the world by a shared purchase (pkp_coop_purchases.cpp): the kit and the purchase mark live in the
//     world and the save, and a session that ended before the next save lost both (modding-docs coop-v2/SHOP-PLACED-ITEMS-RE.md 1(d)).
// Each such change calls owe(); this module then asks the game to save until a save that started after the change has written.
//
// The game, main 2.0.1a:
//   The autosave machine (game state + kStateAutosaveObj) saves on its 600 s timer, and only while the world-dirty byte (main +
//   kWorldDirty) is set; leaving a session does not save. Its step word (game state + kStateAutosave): 0 idle, 1 the snapshot
//   (0x5ae428) and the job queued, 2..4 writing, 5 finishing. Its flags word: bit 0 the autosave is on (off at the title and while
//   loading). The game's own Save and Quit asks it to save now with 0x4577e4(AS, 1, 0); so does ui/pkp_save_now.cpp. On the host or
//   offline the autosave writes the player's file, the island file and the screenshot; a Link Play visitor's writes CMNDAT and the
//   screenshot, never the island (0x5ae78c kind 3). Either way the runtime's commit is what pkp_coop_savecopy.cpp sees as a save point.
// What is done here: the world-dirty byte is set first, so the autosave's step 1 does not stop at "nothing changed" (0x5adc94), then
// 0x4577e4(AS, 1, 0). A change counts as saved only when a save that started after it wrote: its step went past 1 and, back at idle,
// the save manager's last job has result 0 (or none), the test the autosave's own step 2 makes before it reports an error. A save the
// game stops (its gate 0x5ae060 refuses, or nothing to save: step 1 straight to 5) or one whose job failed is asked for again kRetry
// later. A change while a save runs gets a save of its own after it (the save holds the changes made before its last idle frame, a
// lower bound).
// The call is made here, not through ui/pkp_save_now.cpp: that feature can be off ([pkp] save_now), and it posts notices; the game call
// and the two autosave words are the same (pkp_layout.h).
// Journal: "Co-op save now: the game save holds change N" (a written save holds every change up to N), "... ended without writing; it
// is asked again", and "... has allowed no save for S s" every kOwedLog while one is owed.
// A change owed for kSlowAfter is asked for every kSlowRetry instead of every kRetry (a game that allows no save, at the title or in
// a long load, is not asked 60 times a minute; census C-104), and one owed for kTellAfter tells the player once (the message log):
// a quit then would lose it.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include <atomic>
#include <cstdint>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::savenow {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kRetry = 1.0;                // seconds between two asks while a save is still owed
constexpr double kOwedLog = 30.0;             // seconds a save may stay owed before it is logged (again)
constexpr double kSlowAfter = 60.0;           // owed this long: asked every kSlowRetry
constexpr double kSlowRetry = 10.0;
constexpr double kTellAfter = 120.0;          // owed this long: the player is told once

struct State {
    std::atomic<uint32_t> owed{0};    // changes that want a written save (owe())
    uint32_t saved = 0;               // the changes a written save holds
    uint32_t idle_owed = 0;           // owed, at the last frame the autosave was idle (a save that starts after it holds at least these)
    uint32_t snap = 0;                // the running save's idle_owed
    bool watching = false;            // an autosave runs: is it written?
    bool wrote = false;               // it went past step 1 (the snapshot taken, the job queued)
    bool judged = false;              // its job's result was read at its step 5 (the job is done there)
    bool ok = false;                  // that result: written
    double next_ask = 0;
    double owed_since = -1.0;
    double owed_logged = 0;
    bool slow = false;                // asked every kSlowRetry now
    bool told = false;                // the player was told this owed change waits
};
State& st() {
    static State s;
    return s;
}

// The save manager's last job wrote (the autosave's own test in its step 2: no job, or result 0).
bool job_written() {
    const uint64_t mgr = guest::rd<uint64_t>(base() + layout::kSaveManager);
    if (!guest::ok(mgr, layout::kSaveMgrJob + 8)) return false;
    const uint64_t job = guest::rd<uint64_t>(mgr + layout::kSaveMgrJob);
    if (!job) return true;
    return guest::ok(job, layout::kSaveJobResult + 4) && guest::rd<uint32_t>(job + layout::kSaveJobResult) == 0;
}

}  // namespace

uint32_t owe() { return st().owed.fetch_add(1, std::memory_order_relaxed) + 1; }

void tick(::Ctx* c) {
    State& s = st();
    const uint32_t owed = s.owed.load(std::memory_order_relaxed);
    if (s.saved == owed && !s.watching) return;
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!guest::ok(game, layout::kStateAutosaveFlags + 4)) return;
    const uint32_t step = guest::rd<uint32_t>(game + layout::kStateAutosave);
    const uint32_t flags = guest::rd<uint32_t>(game + layout::kStateAutosaveFlags);
    const double now = qpc::seconds();
    if (s.watching) {
        s.wrote |= step >= 2 && step <= 4;
        if (step == 5 && s.wrote && !s.judged) {   // the job is done at step 5: its result is read before anything else replaces it
            s.judged = true;
            s.ok = job_written();
        }
        if (step != 0) return;
        s.watching = false;
        if (s.wrote && (s.judged ? s.ok : job_written())) {
            if (s.snap > s.saved) {
                s.saved = s.snap;
                NXLOG_I(kTag, "Co-op save now: the game save holds change %u%s", s.saved,
                        s.saved == owed ? "" : "; a later change is saved next");
            }
        } else {
            s.next_ask = now + kRetry;   // the game stopped it (its gate, nothing to save, or the write failed): asked again
            NXLOG_W(kTag, "Co-op save now: the game's autosave ended without writing; it is asked again");
        }
    } else if (step != 0) {   // a save started (ours or the game's): it holds the changes made before its last idle frame
        s.watching = true;
        s.wrote = step >= 2 && step <= 4;
        s.judged = s.ok = false;
        s.snap = s.idle_owed;
        return;
    }
    s.idle_owed = owed;
    if (s.saved == owed) {
        if (s.slow || s.told)
            NXLOG_I(kTag, "Co-op save now: saved after %.0f s owed%s", now - s.owed_since, s.told ? " (the player was told it waited)" : "");
        s.owed_since = -1.0;
        s.slow = s.told = false;
        return;
    }
    if (s.owed_since < 0) s.owed_since = s.owed_logged = now;
    if (now - s.owed_logged >= kOwedLog) {
        s.owed_logged = now;
        NXLOG_W(kTag, "Co-op save now: the game has allowed no save for %.0f s; change %u is not on disk yet", now - s.owed_since,
                owed);
    }
    if (!s.slow && now - s.owed_since >= kSlowAfter) {
        s.slow = true;
        NXLOG_W(kTag, "Co-op save now: change %u owed for %.0f s; asked every %.0f s from now", owed, now - s.owed_since, kSlowRetry);
    }
    if (!s.told && now - s.owed_since >= kTellAfter) {
        s.told = true;
        notice::post(strings::get(base(), strings::Str::CoopSaveOwed));
        NXLOG_W(kTag, "Co-op save now: change %u owed for %.0f s; the player is told (autosave %s, step %u)", owed, now - s.owed_since,
                flags & 1 ? "on" : "off", step);
    }
    if (now < s.next_ask || !(flags & 1)) return;   // the autosave is off (title, loading): it is asked once it is on
    s.next_ask = now + (s.slow ? kSlowRetry : kRetry);
    guest::wr<uint8_t>(base() + layout::kWorldDirty, 1);
    guest::call(c, base() + layout::kAutosaveNow, game + layout::kStateAutosaveObj, 1, 0);
}

void reset() {
    State& s = st();
    s.owed.store(0, std::memory_order_relaxed);
    s.saved = s.idle_owed = s.snap = 0;
    s.watching = s.wrote = s.judged = s.ok = false;
    s.next_ask = 0;
    s.owed_since = -1.0;
    s.owed_logged = 0;
    s.slow = s.told = false;
}

}  // namespace nxrt::games::pkp::coop::savenow

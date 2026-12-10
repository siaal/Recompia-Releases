// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's lift of a picture an ended event chain left faded out (pkp_coop_fadeout.h).
#include "core/pkp_coop_fadeout.h"

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_mut.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <array>
#include <cstdint>
#include <cstdio>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::fadeout {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kGrace = 6.0;        // the game's own followers lift it within 2.5 s in every tester log (a stage load, the next event)
constexpr double kMaxHold = 30.0;     // past this the lift happens even with a talk or a running fade named (a stuck one never ends)
constexpr double kWaitEvery = 10.0;   // past the grace, one "still waiting" line this often while a condition holds the lift back
constexpr uint8_t kSlot = 0;          // this process's own screen (slot 1 is the split screen's second player)
constexpr double kGenericMax = 20.0;  // the generic watch: a picture faded this long with nothing running is lifted
constexpr uint32_t kGenericLifts = 3; // ... at most this often per slot and session (a layer that reads faded and does not come back)
constexpr uint8_t kSlots = 2;

struct State {
    uint16_t last_event = 0;   // the event slot 0 played at the last frame (0: none)
    int run_flags = -1;        // runner +0x2006 and FM+0x327f19 as last read while that event ran (-1: not readable)
    int fade_hold = -1;
    uint16_t ended = 0;        // the event of the chain end that left the picture out, while armed
    double at = 0.0;           // when it was armed
    double said = 0.0;         // the last "still waiting" line
    bool armed = false;
    uint32_t lifts = 0;        // this session's lifts (each logged)
    double out_since[kSlots] = {};      // the generic watch: since when slot's picture stands faded with nothing running (0: not)
    double out_said[kSlots] = {};
    uint32_t generic[kSlots] = {};      // its lifts, this session
    double room_since[kSlots] = {};     // the room watch: since when slot's room sequence stands in room_state with the picture out (0: not)
    int64_t room_state[kSlots] = {};
    bool room_lifted[kSlots] = {};      // lifted in this state already (once per state; a new state may lift again)
};
State& st() {
    static State s;
    return s;
}

uint64_t runner0() {
    const uint64_t list = base() + layout::kEventRunners;
    return guest::ok(list, 8) ? guest::rd<uint64_t>(list) : 0;
}

// 0xaa01c8 and 0xa9ff4c read the same fader object (the layer's entry of *(*(main+0x3483fb8)+0x18)) that the fade-out 0xa9fcc4 and the
// fade-in 0xa9fa34 drive, so the script's own fade-out (command 0x1b, layer 0) shows in them.
bool faded_out(::Ctx* c, uint8_t slot = kSlot) { return guest::call(c, base() + layout::kFadeIsOut, slot) & 1; }
bool fade_running(::Ctx* c, uint8_t slot = kSlot) { return guest::call(c, base() + layout::kFadeBusy, slot) & 1; }

bool runner_busy(uint8_t slot) {
    const uint64_t list = runner0();
    const uint64_t run = list + slot * layout::kRunnerSize;
    if (!list || !guest::ok(run, layout::kRunnerNow + 4)) return false;
    const uint32_t now = guest::rd<uint32_t>(run + layout::kRunnerNow);
    return now >= 1 && now <= 5;
}

bool any_runner_busy() {
    for (uint8_t slot = 0; slot < kSlots; ++slot)
        if (runner_busy(slot)) return true;
    return false;
}

// The slot hold table's row as the log shows it ("flag/kind" x6) and how many entries are the script kind (-1: not readable).
int hold_entries(uint8_t slot, char* out, size_t n, int* top) {
    const uint64_t table = guest::deref(base() + layout::kSlotHolds);
    const uint64_t row = table + slot * layout::kSlotHoldRow;
    *top = -1;
    if (!table || !guest::ok(row, layout::kSlotHoldTop + 1)) {
        std::snprintf(out, n, "unreadable");
        return -1;
    }
    int scripts = 0;
    size_t used = 0;
    out[0] = 0;
    for (uint32_t i = 0; i < layout::kSlotHoldCount && used < n; ++i) {
        const unsigned flag = guest::rd<uint8_t>(row + layout::kSlotHoldFlag + 8 * i);
        const uint32_t kind = guest::rd<uint32_t>(row + layout::kSlotHoldKind + 8 * i);
        used += std::snprintf(out + used, n - used, "%s%u/%u", i ? " " : "", flag, kind);
        if (kind == layout::kSlotHoldScript) ++scripts;
    }
    *top = guest::rd<uint8_t>(row + layout::kSlotHoldTop);
    return scripts;
}

// The slot's character (PM + kManagerPlayer + 8 slot), 0 if none.
uint64_t slot_character(uint8_t slot) {
    const uint64_t pm = guest::deref(base() + layout::kPlayerManager);
    return pm ? guest::deref(pm + layout::kManagerPlayer + 8 * slot) : 0;
}

int run_flags() {
    const uint64_t run = runner0();
    return run && guest::ok(run + layout::kRunnerFlags, 2) ? guest::rd<uint16_t>(run + layout::kRunnerFlags) : -1;
}
int fade_hold() {
    const uint64_t fm_at = base() + layout::kFieldMgr;
    const uint64_t fm = guest::ok(fm_at, 8) ? guest::rd<uint64_t>(fm_at) : 0;
    return fm && guest::ok(fm + layout::kFieldFadeHold, 1) ? guest::rd<uint8_t>(fm + layout::kFieldFadeHold) : -1;
}
int time_zone_phase() {
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return root && guest::ok(root + layout::kTimeZonePhase, 1) ? guest::rd<uint8_t>(root + layout::kTimeZonePhase) : -1;
}

void check_holds(::Ctx* c, uint8_t slot, bool release, const char* why);

// The cleanup 0x47f360's tail gates: runner +0x2006 and FM+0x327f19 as last read while the event ran (the cleanup reads them at its
// end, state 7) and again now, the rest now. -1: not readable.
void log_gates(::Ctx* c, uint16_t event) {
    const State& s = st();
    const uint64_t mg_at = base() + layout::kMinigame;
    const uint64_t mg = guest::ok(mg_at, 8) ? guest::rd<uint64_t>(mg_at) : 0;
    const int halves = mg ? static_cast<int>(guest::call(c, base() + layout::kMinigameHalves, mg) & 0xff) : -1;
    const int mode = mg && guest::ok(mg + layout::kMinigameMode, 1) ? guest::rd<uint8_t>(mg + layout::kMinigameMode) : -1;
    uint32_t phase = 0, kind = 0;
    const bool request = contents::stage_request(&phase, &kind);
    NXLOG_I(kTag,
            "Co-op fade: event %u ended with the picture faded out on slot 0 (0xaa01c8(0) 1); the cleanup 0x47f360's fade-in gates: "
            "runner +0x2006 0x%x in the event, 0x%x now (bit 1 must be clear), FM+0x327f19 %d in the event, %d now (must be 0), "
            "stage-change request %s (phase %d kind %u), 0xd7818(minigame) %d and minigame +0x510 %d (both must be >= 2); fade "
            "running %d, time-zone phase %d, talking %d, trip window %d; lifted in %.0f s unless the game brings it back",
            event, static_cast<unsigned>(s.run_flags), static_cast<unsigned>(run_flags()), s.fade_hold, fade_hold(),
            request ? "pending" : "none", static_cast<int>(phase), kind, halves, mode, fade_running(c) ? 1 : 0, time_zone_phase(),
            talk::talking() ? 1 : 0, entry::in_trip() ? 1 : 0, kGrace);
    check_holds(c, kSlot, false, "chain end armed");
}

// What the cleanup 0x47f360 also frees for the slot, next to its fade-in: the script holds of the slot hold table (kind 6, 0xca1e8), the
// character's event bit (+0x2426 bit 3) and the runner's object (+0x1f50). With `release` off only the state is logged (at the arm).
// Only the table's script holds are cleared (the one step that is the cleanup's own call and needs no object); the bit and the object
// are logged as "would release" (their other writers are not known). Nothing is touched while the slot's runner runs an event.
void check_holds(::Ctx* c, uint8_t slot, bool release, const char* why) {
    char before[96], after[96];
    int top_before = -1, top_after = -1;
    const int held = hold_entries(slot, before, sizeof before, &top_before);
    const uint64_t ch = slot_character(slot);
    const int state = ch && guest::ok(ch + layout::kCharState, 1) ? guest::rd<uint8_t>(ch + layout::kCharState) : -1;
    unsigned locks[3] = {};
    const bool locks_ok = ch && guest::ok(ch + layout::kInputLockBytes, 3);
    for (int i = 0; i < 3 && locks_ok; ++i) locks[i] = guest::rd<uint8_t>(ch + layout::kInputLockBytes + i);
    const uint64_t list = runner0();
    const uint64_t run = list + slot * layout::kRunnerSize;
    const bool run_ok = list && guest::ok(run, layout::kRunnerObject + 8);
    const uint64_t object = run_ok ? guest::rd<uint64_t>(run + layout::kRunnerObject) : 0;
    const bool busy = runner_busy(slot);
    NXLOG_I(kTag,
            "Co-op fade: slot %u holds (%s): script holds %d [flag/kind x%u: %s] top %d; character 0x%llx +0x2426 0x%x (event bit 3 %s); "
            "input lock bytes +0xa9ea %s%02x %02x %02x; runner +0x1f50 object 0x%llx; the slot's runner %s",
            slot, why, held, layout::kSlotHoldCount, before, top_before, static_cast<unsigned long long>(ch), static_cast<unsigned>(state),
            state < 0 ? "?" : (state & layout::kCharEventBit ? "SET" : "clear"), locks_ok ? "" : "(unreadable) ", locks[0], locks[1], locks[2],
            static_cast<unsigned long long>(object), busy ? "runs an event" : "idle");
    if (!release) return;
    if (busy) {
        NXLOG_W(kTag, "Co-op fade: slot %u: holds not released: its runner runs an event (the event's own end releases them)", slot);
        return;
    }
    if (held > 0) {
        guest::call_nf<1, 1>(c, base() + layout::kSlotHoldRelease, {slot}, {-1.0f});
        const int left = hold_entries(slot, after, sizeof after, &top_after);
        NXLOG_W(kTag, "Co-op fade: slot %u: released %d script hold(s) as the cleanup does (0xca1e8(%u, -1.0)); before [%s] top %d, after [%s] top %d, %d left",
                slot, held, slot, before, top_before, after, top_after, left);
    } else if (held == 0) {
        NXLOG_I(kTag, "Co-op fade: slot %u: no script hold is set in the slot hold table: nothing to release (the lock, if any, is not this one)", slot);
    } else {
        NXLOG_W(kTag, "Co-op fade: slot %u: the slot hold table is not readable: script holds not released", slot);
    }
    if (state >= 0 && (state & layout::kCharEventBit))
        NXLOG_W(kTag, "Co-op fade: slot %u: would release the character's event bit (+0x2426 bit 3 set, 0x%x; the cleanup clears it, nothing here verifies who set it)",
                slot, static_cast<unsigned>(state));
    if (object)
        NXLOG_W(kTag, "Co-op fade: slot %u: would release the runner's object 0x%llx (+0x1f50; the cleanup calls its vt+0x50 and clears the player manager's reference)",
                slot, static_cast<unsigned long long>(object));
    if (locks[0] | locks[1] | locks[2])
        NXLOG_W(kTag, "Co-op fade: slot %u: input lock bytes are set (%02x %02x %02x): the cleanup does not touch them, not released here", slot, locks[0], locks[1], locks[2]);
}

void disarm(const char* why) {
    State& s = st();
    NXLOG_I(kTag, "Co-op fade: the picture after event %u is the game's again: %s after %.1f s", s.ended, why, qpc::seconds() - s.at);
    s.armed = false;
}

// A picture faded out on slot 0 or 1 for kGenericMax seconds with no event running, no stage-change request, no trip window, no talk
// and no fade running is lifted whatever left it there (no chain end needs to have been seen here).
void watch_generic(::Ctx* c) {
    State& s = st();
    const double now = qpc::seconds();
    uint32_t phase = 0, kind = 0;
    for (uint8_t slot = 0; slot < kSlots; ++slot) {
        const char* why = nullptr;
        if (!faded_out(c, slot)) why = "the picture is in";
        else if (any_runner_busy()) why = "an event runs";
        else if (contents::stage_request(&phase, &kind)) why = "a stage-change request is pending";
        else if (entry::in_trip()) why = "the trip window is open";
        else if (talk::talking()) why = "a talk is on";
        else if (fade_running(c, slot)) why = "a fade runs";
        if (why) {
            if (s.out_since[slot] > 0)
                NXLOG_I(kTag, "Co-op fade: slot %u: generic watch stood down after %.1f s faded: %s", slot, now - s.out_since[slot], why);
            s.out_since[slot] = s.out_said[slot] = 0;
            continue;
        }
        if (!s.out_since[slot]) {
            s.out_since[slot] = s.out_said[slot] = now;
            NXLOG_I(kTag, "Co-op fade: slot %u: picture faded out, no event, load, trip window, talk or fade running: lifted in %.0f s unless the game brings it back (lifts so far %u/%u)",
                    slot, kGenericMax, s.generic[slot], kGenericLifts);
            continue;
        }
        const double waited = now - s.out_since[slot];
        if (waited < kGenericMax) {
            if (now - s.out_said[slot] >= 5.0) {
                s.out_said[slot] = now;
                NXLOG_I(kTag, "Co-op fade: slot %u: picture still faded out after %.0f s of %.0f s", slot, waited, kGenericMax);
            }
            continue;
        }
        if (s.generic[slot] >= kGenericLifts) {
            if (now - s.out_said[slot] >= 30.0) {
                s.out_said[slot] = now;
                NXLOG_W(kTag, "Co-op fade: slot %u: picture faded out %.0f s; the generic lift cap (%u) is used up: not lifted again", slot, waited, kGenericLifts);
            }
            continue;
        }
        ++s.generic[slot];
        ++s.lifts;
        s.out_since[slot] = 0;
        guest::call_nf<5, 1>(c, base() + layout::kFadeIn, {slot, 0, 0, 0, 0}, {1.0f});
        NXLOG_W(kTag, "Co-op fade: slot %u: picture stayed faded out %.1f s with no event, load, trip window or talk: faded in (0xa9fa34 1.0 s); generic lift %u/%u, lift %u this session (fade still out after the call: %d)",
                slot, waited, s.generic[slot], kGenericLifts, s.lifts, faded_out(c, slot) ? 1 : 0);
        check_holds(c, slot, true, "generic lift");
    }
}

// The room watch (#1220): the door's passage 0x7adc60 blacks the picture and leaves the reopen to the slot's room sequence
// (layout::kRoomSeq). A sequence that stands kGrace seconds in one entering / leaving state with the picture out gets the fade-in
// (once per state); the sequence itself is not touched, so it still finishes (and fades in) on its own if it moves on later.
void watch_rooms(::Ctx* c) {
    State& s = st();
    const double now = qpc::seconds();
    const uint64_t mgr = guest::deref(base() + layout::kRoomMgr);
    for (uint8_t slot = 0; slot < kSlots; ++slot) {
        const uint64_t seq = mgr ? mgr + layout::kRoomSeq + slot * layout::kRoomSeqSize : 0;
        const bool ok = seq && guest::ok(seq, layout::kRoomSeqTimer + 4);
        const uint32_t raw = ok ? guest::rd<uint32_t>(seq + layout::kRoomSeqState) : layout::kRoomSeqIdle;
        const int64_t state = static_cast<int32_t>(raw);
        const char* why = nullptr;
        if (raw >= layout::kRoomSeqIdle) why = "the room sequence is idle";
        else if (!faded_out(c, slot)) why = "the picture is in";
        if (why || state != s.room_state[slot]) {
            if (s.room_since[slot] > 0)
                NXLOG_I(kTag, "Co-op fade: slot %u: room watch stood down after %.1f s in sequence state %lld: %s", slot,
                        now - s.room_since[slot], static_cast<long long>(s.room_state[slot]), why ? why : "the sequence moved on");
            s.room_since[slot] = 0;
            s.room_lifted[slot] = false;
            s.room_state[slot] = state;
            if (why) continue;
        }
        const int32_t answer = static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqAnswer));
        const uint32_t room = guest::rd<uint32_t>(seq + layout::kRoomSeqKey);
        if (!s.room_since[slot]) {
            s.room_since[slot] = now;
            NXLOG_I(kTag, "Co-op fade: slot %u: picture faded out in room sequence state %lld (%s, room 0x%x, host answer %d): faded in after "
                    "%.0f s in this state unless it moves on", slot, static_cast<long long>(state), state < 10 ? "entering" : "leaving", room,
                    answer, kGrace);
            continue;
        }
        const double waited = now - s.room_since[slot];
        if (waited < kGrace || s.room_lifted[slot]) continue;
        s.room_lifted[slot] = true;
        ++s.lifts;
        guest::call_nf<5, 1>(c, base() + layout::kFadeIn, {slot, 0, 0, 0, 0}, {1.0f});
        NXLOG_W(kTag, "Co-op fade: slot %u: picture stayed faded out %.1f s with the room sequence in state %lld (%s, room 0x%x); waited for "
                "it to move on%s (host answer %d, game timer %.2f s); faded in (0xa9fa34 1.0 s), the sequence left as it is; lift %u this "
                "session (fade still out after the call: %d)",
                slot, waited, static_cast<long long>(state), state < 10 ? "entering" : "leaving", room,
                answer == -1 ? ", the host's AccessRoom answer never came" : "", answer,
                static_cast<double>(guest::rd<float>(seq + layout::kRoomSeqTimer)), s.lifts, faded_out(c, slot) ? 1 : 0);
        check_holds(c, slot, false, "room lift");
    }
}

}  // namespace

void tick(::Ctx* c, bool) {
    State& s = st();
    if (!c || !link::in_session() || !story::world_started()) {   // the count is the session's
        const uint32_t lifts = link::in_session() ? s.lifts : 0;
        s = State{};
        s.lifts = lifts;
        return;
    }
    watch_generic(c);
    watch_rooms(c);
    const uint16_t now_event = contents::current_event(c);
    const uint16_t was = s.last_event;
    s.last_event = now_event;
    if (now_event) {
        if (s.armed) disarm("an event started");
        s.run_flags = run_flags();
        s.fade_hold = fade_hold();
        return;
    }
    if (was && !s.armed && faded_out(c)) {   // slot 0's chain just ended and left the picture out
        s.armed = true;
        s.ended = was;
        s.at = s.said = qpc::seconds();
        log_gates(c, was);
        return;
    }
    if (!s.armed) return;
    uint32_t phase = 0, kind = 0;
    if (!faded_out(c)) return disarm("the picture came back");
    if (contents::stage_request(&phase, &kind)) return disarm("a stage-change request (its load fades in)");
    if (entry::in_trip()) return disarm("the trip window (an area load)");
    if (time_zone_phase() == 1) return disarm("a time-zone change the clock tick fades in");
    const double now = qpc::seconds(), waited = now - s.at;
    if (waited < kGrace) return;
    const bool talks = talk::talking(), fading = fade_running(c);
    const bool forced = (talks || fading) && waited >= kMaxHold;
    if ((talks || fading) && !forced) {
        if (now - s.said >= kWaitEvery) {
            s.said = now;
            NXLOG_I(kTag, "Co-op fade: the picture after event %u is still faded out after %.0f s; the lift waits on: %s%s", s.ended,
                    waited, talks ? "a talk " : "", fading ? "a running fade" : "");
        }
        return;
    }
    if (COOP_MUT_IF("fade_lift")) return;
    s.armed = false;
    ++s.lifts;
    guest::call_nf<5, 1>(c, base() + layout::kFadeIn, {kSlot, 0, 0, 0, 0}, {1.0f});
    NXLOG_W(kTag,
            "Co-op fade: the picture stayed faded out %.1f s after event %u ended with nothing to bring it back (the cleanup's fade-in "
            "did not run%s); faded in on slot 0 as the cleanup does (0xa9fa34 1.0 s); lift %u this session",
            waited, s.ended, forced ? ", forced past a named talk or running fade" : "", s.lifts);
    check_holds(c, kSlot, true, "chain-end lift");
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::fadeout

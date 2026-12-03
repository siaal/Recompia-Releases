// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the co-op session, opened by role (pkp_coop_internal.h). No menu: the host role opens a Link Play session, the visit
// role searches and joins it, by the same calls the multiplayer screen makes, as soon as the player is in the world. The PC's Link Play
// entry is locked early in the story; these calls do not look at that lock, so a group can start in the first cave.
//
// The game's session manager SM = *(*(main+0x3561780) + 0x11f0) exists from boot. u32 SM+0 is its state (0 idle, else the step of the
// request it works on); every request below refuses (returns 0) unless SM is idle, and returns 1 when it took the request.
//   0xe7d644(SM)       open a session with the code at SM+4 (empty: no code). SM saves the game first, then hosts; GM+0x90 bit 1 (host)
//                      is set when it is up, about 5 to 7 s later
//   0xe7d8d0(SM, 0)    a fresh search. Done when SM is idle again with SM+0x1a7c bit 4 set; u32 SM+0x1358 is the number of results.
//                      A search before the host is up finds nothing and leaves SM idle
//   0xe7ffc8(index)    join result `index`; GM+0x90 bit 2 (visitor) is set once the host's world has loaded, 10 to 20 s later
// A request is made only while the player can walk: play mode's in_game, the event bus not busy and the autosave idle. The game state
// GM = layout::kGameState, its session bits at layout::kStateSession.
//
// A joining member arrives at the host world's PC, wherever the host is (in a new game the host is in the first cave, which cannot be
// reached from there). Once the member can walk again after the load (play mode's in_game comes back about 13 s after the visitor bit,
// after the game's own last placing), the game's player warp 0x275760(character, vec4* pos, 0, 1, 1, 1, 0, 0, [sp] u8 0) puts it on the
// host's spot, and the game moves the two a little apart. The host's character is the player character whose member index (+0x5a38)
// is the session's host index (NM+0xb3380): with three or more players the manager's second slot (+0x38) may be another member's
// (census C-91). The only other character is taken as it is; with several and none of the host's index, the second slot after
// kHostMissWait, with a warning listing every index. A second later it looks again and warps once more while still far from the host (at most kPlaceTries warps).
//
// A visitor's search that finds nothing (the host not up yet) is made again every kSearchWait, not on the growing backoff: a search costs
// nothing, and a visitor started before the host would otherwise wait up to kMaxWait after the host is up.
// Searches that keep finding nothing leave the visitor playing in its own world with no curtain (the curtain needs a found session), so
// from kNoHostAfter a notice says the host was not found, again every kNoHostEvery, with a log line naming the usual causes (#1132: a
// friend on another build or mods is hidden from the scan, an own relay the friend cannot reach gives no room list). Found: it goes.
// The curtain (pkp_coop_curtain.cpp) covers a visitor's travel: from the join request until it can walk in the host's world (at most
// kArrivalCover after the session is up: a dialog of the game's may wait for A there, so a hint says so from kHintAfter), and again
// around the warp, which waits for the cover to be opaque (at most kWarpWait). When the session ends it covers the trip home until the
// player's world has loaded and the player is back in play (at most kLeaveCover; the game's own error popup when the host quits waits
// for A under it, so the hint shows at once).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_strings.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "nxrt/log.h"
#include "nxrt/notices.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::session {

namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kSessionOwner = 0x3561780, kOwnerSession = 0x11f0;   // main: -> the owner of SM; owner + 0x11f0 -> SM
constexpr uint64_t kOpen = 0xe7d644, kSearch = 0xe7d8d0, kJoin = 0xe7ffc8;
constexpr uint64_t kSmState = 0x0, kSmCode = 0x4, kSmResults = 0x1358, kSmFlags = 0x1a7c, kSmSize = 0x1a80;
constexpr uint32_t kSmSearched = 1u << 4;

constexpr double kFirstWait = 3.0, kMaxWait = 30.0;      // backoff between tries
constexpr double kSearchWait = 2.0;                      // between a visitor's searches that found nothing
constexpr double kNoHostAfter = 20.0, kNoHostEvery = 60.0, kNoHostShown = 12.0;   // the no-host notice: first, repeat, on screen
constexpr const char* kNoHostNotice = "coop.session";
constexpr double kArrivalCover = 16.0, kHintAfter = 6.0, kWarpWait = 1.0, kWarpHold = 0.6, kLeaveCover = 6.0;
constexpr double kOpenTimeout = 30.0, kSearchTimeout = 15.0, kJoinTimeout = 30.0;

// area_settled: the stage must have held this long before it counts as loaded without play mode's in_game (unverified: a rig run
// should show the longest load that still leaves the stage-change record idle)
constexpr double kAreaStable = 10.0;
constexpr double kBlockedAfter = 20.0;   // a due try that waits this long for the player to walk is logged
constexpr refuse::Reason kWalkBlocked{"session.walk_blocked", journal::Area::Session, 30.0};
constexpr refuse::Reason kFallback{"session.settled_fallback", journal::Area::Session, 60.0};

constexpr uint64_t kWarp = 0x275760;
constexpr uint64_t kSecondSlot = layout::kManagerPlayer + 8;   // the player manager's second character: the fallback
constexpr double kHostMissWait = 2.0;   // several other characters, none with the host's index, this long: the second slot
constexpr unsigned kPlaceTries = 3;
constexpr double kPlaceCheck = 1.0;
constexpr float kNearHost = 300.0f;   // world units; the game puts the two about 60 apart after a warp

enum class Step { Wait, Opening, Searching, Joining, Up };
enum class Place { Loading, Ready, Check, Done };

struct State {
    Step step = Step::Wait;
    double next_try = 0.0, started = 0.0, backoff = kFirstWait;
    unsigned tries = 0;
    // A joining member's placement next to the host.
    Place place = Place::Loading;
    bool loaded = false;   // in_game went away during the join (the host's world loads)
    double check_at = 0.0, up_at = 0.0, ready_at = 0.0;
    unsigned warps = 0;
    bool host_missed = false;   // no character has the host's index: logged once per join
    double missed_at = 0.0;     // ... since (0: not missed)
    // The trip home after the session ended (visit role): covered until the player is back in play.
    bool leaving = false, left_world = false;
    bool visited = false;   // link::visiting() while the session was up: its end covers the trip home (the bits are gone by then)
    double left_at = 0.0;
    // The stage the player is in and since when (area_settled).
    int stage = -1;
    double stage_since = 0.0;
    int fallback_stage = -1;   // the stage whose settling by the stability fallback (not play mode) was logged
    double blocked_since = 0.0;   // the next try is due and the session manager idle, but the player cannot walk: since when (0: not)
    // A visitor's searches that found no session, since the last one that did (no_host).
    double unfound_since = 0.0, no_host_said = 0.0;   // 0: none / not said yet
    unsigned unfound = 0;
};
State& st() {
    static State s;
    return s;
}

const char* role_name() { return role() == CoopRole::Host ? "host" : "visit"; }

uint64_t manager() {
    const uint64_t owner = guest::rd<uint64_t>(base() + kSessionOwner);
    if (!guest::ok(owner, kOwnerSession + 8)) return 0;
    const uint64_t sm = guest::rd<uint64_t>(owner + kOwnerSession);
    return guest::ok(sm, kSmSize) ? sm : 0;
}

void retry_later(State& s, double now, const char* why, bool backoff = true) {
    if (s.step == Step::Joining) curtain::lift();
    s.step = Step::Wait;
    const double wait = backoff ? s.backoff : kSearchWait;
    s.next_try = now + wait;
    NXLOG_I(kTag, "Co-op session (%s): %s; trying again in %.0f s", role_name(), why, wait);
    if (backoff) s.backoff = std::min(s.backoff * 2.0, kMaxWait);
}

void start(::Ctx* c, State& s, uint64_t sm, double now) {
    ++s.tries;
    if (role() == CoopRole::Host) {
        guest::wr<uint8_t>(sm + kSmCode, 0);   // no code: the private relay room keeps other groups out
        if (!(guest::call(c, base() + kOpen, sm) & 1)) return retry_later(s, now, "the session manager refused to open a session");
        s.step = Step::Opening;
        NXLOG_I(kTag, "Co-op session (host): opening the session (try %u)", s.tries);
    } else {
        if (!(guest::call(c, base() + kSearch, sm, 0) & 1)) return retry_later(s, now, "the session manager refused to search");
        s.step = Step::Searching;
        NXLOG_I(kTag, "Co-op session (visit): searching for the host's session (try %u)", s.tries);
    }
    s.started = now;
}

// A visitor's search that found no session (or did not finish): from kNoHostAfter the notice and a summary line, every kNoHostEvery.
void no_host(State& s, double now) {
    if (s.unfound++ == 0) s.unfound_since = now;
    const double waited = now - s.unfound_since;
    if (waited < kNoHostAfter || (s.no_host_said != 0.0 && now - s.no_host_said < kNoHostEvery)) return;
    s.no_host_said = now;
    notices::post(kNoHostNotice, strings::get(base(), strings::Str::CoopNoHostYet), kNoHostShown);
    NXLOG_W(kTag,
            "Co-op session (visit): no host found in %.0f s (%u searches; this game is in its own world). Usual causes: the host's game is "
            "not running or not in its world yet, the host is on another Recompia build or other gameplay mods (hidden from the scan: see "
            "the 'coop: mp:' and 'coop: compat:' lines), or this PC cannot reach the group's relay (an own relay on the creator's PC needs "
            "the same network or VPN, or an open port)",
            waited, s.unfound);
}

// A visitor's search found a session: the no-host notice goes, and how long it took is logged once it was said.
void host_found(State& s, double now) {
    if (s.no_host_said != 0.0) {
        notices::post(kNoHostNotice, "", 0.0);
        NXLOG_I(kTag, "Co-op session (visit): found the host after %.0f s (%u searches with none)", now - s.unfound_since, s.unfound);
    }
    s.unfound = 0;
    s.unfound_since = s.no_host_said = 0.0;
}

// A finished search: joins the first result (the relay room holds only this group's session), or searches again later.
void searched(::Ctx* c, State& s, uint64_t sm, double now) {
    const uint32_t results = guest::rd<uint32_t>(sm + kSmResults);
    const bool found = (guest::rd<uint32_t>(sm + kSmFlags) & kSmSearched) && results != 0;
    drop::on_search(found);   // a member that lost its session and finds none closes (pkp_coop_drop.cpp)
    if (!found) {
        no_host(s, now);
        return retry_later(s, now, "no session found yet", false);
    }
    host_found(s, now);
    if (!(guest::call(c, base() + kJoin, 0) & 1)) return retry_later(s, now, "the session manager refused to join");
    s.step = Step::Joining;
    s.started = now;
    curtain::cover(strings::get(base(), strings::Str::CoopJoining));
    NXLOG_I(kTag, "Co-op session (visit): joining the host's session (%u found)", results);
}

uint64_t placed_or_0(uint64_t ch) { return ch && guest::ok(ch, layout::kPosition + 16) ? ch : 0; }

// The session host's character: the one whose member index is NM's host index; the only other one; or, several with none of the
// host's index for kHostMissWait, the second slot (0: none yet).
uint64_t host_player(State& s, double now) {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    const uint8_t host = guest::ok(nm, layout::kNetHostIndex + 1) ? guest::rd<uint8_t>(nm + layout::kNetHostIndex) : 0xff;
    const uint64_t me = local_player();
    uint64_t chars[kPlayerCharacters];
    const size_t n = player_characters(chars);
    uint64_t other = 0;
    size_t others = 0;
    for (size_t i = 0; i < n; ++i) {
        if (chars[i] == me) continue;
        uint8_t index = 0xff;
        guest::read(chars[i] + layout::kPlayerMemberIndex, index);
        if (index == host) return placed_or_0(chars[i]);
        other = chars[i];
        ++others;
    }
    if (others <= 1) return placed_or_0(other);
    if (s.missed_at == 0.0) s.missed_at = now;
    if (now - s.missed_at < kHostMissWait) return 0;
    if (!s.host_missed) {
        s.host_missed = true;
        std::string seen;
        for (size_t i = 0; i < n; ++i) {
            uint8_t index = 0xff;
            guest::read(chars[i] + layout::kPlayerMemberIndex, index);
            seen += journal::fmt("%s%u%s", seen.empty() ? "" : " ", index, chars[i] == me ? " (this player)" : "");
        }
        NXLOG_W(kTag, "Co-op session (visit): no character has the host's index %u (indices: %s); the second slot is taken", host,
                seen.c_str());
    }
    const uint64_t players = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    return guest::ok(players, kSecondSlot + 8) ? placed_or_0(guest::rd<uint64_t>(players + kSecondSlot)) : 0;
}

bool placed(const float* p) { return p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f; }

// The squared distance between the two characters' positions; negative while either has none yet.
float distance2(uint64_t me, uint64_t host) {
    float a[4], b[4];
    std::memcpy(a, reinterpret_cast<const void*>(me + layout::kPosition), sizeof a);
    std::memcpy(b, reinterpret_cast<const void*>(host + layout::kPosition), sizeof b);
    if (!placed(a) || !placed(b)) return -1.0f;
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

void warp_to_host(::Ctx* c, uint64_t me, uint64_t host) {
    const uint64_t sp = (c->x[31] - 0x100) & ~uint64_t{0xf};   // below the game thread's stack: free at the frame tick
    guest::wr<uint64_t>(sp, 0);                                 // the stack argument (u8 0)
    std::memcpy(reinterpret_cast<void*>(sp + 0x10), reinterpret_cast<const void*>(host + layout::kPosition), 16);
    guest::call_n<8>(c, base() + kWarp, {me, sp + 0x10, 0, 1, 1, 1, 0, 0}, sp);
}

// A joining member, once the session is up: next to the host as soon as it can walk again.
void place(::Ctx* c, State& s, bool in_game, double now) {
    if (s.place == Place::Done) return;
    if (!in_game) s.loaded = true;
    if (s.place == Place::Loading) {
        if (s.loaded && in_game) {
            s.place = Place::Ready;
            s.ready_at = now;
            curtain::cover(strings::get(base(), strings::Str::CoopJoining));   // up already, or back for the warp
        } else if (now - s.up_at > kArrivalCover) {
            curtain::lift();
        } else if (now - s.up_at > kHintAfter) {
            curtain::hint(strings::get(base(), strings::Str::CoopTakingLong));
        }
        return;
    }
    if (now - s.ready_at > kArrivalCover) curtain::lift();   // no host to warp to: the cover does not stay
    const uint64_t me = local_player(), host = host_player(s, now);
    if (!me || !host) return;
    const float d2 = distance2(me, host);
    if (d2 < 0.0f) return;
    if (s.place == Place::Check && now < s.check_at) return;
    if (d2 <= kNearHost * kNearHost || s.warps >= kPlaceTries) {
        s.place = Place::Done;
        curtain::lift(kWarpHold);
        NXLOG_I(kTag, "Co-op session (visit): %s the host (%u warps)", d2 <= kNearHost * kNearHost ? "next to" : "still far from", s.warps);
        return;
    }
    if (s.place == Place::Ready && !curtain::covered() && now - s.ready_at < kWarpWait) return;   // the warp is not seen
    warp_to_host(c, me, host);
    ++s.warps;
    s.place = Place::Check;
    s.check_at = now + kPlaceCheck;
    NXLOG_I(kTag, "Co-op session (visit): warped to the host (try %u)", s.warps);
}

}  // namespace

const char* world_block(bool in_game) {
    if (!in_game) return "not in play (a game menu over play, a load, or no input)";
    if (!local_player()) return "no local player";
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!guest::ok(game, layout::kStateAutosave + 4)) return "no game state";
    const uint32_t autosave = guest::rd<uint32_t>(game + layout::kStateAutosave);
    if (autosave - 1 < 5) return "an autosave is running";
    return nullptr;
}

const char* walk_block(bool in_game) {
    if (const char* why = world_block(in_game)) return why;
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    const uint64_t event = guest::rd<uint64_t>(game + layout::kStateEvent);
    if (event && guest::ok(event, layout::kEventBusy + 1) && guest::rd<uint8_t>(event + layout::kEventBusy)) return "the event bus is busy";
    return nullptr;
}

bool can_walk(bool in_game) { return walk_block(in_game) == nullptr; }

uint8_t area_stage() {
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(game, layout::kStateStage + 1) ? guest::rd<uint8_t>(game + layout::kStateStage) : 0;
}

bool area_settled(bool in_game) {
    if (in_game) return true;
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    if (!guest::ok(game, layout::kStageRecord + 4)) return false;
    const State& s = st();
    // The record's phase is below kStageRecordReady while a stage change runs (0xffffffff: idle).
    const bool settled = guest::rd<uint8_t>(game + layout::kStateStage) == s.stage && qpc::seconds() - s.stage_since >= kAreaStable &&
                         guest::rd<uint32_t>(game + layout::kStageRecord) >= layout::kStageRecordReady;
    if (settled && s.fallback_stage != s.stage) {   // census C-93: the unverified path; the shop rows and skits wait on it
        st().fallback_stage = s.stage;
        refuse::say(kFallback, -1, "stage %d counts as settled by %.0f s of stability, play mode was not seen (the fallback)", s.stage, kAreaStable);
    }
    return settled;
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    const double now = qpc::seconds();
    if (const int stage = area_stage(); stage != s.stage) {
        s.stage = stage;
        s.stage_since = now;
    }
    const bool online = session_bits() & layout::kSessionOnline;
    if (online) {
        if (s.step != Step::Up) {
            NXLOG_I(kTag, "Co-op session (%s): the session is up (session bits %02x)", role_name(), session_bits());
            s.up_at = now;
            if (s.leaving) curtain::lift();
            s.leaving = false;
            host_found(s, now);   // a session the game joined some other way still takes the notice away
        }
        s.step = Step::Up;
        s.backoff = kFirstWait;
        s.visited = link::visiting();
        if (s.visited) place(c, s, in_game, now);
        return;
    }
    if (s.step == Step::Up) {
        s.step = Step::Wait;
        s.place = Place::Loading;
        s.loaded = false;
        s.warps = 0;
        s.host_missed = false;
        s.missed_at = 0.0;
        s.next_try = now + kFirstWait;
        if (s.visited) {
            s.visited = false;
            s.leaving = true;
            s.left_world = false;
            s.left_at = now;
            curtain::cover(strings::get(base(), strings::Str::CoopLeaving));
            curtain::hint(strings::get(base(), strings::Str::CoopTakingLong));
        }
        NXLOG_W(kTag, "Co-op session (%s): the session ended; starting it again once the player can walk", role_name());
        return;
    }
    if (s.leaving) {
        if (!in_game) s.left_world = true;
        if ((s.left_world && in_game) || now - s.left_at > kLeaveCover) {
            s.leaving = false;
            curtain::lift(s.left_world && in_game ? kWarpHold : 0.0);
        }
    }
    const uint64_t sm = manager();
    if (!sm) return;
    const bool idle = guest::rd<uint32_t>(sm + kSmState) == 0;
    switch (s.step) {
        case Step::Wait:
            if (drop::closing()) return;   // a member's game is about to close: no new session
            if (now < s.next_try || !idle) return;
            if (const char* block = walk_block(in_game)) {   // census C-90: the next try is due, the player is not free
                if (s.blocked_since == 0.0) s.blocked_since = now;
                if (now - s.blocked_since >= kBlockedAfter)
                    refuse::say(kWalkBlocked, -1, "the session's next try has waited %.0f s: %s", now - s.blocked_since, block);
                return;
            }
            s.blocked_since = 0.0;
            start(c, s, sm, now);
            return;
        case Step::Opening:
            if (now - s.started > kOpenTimeout) retry_later(s, now, "the session did not come up");
            return;
        case Step::Searching:
            if (idle) searched(c, s, sm, now);
            else if (now - s.started > kSearchTimeout) {
                no_host(s, now);
                retry_later(s, now, "the search did not finish");
            }
            return;
        case Step::Joining:
            if (!in_game) s.loaded = true;
            if (now - s.started > kJoinTimeout) retry_later(s, now, "the join did not finish");
            return;
        case Step::Up: return;
    }
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::session

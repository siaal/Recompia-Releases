// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: a player's leave and drop, and a lost session (pkp_coop_internal.h; RE: modding-docs coop-session/DISCONNECT-RE.md, LEAVE-DOORS-RE.md,
// coop-v2/P0-RE.md P0RE-8, coop-v2/role-census/build/session-hooks.md 2).
//
// Who dropped. The game has no event for a lost member that every process sees: its drop check 0xbca8c fires only on a process whose
// own session is unusable (0x24347c false), and on the host it files nothing for a member's drop (KTGL keeps the member as a ghost,
// then MemberDelete 0x535c80 deletes its character). The co-op channel does see it on every process: a member silent for
// kPeerTimeoutMs leaves (nxrt/coop_channel.h). The channel cannot tell a drop from a leave, so:
//   - a member's own leave (the pause menu's Save and Quit, 0xbd45c reason 4 from 0xfba740) is announced first (DropLeaving), on the
//     same stream, so it reaches the authority before the leave;
//   - the authority's own Save and Quit closes the session for everyone (0xbdc68 from the pause menu's state 0xf, or 0xbd45c reason 0
//     from its state 0x10): it says so first (DropClosing), so no member takes the close for the host's drop;
//   - the authority decides: a member that left without announcing it dropped (logged so; it can join again at any time).
//   A filed leave or close whose trip never starts (refused, kFiledMax) is taken back, so a later real drop is told as one again
//   (census A-180 / A-181). Each is a claim (pkp_coop_lease.h): the member's `drop.leaving` lives on the authority and is beaten by
//   the member while its leave is filed (its beats carry its trip window, so a slow trip home keeps it); a member that takes its
//   leave back stops beating and the authority gives the claim up one ttl (kLeavingTtl) later. The host's `drop.closing` lives on each member,
//   taken at DropClosing and ended by DropRevoke, which the host sends when it takes its close back; kClosingMax bounds it when the
//   revoke is lost (a real close ends the session well within it).
//
// Nobody waits for a member that dropped (drop-in / drop-out, slice DD; the owner's rule: the world keeps going while members
// come and go). Until DD the authority held every player's input and paused the world's simulation (0x231890) for up to 120 s
// after a member's drop (RE: coop-v2/P0-RE.md P0RE-8); now the group plays on at once, the leaver's claims, escorts, routes and vote
// end (pkp_coop_join.cpp's summary), and the dropped player comes back as a joiner. The only wait left is for the host: the host
// is the group's world (no authority hand-over, census C-146), so a lost session gives every process the rejoin window below.
//
// A member never plays outside the group (owner rule: the group's world is one; a member alone in its own copy of it is a world that
// cannot exist). So a member's game closes whenever its session ended and it is not back in one:
//   - its own Save and Quit, and the host's Save and Quit that closes the session for everyone: the game's trip home runs (it is the
//     path that ends the session cleanly and makes the game's arrival save, which keeps the player's own data: CMNDAT; the world
//     files are held, pkp_coop_savecopy.cpp), then the process ends;
//   - a session lost without either (the host's drop or this member's own: a member cannot tell them apart): the trip home runs as
//     well (the one path that clears the game's session bits, below), then the session part searches (pkp_coop_session.cpp). It
//     finds the host's session: this member's own drop, it joins again as any joiner does (the group played on meanwhile). kNoHost
//     searches in a row find none (the host dropped, or this PC's network is still down), or kRejoin passes without a session: the
//     process ends. The host dropped: every member's game closes this way.
//   While a close is decided the session part starts no search (closing()): its Save and Quit would otherwise join the host again.
//   The process ends once nothing is in flight (the trip record idle, no save running, the player able to walk, all for kCloseSettle),
//   or kCloseMax after it was due. The bag record and the copies' stamps are written at the session's end (their own parts), before
//   that. A player who wants back in starts co-op again from the launcher. The authority's game is never closed here: it holds the
//   group's world, and the members join it again.
//
// The dropped process. Its own session is gone (the channel leaves on it at once: the ldn station loses the network), and a member
// cannot tell its own drop from the host's. Its game handles that as before: error 3103 (0x80401103, KTGL SESSIONP2P_NETWORK_LOST;
// shown by 0x547278 through the error applet), and the drop check 0xbca8c files the trip home (kind 0xE; the host's own: 0xbd548,
// kind 4, a reload of its stage). That trip is kept: it is the one path that clears the game's session bits (GM+0x90 stays 05 until
// the trip's stage entry, work/droprig peeks), and only with them clear does pkp_coop_session.cpp search and join again, the normal
// join that gives the bag back (pkp_coop_bags.cpp) and catches the player up. So nobody waits on the dropped process: for kLimit it
// says it is rejoining, with a countdown on its own clock (it hears no one; a member kRejoin, the authority kLimit), and error 3103 is
// held back (its applet shows nothing on PC, the log keeps it). At the end without a rejoin a member's game closes (above); the
// authority says so in plain words and plays on, its session part still open to joins. On a process that still has the session the game's drop check does not file
// anything (0xbca8c is entered every frame the trip record is idle, from 0xbaf54's tail call; its own tests decide, so it is not
// hooked: this process's own channel leave is what ends a wait here).
//
// The trip filers, every caller (extract calls.tsv; modding-docs coop-session/LEAVE-DOORS-RE.md 2..4):
//   0xbd45c(record, reason, member, flag): the pause menu (0xfb9ea0 state 0x10, return 0xfba740: reason 0 the host disbands, 4 a teammate
//     leaves, 2 the host sends a member home, which pkp_coop_doors.cpp refuses at the menu), Go Back Home of the Link Play screen
//     (0xe800ac, tail call; its state 0x15 is refused at the screen), and the kick handler 0x5483a0 (RequestRejectMember: reason 1,
//     kind 8 home; return 0x54841c). The kick is the game's own "go home" after a host's refusal: refused here in a session, the way the
//     filer itself refuses (w0 = 0, as when the record is busy), so 0x5483a0 answers the host "not done" (its 0x5484f4 path).
//   0xbdc68(record): the pause menu's state 0xf (the host's Save and Quit, close for everyone) and the Link Play screen's 0x14 (refused at
//     the screen). Allowed.
//   0xbdd28(record): the pause menu's 0x12 and the screen's 0x17 (0xe81788, tail call): the GameShare end. Allowed.
//   0xbe5f0(record, .., kind): the StageMove message 0x54f1f4, the host's trip on a member (the group's travel, and the close). Allowed.
//     It files only with an idle record; with a busy one it self-disconnects (0x5373a4(3)).
//   The drop's own filings (kind 0xE / 10 / 4) are the drop check's, never a filer's (above).
//
// The return. The dropped player comes back through the normal join (a relaunch, or the session part's own retries after its trip
// home), as a new node: a joiner like any other (pkp_coop_join.h), its bag and catch-up the join's own (pkp_coop_bags.cpp, the
// member's pull after its entry: pkp_coop_entry.cpp).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include <cstdio>
#include <string>

#include "nxrt/log.h"
#include "nxrt/notices.h"
#include "nxrt/play.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::drop {

namespace {

constexpr const char* kTag = "pkp";
constexpr const char* kNotice = "pkp.coop_drop";
constexpr int kNodes = link::kNodes;
constexpr double kLimit = 120.0;        // the authority that lost its session (every member is gone) says so this long
constexpr double kNoticeSeconds = 2.5, kNoticeEvery = 1.0;
constexpr double kFiledMax = 3.0;       // a leave or close filed whose trip has not started by then was refused
constexpr double kClosingMax = 60.0;    // a member: the host's close with no revoke and no session end this long is taken back
constexpr double kRejoin = 90.0;        // a member that lost its session has this long at most to be back in one before its game closes
constexpr unsigned kNoHost = 2;         // ... and closes at once after this many searches in a row that found no session
constexpr double kCloseSettle = 3.0;    // a member's game closes once nothing was in flight for this long
constexpr double kCloseMax = 45.0;      // ... or this long after the close was due, whatever is in flight
enum class Close : uint8_t { None, Left, Ended, Lost, Asked };   // why a member's game closes (Asked: the quit was requested)

// Player-visible text: the game layer's string table (pkp_strings.h), keys CoopDrop*; every line is drawn by the overlay (notices::post),
// so Japanese, Korean and Chinese keep the English text.
using strings::Str;
std::string say(Str key, const std::string& a = {}, const std::string& b = {}) { return strings::fmt(base(), key, a, b); }

struct Node {
    bool leaving = false;   // it announced its own leave
    bool take_back = false; // its leave claim was given up: leaving clears at the next tick (a leave in the same drain reads it first)
};

struct State {
    // every process
    bool in = false;            // this process is in a session's channel
    bool member = false;        // ... as a member (not the authority)
    bool leaving = false;       // this member filed its own leave
    bool closing = false;       // the authority closes the session for everyone (it said so, or this process is it)
    double filed_at = 0.0;      // this process's own leave or close was filed at (cleared if the trip never starts)
    bool filed_ran = false;     // ... and its trip record went busy since
    // the authority
    Node nodes[kNodes];
    // the notice on this process (the rejoin countdown, a member's close)
    bool showing = false;
    double posted = 0.0;
    // this process lost its session
    bool ever_in = false;       // it was in a session this launch
    bool lost = false;          // its session is gone, not by its own leave: it says it is rejoining
    bool lost_authority = false;
    double lost_at = 0.0, lost_until = 0.0;
    bool error_held = false;    // error 3103 was held back during this loss
    // a member whose session ended: its game closes
    Close close = Close::None;
    double close_at = 0.0, close_by = 0.0;   // due at; at the latest
    double settled_since = -1.0;             // nothing is in flight since (negative: something is)
    unsigned empty_searches = 0;             // Lost: searches in a row that found no session
    bool decided = false;                    // Lost: no session to go back to, the close is decided
};
State& st() {
    static State s;
    return s;
}

// The claims of a filed leave and a filed close (the header's paragraph): their give-up takes the leave or close back.
// The leave is taken back at the next tick, not here: the lease registry's member hook runs before this part's (pkp_coop_parts.cpp),
// so a real leave gives the claim up ("owner left") before on_member reads the flag; on_member resets the node, so nothing is due.
void leaving_given_up(uint64_t, int owner, const char* why) {
    if (!link::node_in_range(owner, "a leave claim") || !st().nodes[owner].leaving) return;
    st().nodes[owner].take_back = true;
    NXLOG_I(kTag, "Co-op drop: node %d's leave claim given up (%s); its leave is taken back unless it left", owner, why);
}
void closing_given_up(uint64_t, int, const char* why) {
    if (!st().closing) return;
    st().closing = false;
    NXLOG_W(kTag, "Co-op drop: the host's filed close is taken back (%s): the session's end from now on is a drop again", why);
}
// ttl past the channel's own 6 s receive timeout plus a beat: a real leave's last beat is never later than its last packet, so the
// channel's leave (on_member, which ends the claim) must come before the beats count as missing.
constexpr double kLeavingTtl = 14.0;
constexpr lease::Kind kLeaving{lease::KindId::DropLeaving, "drop.leaving", kLeavingTtl, true, nullptr, &leaving_given_up, 0, true};
constexpr lease::Kind kClosing{lease::KindId::DropClosing, "drop.closing", kClosingMax, false, nullptr, &closing_given_up, 1, true};

std::string clock_text(unsigned seconds) {
    char b[16];
    std::snprintf(b, sizeof b, "%u:%02u", seconds / 60, seconds % 60);
    return b;
}

uint64_t game_state() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, layout::kTripRecord + 4) ? gm : 0;
}

uint32_t record_phase() {
    const uint64_t gm = game_state();
    return gm ? guest::rd<uint32_t>(gm + layout::kTripRecord) : 0;
}

// Work a closing game would cut short: a trip filed (the record not idle), a save running or asked for.
bool busy() {
    const uint64_t gm = game_state();
    if (!gm) return true;
    if (guest::rd<uint32_t>(gm + layout::kTripRecord) < layout::kTripRecordReady) return true;
    if (guest::rd<uint32_t>(gm + layout::kStateAutosave) != 0) return true;
    return guest::rd<uint32_t>(gm + layout::kStateAutosaveFlags) & layout::kAutosaveAskedNow;
}

void clear_notice(State& s) {
    if (s.showing) notices::post(kNotice, "", 0.0);
    s.showing = false;
}

// The rejoin window on a process whose session is gone: the countdown, then the plain end.
void lost_tick(State& s, double now) {
    if (!s.lost) return;
    if (now >= s.lost_until) {
        s.lost = false;
        s.showing = false;
        NXLOG_W(kTag, "Co-op drop: not back in a session within %.0f s%s; %s", s.lost_authority ? kLimit : kRejoin,
                s.error_held ? " (error 3103 was held back)" : "",
                s.lost_authority ? "the session part keeps trying" : "this member's game closes");
        if (s.lost_authority) notices::post(kNotice, say(Str::CoopDropGaveUpAuthority), 10.0);   // a member: close_tick says it
        return;
    }
    if (now - s.posted < kNoticeEvery) return;
    s.posted = now;
    s.showing = true;
    const unsigned left = static_cast<unsigned>(s.lost_until - now + 0.999);
    notices::post(kNotice,
                  s.lost_authority ? say(Str::CoopDropLostWait, clock_text(left)) : say(Str::CoopDropLostRejoin, clock_text(left)),
                  kNoticeSeconds);
}

// A member whose session ended and that is not back in one: the notice, then the process ends once nothing is in flight.
void close_tick(State& s, bool in_game, double now) {
    if (s.close == Close::None || s.close == Close::Asked) return;
    if (s.close == Close::Lost && !s.decided) {
        if (now < s.close_at) return;   // the rejoin window: lost_tick shows its countdown
        s.decided = true;
    }
    if (now - s.posted >= kNoticeEvery) {
        s.posted = now;
        s.showing = true;
        notices::post(kNotice,
                      s.close == Close::Left ? say(Str::CoopDropCloseLeft)
                                             : s.close == Close::Ended ? say(Str::CoopDropCloseEnded) : say(Str::CoopDropGaveUpRejoin),
                      kNoticeSeconds);
    }
    if (now < s.close_at) return;
    if (busy() || !session::can_walk(in_game)) s.settled_since = -1.0;
    else if (s.settled_since < 0.0) s.settled_since = now;
    const bool settled = s.settled_since >= 0.0 && now - s.settled_since >= kCloseSettle;
    if (!settled && now < s.close_by) return;
    NXLOG_W(kTag, "Co-op drop: this member's game closes (%s; %s): a member does not play outside the group",
            s.close == Close::Left ? "its own Save and Quit" : s.close == Close::Ended ? "the host closed the session" : "the session was lost and not joined again",
            settled ? "nothing in flight" : "the wait for the trip and the save ran out");
    s.close = Close::Asked;
    play::request_quit("co-op: this member's session ended");
}

}  // namespace

void on_member(int node, bool joined, bool self) {
    State& s = st();
    if (self) {
        if (joined) {
            if (s.lost) {
                NXLOG_I(kTag, "Co-op drop: back in a session %.0f s after the connection was lost", qpc::seconds() - s.lost_at);
                notices::post(kNotice, say(Str::CoopDropBackGroup), 4.0);
                s.lost = false;
                s.showing = false;
            }
            if (s.close == Close::Lost) {
                NXLOG_I(kTag, "Co-op drop: back in a session: this member's game stays open");
                s.close = Close::None;
            }
            s.in = true;
            s.ever_in = true;
            s.member = !link::is_authority();
            s.leaving = s.closing = false;
            s.error_held = false;
            for (Node& n : s.nodes) n = Node{};
            return;
        }
        if (s.in && s.member)
            NXLOG_W(kTag, "Co-op drop: this process's session is gone%s", s.leaving   ? " (its own leave)"
                                                                       : s.closing ? " (the host closed it)"
                                                                                   : ": the connection to the group was lost");
        else if (s.in)
            NXLOG_W(kTag, "Co-op drop: the authority's channel left its session (every member is gone)");
        if (s.in && !s.leaving && !s.closing) {
            s.lost = true;
            s.lost_authority = !s.member;
            s.lost_at = qpc::seconds();
            s.lost_until = s.lost_at + (s.member ? kRejoin : kLimit);
            s.posted = 0.0;
            NXLOG_I(kTag, "Co-op drop: rejoin window of %.0f s (the game's own trip runs; the session part joins again)",
                    s.member ? kRejoin : kLimit);
        }
        if (s.in && s.member && s.close == Close::None) {
            s.close = s.leaving ? Close::Left : s.closing ? Close::Ended : Close::Lost;
            s.close_at = qpc::seconds() + (s.close == Close::Lost ? kRejoin : kCloseSettle);
            s.close_by = s.close_at + kCloseMax;
            s.settled_since = -1.0;
            s.posted = 0.0;
            s.empty_searches = 0;
            s.decided = s.close != Close::Lost;
        }
        s.in = s.member = false;
        for (Node& n : s.nodes) n = Node{};
        if (!s.lost && s.close == Close::None) clear_notice(s);
        return;
    }
    if (!s.in || s.member || joined || !link::node_in_range(node, "a member's join or leave")) return;
    Node& n = s.nodes[node];
    if (n.leaving || s.closing)
        NXLOG_I(kTag, "Co-op drop: node %d (%s) left with Save and Quit%s", node, notice::name_of(static_cast<uint8_t>(node)).c_str(),
                s.closing ? " (the host closes the session)" : "");
    else
        NXLOG_W(kTag, "Co-op drop: node %d (%s) dropped (no Save and Quit came first); the group plays on, it can join again at any time",
                node, notice::name_of(static_cast<uint8_t>(node)).c_str());
    if (const lease::Id id = lease::find(kLeaving, static_cast<uint64_t>(node))) lease::end(id, "the node left");
    n = Node{};
}

bool closing() {
    const State& s = st();
    return s.close != Close::None && s.decided;
}

void on_search(bool found) {
    State& s = st();
    if (s.close != Close::Lost || s.decided) return;
    if (found) {
        s.empty_searches = 0;
        return;
    }
    if (++s.empty_searches < kNoHost) return;
    NXLOG_W(kTag, "Co-op drop: %u searches found no session after the loss (the host is gone, or this PC's network is down)", s.empty_searches);
    s.decided = true;
    s.lost = false;
    s.close_at = qpc::seconds();
    s.close_by = s.close_at + kCloseMax;
    s.posted = 0.0;
}

void on_leaving_message(::Ctx*, int from, uint8_t, wire::Reader& r) {
    if (!r.ok() || !link::node_in_range(from, "DropLeaving")) return;
    st().nodes[from].leaving = true;
    st().nodes[from].take_back = false;
    lease::take(kLeaving, static_cast<uint64_t>(from), from);   // beaten by the member while its leave is filed
    NXLOG_I(kTag, "Co-op drop: node %d files its own leave", from);
}

void on_closing_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    if (!r.ok()) return;
    st().closing = true;
    // Owned by this process (a local claim): the authority's own leave must not take the close back before this part reads it.
    lease::take(kClosing, 0, link::self());
    NXLOG_I(kTag, "Co-op drop: the host closes the session for everyone (its Save and Quit): no drop");
}

void on_revoke_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    if (!r.ok()) return;
    State& s = st();
    const bool was = s.closing;
    s.closing = false;
    if (const lease::Id id = lease::find(kClosing, 0)) lease::end(id, "the host took its close back");
    NXLOG_W(kTag, "Co-op drop: the host's Save and Quit never started its trip%s: the session's end from now on is a drop again",
            was ? "" : " (no close was known here)");
}

// Entry 0xbd45c(record, reason, member, flag) and the other filers. Read here: x0 the record, w1 the reason, x30 the caller (0xbd45c is
// a leaf: x30 is its caller's return). The kick's filing is refused (returns 1, w0 = 0); everything else runs (returns 0).
int on_trip_file(::Ctx* c, uint64_t site) {
    State& s = st();
    if (!link::in_session()) return 0;
    const uint64_t from = c->x[30] - base();
    if (link::is_authority()) {
        const bool closes = site == layout::kCloseTrip ||
                            (site == layout::kFileTrip && from == layout::kPauseFileReturn && static_cast<uint32_t>(c->x[1]) == layout::kTripDisband);
        if (closes && record_phase() >= layout::kTripRecordReady && !s.closing) {
            s.closing = true;
            s.filed_at = qpc::seconds();
            s.filed_ran = false;
            link::to_members(wire::Type::DropClosing, wire::Writer(link::self()).take());
            NXLOG_I(kTag, "Co-op drop: the host closes the session with Save and Quit; the members are told it is no drop");
        }
        return 0;
    }
    if (site != layout::kFileTrip) return 0;
    if (from == layout::kKickFileReturn) {
        NXLOG_I(kTag, "Co-op drop: the host's rejection would send this member home (kind 8): refused in the co-op session");
        c->x[0] = 0;
        return 1;
    }
    if (from == layout::kPauseFileReturn && static_cast<uint32_t>(c->x[1]) == layout::kTripLeave &&
        record_phase() >= layout::kTripRecordReady && !s.leaving) {
        s.leaving = true;
        s.filed_at = qpc::seconds();
        s.filed_ran = false;
        link::to_authority(wire::Type::DropLeaving, wire::Writer(link::self()).take());
        NXLOG_I(kTag, "Co-op drop: this member leaves with Save and Quit; the authority is told it is no drop");
    }
    return 0;
}

// Entry 0x547278(NM, error), the online error display; *(u32*)error is the KTGL result. Error 3103 is held back while this process is in
// a co-op session or its rejoin window (the error comes about 30 ms after the network is gone, maybe before the channel's leave is
// drained): the window says what happened instead (returns 1, w0 = 1 as the display's own end). After the window it is shown.
int on_error(::Ctx* c) {
    State& s = st();
    if (!(s.in || s.lost) || !guest::ok(c->x[1], 4) || guest::rd<uint32_t>(c->x[1]) != layout::kErrorSessionLost) return 0;
    if (!s.error_held) NXLOG_I(kTag, "Co-op drop: error 3103 (the session's network was lost) held back; the rejoin window says it");
    s.error_held = true;
    c->x[0] = 1;
    return 1;
}

void tick(::Ctx*, bool in_game) {
    State& s = st();
    const double now = qpc::seconds();
    if (s.in && link::in_session()) {
        // filed_at is this process's own filing: a member's leave, the authority's close (a member's closing is the host's word).
        const bool own_filed = s.member ? s.leaving : s.closing;
        if (own_filed && s.filed_at > 0.0) {
            if (record_phase() < layout::kTripRecordReady) {
                s.filed_ran = true;
            } else if (!s.filed_ran && now - s.filed_at > kFiledMax) {
                NXLOG_W(kTag, "Co-op drop: the %s filed %.0f s ago never started its trip; a leave from now on is a drop again (%s)",
                        s.member ? "leave" : "close", kFiledMax,
                        s.member ? "the authority's claim ends with this member's beats" : "the members are told");
                if (s.member) s.leaving = false;
                else {
                    s.closing = false;
                    link::to_members(wire::Type::DropRevoke, wire::Writer(link::self()).take());
                }
                s.filed_at = 0.0;
            }
        }
        if (s.member && s.leaving) lease::beat_mine(kLeaving, static_cast<uint64_t>(link::self()));
        if (!s.member) {
            for (int i = 0; i < kNodes; ++i) {
                Node& n = s.nodes[i];
                if (!n.take_back) continue;
                n.take_back = false;
                if (!n.leaving) continue;
                n.leaving = false;
                NXLOG_W(kTag, "Co-op drop: node %d's filed leave is taken back (no beat): its leave from now on is a drop again", i);
            }
        }
    }
    lost_tick(s, now);
    close_tick(s, in_game, now);
}

void reset() {
    State& s = st();
    if (s.showing) notices::post(kNotice, "", 0.0);
    s = State{};
}

}  // namespace nxrt::games::pkp::coop::drop

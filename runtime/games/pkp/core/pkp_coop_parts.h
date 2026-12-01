// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's one registry of parts (co-op robustness plan 1.4, slice R8). Every co-op part that keeps state across
// frames is one row of the table in pkp_coop_parts.cpp, and the row says, in one place:
//   - what this process's own session change (it joined or left the session's channel) clears: its session hook, or why it has
//     none (its member hook takes the change, its own tick drops the state outside a session, it keeps nothing of a session, or it
//     is not read for that yet). A row that says nothing does not build (census B-L05: a part left out of the hand-written fan-out
//     kept its state into the next session);
//   - what it does when another node joins or leaves (its member hook);
//   - whether it sends its whole state when a member pulls the group's state after its area entry (B-L06: the hand list missed
//     parts), and whether that send is still owed;
//   - its per-frame tick, and whether that tick runs inside this process's trip window or waits it out (A-004: a part had to be
//     put on a hand list to stay out of the window's reset save block). A row that does not say does not build.
// The table's order is the tick order (pkp_coop.cpp's frame relies on it); the member and session fan-outs run in the same order.
//
// Lines (tag "Co-op parts:"): the registry once at the first frame; every session change (how many parts cleared and how, and the
// parts not read for a session yet); every pull's whole send (which parts send); every trip window edge (which parts wait it out).
#pragma once
#include <string>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::parts {

// A member event of the channel (pkp_coop_link.cpp, drained on the game thread). self: this process's own join or leave (also its
// leave drained after the channel has no node for it). authority: the event's node is the session's authority.
struct Member {
    ::Ctx* ctx;
    int node;
    bool joined;
    bool authority;
    bool self;
};

// Every part's member hook, in table order. A self event is followed by on_session_change (pkp_coop_link.cpp).
void on_member(const Member& e);
// This process joined or left the session's channel (authority: as its authority): every part's session hook, in table order.
void on_session_change(bool joined, bool authority);
// The authority: a member (node) pulled the group's state (pkp_coop_entry.cpp, the answer to its EntryPull). Every part that keeps
// shared state is asked for its whole state (most send it to every member at their next look; friendship's goes to node at once);
// how many parts were asked. whole_due(): the names of the parts whose whole send has not gone out yet (empty: all of it has).
int full_send(int node);
std::string whole_due();
// The game thread, once a frame after the frame head (pkp_coop.cpp: the entry, the session and the channel's drain, which open and
// close the trip window): every part's tick in table order; inside this process's trip window only the parts that run there.
void tick(::Ctx* c, bool in_game);
void reset();

}  // namespace nxrt::games::pkp::coop::parts

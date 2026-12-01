// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's drop-in / drop-out (co-op robustness plan, slice DD; owner requirement 2026-11-30: members join and
// leave at any time while the group plays, the world keeps going, a joiner catches up from wherever the group is, a leaver's holds
// end cleanly). This module drives nothing: the parts that do each step report it here at the decision point they already have,
// and this module owns the per-node record, the clock and the lines, so one grep shows a whole join or leave.
//
// A join, on the authority, one sequence per joining node (its clock starts at the channel's join event):
//   channel   the node joined the session's channel (this module, from the member event);
//   slate     no claim, escort or route still names the node (a node number is reused: what a leaver of the same number left
//             behind would be the joiner's; given up here if any is found, census A-213 / C-43 ends cover the normal case);
//   standing  the member's own standing reached Member (pkp_coop_standing.h; told by the member in JoinStep);
//   save copy the member's copy of the group's world is current (pkp_coop_savecopy.cpp: its SaveHave says applied);
//   pull      its EntryPull after its area entry came (pkp_coop_entry.cpp); a pull that comes while the authority is in its own trip
//             window (the group moves areas) waits for the window's end, said as a wait;
//   full send every part was asked for its whole state (parts::full_send, from the entry's answer);
//   done      EntryDone went out after the whole state (or late, with parts still due: a failed line naming them);
//   placed    its pull's stage is the group's stage when EntryDone goes (the joiner is where the group is).
// Each step's line: "Co-op join n<node>: <step> ok (<t> s)", "... failed: <why> (<t> s)", and "... waits: <why>" at each new reason.
// The sequence is a claim (pkp_coop_lease.h kind join, local, key and owner = the node): kJoinMax after the join every step not
// reached fails with its line and the sequence closes ("incomplete"); all steps in close it ("complete"); a leave mid-join closes
// it with the steps it missed. Later area entries of the same member are not part of its join.
//
// A leave, on the authority, before any part takes the leaver out (this row is the first of pkp_coop_parts.cpp): one summary
// "Co-op leave n<node>: ended <k> claims, <e> escorts, <r> routes, vote <v>" and a line per claim; the claims are then given up
// by the lease registry ("owner left", each with its own line), the escorts are handed to the authority's player with their owner
// kept (pkp_coop_follow.cpp, a line each), the vote takes the leaver out of its count or ends when it was the presser
// (pkp_coop_vote.cpp, its lines). Every process (the authority too) tells its player the group plays on without the leaver.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"
#include "core/pkp_coop_parts.h"
#include "core/pkp_coop_wire.h"
#include "core/pkp_journal.h"

namespace nxrt::games::pkp::coop::join {

enum class Step : uint8_t { Channel = 0, Slate, Standing, SaveCopy, Pull, FullSend, Done, Placed, Count };
enum class Mark : uint8_t { Ok = 1, Wait = 2, Failed = 3 };

// The authority: a step of node's join, reported by the part that made it. Ok and Failed end the step (said once); Wait is said at
// each new text. Ignored for a node with no open sequence (not joining now, or this process not the authority) and for a step
// already ended.
void report(int node, Step step, Mark mark, const char* fmt, ...) PKP_JOURNAL_PRINTF(4, 5);
// The authority: node joined and is not placed yet (its sequence is open and the placed step not ended): a group move does not
// wait long for its load (pkp_coop_travel.cpp).
bool joining(int node);

// JoinStep (pkp_coop_link.cpp): a member tells the authority a step only it can see.
void on_step_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);

// The parts registry's row (pkp_coop_parts.cpp).
void on_member(const parts::Member& e);
void on_session_change(bool joined, bool authority);
void tick();
void reset();

}  // namespace nxrt::games::pkp::coop::join

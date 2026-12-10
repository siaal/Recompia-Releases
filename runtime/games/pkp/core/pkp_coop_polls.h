// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op and the game's own polls that remain (kinds 2..5: Dream Island and the others; kind 1, the area poll, is
// the group's own vote now, pkp_coop_vote.h). Their readiness test 0x5815bc refuses a poll for every participant whose vanilla member
// record (R+0x14c2a48 + i*0xb8) has no user id, an empty name or a language word >= 9 (modding-docs coop-v2/POLL-BUSY-RE.md), which is
// not settled for these kinds yet (slice R7: lines only, PROJECT.md 6.8), so this file says why each one did not open:
//   - at the solo result 0x46a788 (StartPoll's failure path, or SurveyCommand's refusal on the host): every field POLL-BUSY-RE 5
//     lists, per member index 0..3 and for this player, and which of 0x580a98's steps refused (6 a present slot with no character,
//     11 the requester not a participant, 12 the busy test 0x5815bc), with 0x5815bc's own verdict on the participants 0x580a98 would mark;
//   - the member record table at every join and at every change of a record (user id, name, language word, valid byte);
//   - each poll's end 0x5820bc (requester, kind, yes and participant bits);
//   - each poll's start 0x539408 of kinds 2..5 on the asking process, and every change of the game's poll record GM+0x4d25b4 on every
//     process (Zorua's hide-and-seek, kind 4, #1191: whether a member's start reached the host's 0x580a98 at all).
// It also keeps the one bend of these polls co-op needs: on the host, a participant with no player character here (it left, or its
// character is gone) is taken out of an open poll of any kind (its mark cleared): the host's tally 0x5824a0 waits on 0x582900, which
// needs a character for each participant, so a leaver held the poll open for good and every later poll was refused as "a poll is open".
// And on every process: at a poll's end, a vote prompt (event 4220) still queued and never started (its ready test waited for a free
// screen past the vote) is taken out of the event queue, so it no longer holds the player (#1149); one that waits is logged.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::polls {

// The hook sites (pkp_coop.cpp), every process; both return nothing (the game's code runs on). Entry 0x5820bc, a poll's end (w1
// requester, w2 kind, x3 u8[4] yes, x4 u8[4] participants). Entry 0x46a788, the solo result of a poll that did not open (w0 index, w1
// kind): why.
void on_poll_end(::Ctx* c);
void on_solo_result(::Ctx* c);
// Entry 0x539408, a poll's start (x0 poll, w1 kind, x2 &target; StartPoll's thread), after travel's kind-1 rule: the Dream Island poll
// (kind 2) is not opened where the trip is blocked (pkp_link_trips.h), x0 = 0 and 1 returned (StartPoll's own failure path, the solo
// result). Opened, every player voted and the players who said yes ran the departure script, which fades out (event 4015 from the
// vote's callback 0x4ab5fc); the talker's result then read "stays" and nothing faded them back in: a black screen for good (#1148).
int on_poll_start(::Ctx* c);
// Another member joined or left (pkp_coop_link.cpp on_member): the member records are logged; on the host an open poll goes on
// without every participant that has no character here (the leaver's once the game removed it).
void on_member(int node, bool joined);
// The record table's watch and the participant sweep (once a frame, game thread).
void tick(::Ctx* c);
void reset();

}  // namespace nxrt::games::pkp::coop::polls

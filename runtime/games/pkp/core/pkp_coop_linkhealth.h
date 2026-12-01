// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's Link Play health lines (co-op robustness plan, section 0.5, slice R12). The session still carries
// avatars, terrain, creatures, gimmick params, the general requests' replays and the reliable layer; stage V5 decides per subsystem
// whether the game's part stays by one test: does keeping it cause or hide bugs we cannot control? These lines are its evidence: one
// per subsystem every kEvery seconds (and when the group changes), "Co-op health <subsystem>: ...", so a tester log shows whether each
// part still works under our model. Nothing here writes the game or a save.
//
// What reads what:
//   avatars     the player manager's remote slots (+0x38..+0x48): the snapshot sequence (actor +0x27b4, u16) watched every frame (age,
//               moves, gaps over a second), the writer byte (+0x27b6: that player's Link Play index) and the place, against the
//               place that player reports itself (LinkHealth, below)
//   terrain     entry hooks count the ChangeBlock builder (a member's send), the host's six apply handlers and the block replication's
//               receive and queue; the per-area terrain hash is not read (the world's block map has no reader here)
//   creatures   the characters placed in the area (count and a hash of their data ids, pkp_coop_trace.cpp), against what each
//               member reports for its own area; entry hooks count the create calls (a visitor's is a RequestCreateNPC) and the
//               host's handler
//   gimmicks    the host-side apply of SyncGimmickParam (entry hook); its twelve senders are per class and are not counted
//   requests    the general requests' steps and replays (pkp_coop_requests.cpp) and the challenge buys (a role row, pkp_coop_role_table.inc)
//   session     the game's network manager: pending queue depth, the quality level, the worst member's loss and ping; our channel's
//               queued bytes per member. The resend and duplicate counts are V5a's hooks (0x5618a0, 0x547980).
// Every process sends a LinkHealth (its Link Play index, its area, its place, its characters' count and hash) every kEvery seconds
// and at each change of the group, shared through the authority, so each log holds the others' side of the comparison.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop::linkhealth {

// What a part counts for the lines without a hook of its own.
enum class Note : uint8_t {
    GeneralStep,     // a general request's hand-in made here (the talker's own step)
    GeneralReplay,   // the game's replay of a step (kind 6) run here
    ChallengeBuy,    // a member's "buy items" challenge count
};
void note(Note n);

// The entry hooks (pkp_coop.cpp, Site::LinkHealth; site: its main offset); each counts one call and returns 0.
int on_site(::Ctx* c, uint64_t site);
// A member's report (LinkHealth, shared).
void on_report_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Watches the avatars every frame and writes the lines once per kEvery in a session.
void tick(::Ctx* c, bool in_game);
void on_session_change(bool joined, bool authority);
void reset();

}  // namespace nxrt::games::pkp::coop::linkhealth

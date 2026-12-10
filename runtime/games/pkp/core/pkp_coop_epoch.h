// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's world epoch. A u32 the authority picks at random when it opens a session and raises by one at every
// area entry it files (a save load is one); members learn it from the authority's GroupState and EntryDone. Every member intent,
// RecordClaim, RecordEnd and ClaimBeat carries the sender's epoch and the authority refuses one that differs (refuse "epoch.stale",
// flight claim record op 4): a message made for another world is not applied to this one. A member that has not learned an epoch yet
// holds 0 and is refused too; its asks go again, so the next one carries the epoch it has by then. Lines: "Co-op epoch: ...".
#pragma once
#include <cstdint>

namespace nxrt::games::pkp::coop::epoch {

// The epoch this process stamps and checks (the authority's own; a member's learned one, 0 before any).
uint32_t world();
// The authority filed an area entry: epoch + 1, and the group record (which carries it) goes to the members at once.
void bump(const char* why);
// A member took the authority's epoch from a message (via names it).
void learn(uint32_t e, const char* via);
// The authority: a message `what` from node carries `theirs`; false (refused, with its line) when it is not the world's epoch. key: what
// it was about, for the line and the flight record.
bool accept(int node, uint32_t theirs, const char* what, uint64_t key = 0);
// This process joined or left a session: the authority picks its epoch, a member's is forgotten.
void on_session_change(bool joined, bool authority);

}  // namespace nxrt::games::pkp::coop::epoch

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: what a member's run of a claimed record changed in the authority's stores (RecordEffects, pkp_coop_wire.h). RE-free:
// the member side only reads what pkp_coop_oob.cpp already sees; the authority applies only where co-op already has a write path.
//
// Member (pkp_coop_effects.cpp): pkp_coop_oob hands each RecordWrite change (store, key, old, new) of a running claim to capture().
// Changes are batched per claim and sent every kSendEvery while the claim runs, and once more, right before the member's RecordEnd
// (flush). Authority (pkp_coop_effects_apply.cpp): the batch is checked against the lease (the claim is the sender's, at the batch's
// generation; another world epoch with the same generation is warned and accepted), then each effect is applied when the authority's
// own value differs from `new`:
//   QuestState        the quest's state byte, through the story step's setter (story::write_state), only upward;
//   ContentProgress   the ran bit (value bit 9) and the spent state (low byte 2): the progress writes claims spend() makes
//                     (claims::apply_progress);
//   anything else     "no applier": a Warn line and a flight record (custom 36, mode 0xFE).
// Nothing is forwarded: the members get the result through the shares and digests that exist.
//
// Lines (tag "Co-op effects:"): captured (each), batch sent (claim, gen, epoch, n, why), received, each effect applied, skipped (same),
// refused (why) or without an applier, and a per-batch summary.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"
#include "core/pkp_coop_stores.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop::effects {

// A member: a change of the claim `claim` (generation gen) seen in a store; batched for the next send.
void capture(stores::Store store, uint64_t key, uint32_t old_value, uint32_t new_value, uint64_t claim, uint32_t gen);
// A member: the claim's batch goes out now (before its RecordEnd; why for the line), and the batch is dropped. An empty batch says so.
void flush(uint64_t claim, uint32_t gen, const char* why);
// A member: the batches whose last send is kSendEvery old go out (once a frame).
void tick();
void on_session_change(bool joined, bool authority);

// The authority: RecordEffects (pkp_coop_link.cpp).
void on_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);

}  // namespace nxrt::games::pkp::coop::effects

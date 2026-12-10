// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: a member's write into an authority-owned store outside the sync path (flight recorder, custom types 32 and 33). Member
// only, outside the trip window, once synced: every 10 frames the three stores (pkp_coop_stores.h) are read and diffed against the
// last snapshot. A change that the authority's messages applied since the last diff is only counted; one made while a claimed record
// runs here is a RecordWrite (33); any other is a LocalWrite (32). The first snapshot after the sync, an area entry or a session
// change is a baseline. A ContentProgress change of the low byte between 0 and 1 (the local "running" state) is ignored.
// Payload (LE): u8 store, u64 key, u32 old, u32 new, u32 frame; a RecordWrite adds u16 content id, u16 record index.
//
// Every RecordWrite change is also handed to effects::capture (pkp_coop_effects.h) with its claim's key and generation.
//
// Lines (tag "Co-op oob:"): local write (Warn) and record write (Info), each at most 20 a minute with the skipped count; a 5-minute
// summary of the counts per store and kind.
#pragma once
#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::oob {

void tick(::Ctx* c, bool in_game);
// A diff now (the claims call it when a run is seen to end, so its last writes are captured while its claim is still running).
void sync_now(::Ctx* c);
void on_session_change(bool joined, bool authority);

}  // namespace nxrt::games::pkp::coop::oob
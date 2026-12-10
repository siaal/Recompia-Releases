// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's flight recorder part (runtime/include/nxrt/coop_flight.h; schema in pkp_coop_flight_schema.inc, kept
// identical to tools/coop-flight/schemas/recompia.json). At a session change it names this node and a random session number, hides
// the private message types and gives the recorder the schema; every 30 s of a session each process digests the authority-owned
// stores (pkp_coop_stores.h, categories 65..) with the per-key detail, so diverge can name the keys that differ. The intent and lease
// parts record their steps through the small functions below; a digest MISMATCH writes a desync dump.
#pragma once
#include <cstdint>
#include <string>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::flight {

void on_session_change(bool joined, bool authority);
void on_member(int node, bool joined);
void tick(::Ctx* c, bool in_game);

// Intent record (custom type 34). phase: 0 send, 1 ack, 2 resend, 3 retire, 4 give-up.
void intent(uint8_t kind, uint32_t seq, uint8_t phase, uint8_t verdict);
// Claim record (custom type 35). op: 0 grant, 1 beat, 2 end, 3 give-up, 4 refuse.
void claim(uint8_t lease_kind, uint64_t key, int owner, uint8_t op, double ttl_s);
// One repair or pull (custom type 36; the line "Co-op repair: <what> key K host 0x.. member 0x.." is rate-limited, the count is not).
// domain: the digest domain id (0 for a reconcile shape); mode: 0 repaired, 1 pulled, 2 reapplied after a load, else the shape letter.
void repair(uint8_t domain, const std::string& what, uint64_t key, uint32_t host, uint32_t member, uint8_t mode);
// A member's record effect (pkp_coop_effects.h) the authority has no applier for: a custom 36 record with mode 0xFE, domain the store's
// digest category, host = the authority's value, member = the member's new one. It is not a repair: no line, no repair count.
void effect_unapplied(uint8_t store_category, uint64_t key, uint32_t host, uint32_t member);
// A member's digest domain differs from the host's for good: both hashes as digests, then a desync dump.
void mismatch(uint8_t domain, const char* name, uint32_t host_hash, uint32_t host_count, uint32_t here_hash, uint32_t here_count);

}  // namespace nxrt::games::pkp::coop::flight
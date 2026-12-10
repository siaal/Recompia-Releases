// SPDX-License-Identifier: GPL-3.0-or-later
// The co-op flight recorder (third_party/coop-flight, .cofr files): a ring in memory of everything this process sent, received,
// decided and applied in a co-op session, written to <log folder>\flight\<utc stamp>-n<node>-<reason>.cofr on a desync, a stall, the end
// of a session that had members, a crash, or a call to dump(). At most 20 files are kept there. Game independent: the game layer
// names its digest categories and record types in its schema (set_schema) and records through obs().
//   [net] coop_flight     (default 1, env NXRT_NET_COOP_FLIGHT) off: obs() is the null observer, nothing is allocated, no file is written.
//   [net] coop_flight_mb  (default 8, 1..64) the ring's size in MiB; the oldest records are overwritten when it is full.
// The channel taps (services/ldn_channel.cpp) record every co-op message sent and received: u32 type (LE) then the payload, cut at 512 bytes.
// Every function is safe to call from any thread, and cheap while the recorder is off.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "observer.h"

namespace nxrt::coop_flight {

constexpr uint32_t kBroadcast = 0xFF;   // net_out's `to` for a message sent to every member

// The recorder's observer; a do-nothing observer while the recorder is off.
cofr::IObserver& obs();
bool on();

// Identity and session (the game layer calls these when the session changes): node 0..7 and whether it is the authority; session = a
// number that changes per session (the game layer passes its own); epoch = world epoch (0 until the world epoch exists).
void set_identity(int node, bool authority);
void set_session(uint32_t session, uint32_t epoch);
void set_frame(uint32_t frame);   // the game's frame counter, once a frame
void meta(const std::string& key, const std::string& value);
void set_schema(std::string json);   // the game's schema: names for categories, marker kinds, record types (FORMAT.md section 5)
void digest_detail(uint8_t category, uint32_t epoch, uint64_t seq, const std::vector<std::pair<uint64_t, uint32_t>>& entries);
void entry_text(uint64_t key, uint32_t value_hash, const std::string& text);

// The channel taps (nxrt/coop_channel.h messages). The recorded bytes are the u32 type id then the payload, cut at 512 bytes in all
// (flagged truncated). A redacted type records its u32 type id and a u32 payload size only. A message to ourselves is net_in from our own node.
void net_out(int to, uint32_t type, const void* payload, size_t size);
void net_in(int from, uint32_t type, const void* payload, size_t size);

// Message types whose payload must never be stored, because flight files travel in bug-report bundles (a save, a name, anything
// personal). The game layer registers them once, before a session starts; later calls replace the set (at most 32 types are kept).
// The set is read without a lock on every tap. The recorded types are also written into the file's meta as "redacted_types", so
// the analyzer knows an 8-byte message was cut on purpose. Records the game layer makes itself through obs() are its own to keep clean.
void redact_types(std::vector<uint32_t> types);

// Writes the ring to <dir>\<utc stamp>-n<node>-<reason>.cofr (reason: cofr::DumpReason). A desync dump is rate limited (8 a run, one
// per 30 s); the others are not. `why` goes into a marker and the log line. Returns the path, or "" when nothing was written.
std::string dump(uint8_t reason, const char* why);
// The crash handler's dump: takes no lock that another thread could hold, best effort. Does nothing when the recorder never started.
void dump_crash();

}  // namespace nxrt::coop_flight

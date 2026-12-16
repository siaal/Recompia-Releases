// SPDX-License-Identifier: GPL-3.0-or-later
// World server: the console's gather-logs. One zip for a bug report with the server's own logs and the logs of every connected player:
// the server asks each one (Logs Request), the client answers with its logs zipped (Logs Bundle, pkp_world_logs_reply.h), and once all
// have answered, or kWaitSeconds passed, a worker thread writes world-logs-<date>-<time>.zip next to the server's log (the world's
// world-server folder): server/... (pkp_world_log_files.h), players/<slot>-<name>/..., and summary.txt (who answered, who did not,
// what was cut). One gather at a time; a player who leaves before answering is listed as such.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/proto/pkp_world_proto.h"

namespace nxrt::games::pkp::world::server::logs {

inline constexpr double kWaitSeconds = 60.0;

struct Player {
    unsigned slot = 0;
    std::string name, uuid;
};

// Starts a gather for these players (the connected ones). Fills *requests with the Request to send to each (same order); the answer
// line for the console. With no players the zip is written at once.
std::string begin(const std::vector<Player>& players, double now_s, std::vector<proto::Logs>* requests);
// A player's Bundle (from the slot it came in on).
void on_bundle(unsigned slot, proto::Logs bundle, double now_s);
// The player in slot left: it will not answer.
void gone(unsigned slot);
// Once a frame: writes the zip when every player answered or the wait ran out; returns console lines (the result, later).
std::vector<std::string> frame(double now_s);

}  // namespace nxrt::games::pkp::world::server::logs

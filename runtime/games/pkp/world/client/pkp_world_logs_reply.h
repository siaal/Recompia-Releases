// SPDX-License-Identifier: GPL-3.0-or-later
// World client: the answer to the server's gather-logs (pkp_world_logs.h on the server). A Logs Request starts a worker thread that reads
// this client's own logs (pkp_world_log_files.h) and zips them under the prefix the server gave; the session layer sends the Bundle
// from its next frame. Reading and zipping tens of MB stays off the game thread.
#pragma once
#include "world/proto/pkp_world_proto.h"

namespace nxrt::games::pkp::world::client::logs_reply {

// A Request from the server.
void on_request(const proto::Logs& request);
// A finished Bundle to send, at most one per call; false when none is ready.
bool take(proto::Logs* bundle);

}  // namespace nxrt::games::pkp::world::client::logs_reply

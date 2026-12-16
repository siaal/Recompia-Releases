// SPDX-License-Identifier: GPL-3.0-or-later
// World server: this process's own log files for a bug report (the console's gather-logs, pkp_world_logs.h and the client's answer,
// pkp_world_logs_reply.h). The open log (nxrt::log_path(), the launcher's --log: server.log or client.log) and the launches before it
// (<log>.prev .. .prev4), each cut to its end, plus the crash, freeze and fatal reports next to the exe when there are any. IPv4
// addresses are masked (a direct-connect client's log names the host's address; the bundle is meant to be posted).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nxrt::games::pkp::world::log_files {

struct File {
    std::string name;   // the name in the zip, under the caller's prefix
    std::string text;
};

// max_open: bytes kept from the end of the open log; max_prev: from the end of each older one. *notes: one line per file cut or not
// readable (shown in the bundle's summary).
std::vector<File> own(size_t max_open, size_t max_prev, std::vector<std::string>* notes);

// Every dotted IPv4 address in text, except loopback, becomes "x.x.x.x".
std::string mask_addresses(const std::string& text);

// A zip in memory of files, each named prefix + name (deflated). False with *why.
bool zip(const std::vector<File>& files, const std::string& prefix, std::vector<uint8_t>* out, std::string* why);

}  // namespace nxrt::games::pkp::world::log_files

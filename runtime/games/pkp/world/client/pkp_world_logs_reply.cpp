// SPDX-License-Identifier: GPL-3.0-or-later
// World client: the answer to the server's gather-logs (pkp_world_logs_reply.h).
#include "world/client/pkp_world_logs_reply.h"

#include <deque>
#include <mutex>
#include <thread>

#include "nxrt/log.h"
#include "world/shared/pkp_world_log_files.h"

namespace nxrt::games::pkp::world::client::logs_reply {
namespace {

using proto::kTag;

constexpr size_t kOpenMax = size_t{16} << 20;   // the open client.log: its end
constexpr size_t kPrevMax = size_t{4} << 20;    // each older one

std::mutex g_mu;
std::deque<proto::Logs> g_ready;
bool g_busy = false;

void work(proto::Logs request) {
    std::vector<std::string> notes;
    const std::vector<log_files::File> files = log_files::own(kOpenMax, kPrevMax, &notes);
    proto::Logs b;
    b.type = proto::LogsType::Bundle;
    b.id = request.id;
    b.prefix = request.prefix;
    std::string why;
    if (!log_files::zip(files, request.prefix, &b.zip, &why)) {
        notes.push_back(why);
        b.zip.clear();
    }
    if (b.zip.size() > proto::kLogsZipMax) {
        notes.push_back("the zip of " + std::to_string(b.zip.size()) + " bytes is over the message limit: not sent");
        b.zip.clear();
    }
    for (const std::string& n : notes) b.note += (b.note.empty() ? "" : "; ") + n;
    NXLOG_I(kTag, "client: logs for gather %u ready: %zu files, %zu bytes zipped%s%s", b.id, files.size(), b.zip.size(),
            b.note.empty() ? "" : "; ", b.note.c_str());
    std::lock_guard<std::mutex> lk(g_mu);
    g_ready.push_back(std::move(b));
    g_busy = false;
}

}  // namespace

void on_request(const proto::Logs& request) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_busy) {
        NXLOG_I(kTag, "client: the server asks for logs (gather %u) while the last ask is still being zipped: this one is skipped", request.id);
        return;
    }
    g_busy = true;
    NXLOG_I(kTag, "client: the server asks for this client's logs (gather %u, under %s): zipping them on a worker", request.id, request.prefix.c_str());
    std::thread(work, request).detach();
}

bool take(proto::Logs* bundle) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_ready.empty()) return false;
    *bundle = std::move(g_ready.front());
    g_ready.pop_front();
    return true;
}

}  // namespace nxrt::games::pkp::world::client::logs_reply

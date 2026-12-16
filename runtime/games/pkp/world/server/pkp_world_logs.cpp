// SPDX-License-Identifier: GPL-3.0-or-later
// World server: the console's gather-logs (pkp_world_logs.h).
#include "world/server/pkp_world_logs.h"

#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "core/pkp_save_files.h"
#include "miniz.h"
#include "nxrt/build_id.h"
#include "nxrt/log.h"
#include "world/shared/pkp_world_log_files.h"

namespace nxrt::games::pkp::world::server::logs {
namespace {

namespace fs = std::filesystem;
using proto::kTag;

constexpr size_t kServerOpenMax = size_t{32} << 20;   // the server's open log: its end
constexpr size_t kServerPrevMax = size_t{8} << 20;    // each older one

struct Answer {
    Player who;
    bool answered = false, left = false;
    double at_s = 0;
    proto::Logs bundle;
};

struct Gather {
    bool on = false;
    uint32_t id = 0;
    double started_s = 0;
    std::map<unsigned, Answer> players;   // by slot
};

Gather g_gather;
uint32_t g_runs = 0;
std::mutex g_mu;                       // the worker's results
std::vector<std::string> g_results;

std::string folder_name(const Player& p) {
    std::string n;
    for (char c : p.name) {
        if (n.size() >= 24) break;
        n += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_';
    }
    if (n.empty()) n = "player";
    return "players/" + std::to_string(p.slot) + "-" + n + "/";
}

std::string stamp() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tm);
    return b;
}

// Worker thread: the server's own files, the players' zips and the summary into one zip next to the server's log.
void write(Gather g, double now_s) {
    std::vector<std::string> notes;
    const std::vector<log_files::File> own = log_files::own(kServerOpenMax, kServerPrevMax, &notes);
    std::string summary = "gather-logs " + std::to_string(g.id) + ", " + stamp() + ", runtime build " + nxrt::runtime_build_id() + "\n";
    summary += "waited " + std::to_string(static_cast<int>(now_s - g.started_s)) + " s for " + std::to_string(g.players.size()) + " players\n\n";
    summary += "server: " + std::to_string(own.size()) + " files\n";
    for (const std::string& n : notes) summary += "  " + n + "\n";

    mz_zip_archive z;
    std::memset(&z, 0, sizeof z);
    std::string err;
    bool ok = mz_zip_writer_init_heap(&z, 0, 8 << 20);
    if (!ok) err = "cannot start the zip";
    for (const log_files::File& f : own) {
        if (!ok) break;
        const std::string name = "server/" + f.name;
        ok = mz_zip_writer_add_mem(&z, name.c_str(), f.text.data(), f.text.size(), MZ_DEFAULT_LEVEL);
        if (!ok) err = "cannot add " + name + ": " + mz_zip_get_error_string(mz_zip_get_last_error(&z));
    }
    int answered = 0;
    for (auto& [slot, a] : g.players) {
        summary += "\nslot " + std::to_string(slot) + " " + a.who.name + " " + a.who.uuid.substr(0, 8) + ": ";
        if (!a.answered) {
            summary += a.left ? "left before answering\n" : "no answer within " + std::to_string(static_cast<int>(kWaitSeconds)) + " s\n";
            continue;
        }
        summary += "answered after " + std::to_string(static_cast<int>(a.at_s - g.started_s)) + " s, " + std::to_string(a.bundle.zip.size()) + " bytes zipped\n";
        if (!a.bundle.note.empty()) summary += "  " + a.bundle.note + "\n";
        mz_zip_archive in;
        std::memset(&in, 0, sizeof in);
        if (a.bundle.zip.empty() || !mz_zip_reader_init_mem(&in, a.bundle.zip.data(), a.bundle.zip.size(), 0)) {
            summary += "  its zip does not open\n";
            continue;
        }
        const std::string prefix = folder_name(a.who);
        int files = 0, skipped = 0;
        for (mz_uint i = 0; ok && i < mz_zip_reader_get_num_files(&in); ++i) {
            char name[512];
            mz_zip_reader_get_filename(&in, i, name, sizeof name);
            // the client put its files under the prefix it was given; anything else (a client of another build) is skipped
            if (std::strncmp(name, prefix.c_str(), prefix.size()) != 0 || std::strstr(name, "..")) {
                ++skipped;
                continue;
            }
            if (mz_zip_writer_add_from_zip_reader(&z, &in, i)) ++files;
            else ++skipped;
        }
        mz_zip_reader_end(&in);
        summary += "  " + std::to_string(files) + " files" + (skipped ? ", " + std::to_string(skipped) + " skipped" : "") + "\n";
        ++answered;
    }
    if (ok) ok = mz_zip_writer_add_mem(&z, "summary.txt", summary.data(), summary.size(), MZ_DEFAULT_LEVEL);
    void* buf = nullptr;
    size_t size = 0;
    if (ok) {
        ok = mz_zip_writer_finalize_heap_archive(&z, &buf, &size);
        if (!ok) err = std::string("cannot finish the zip: ") + mz_zip_get_error_string(mz_zip_get_last_error(&z));
    }
    mz_zip_writer_end(&z);

    std::string line;
    if (ok) {
        const std::string log = log_path();
        const fs::path dir = log.empty() ? fs::current_path() : save_files::from_u8(log).parent_path();
        const fs::path out = dir / ("world-logs-" + stamp() + ".zip");
        std::ofstream f(out, std::ios::binary | std::ios::trunc);
        if (f) f.write(static_cast<const char*>(buf), static_cast<std::streamsize>(size));
        if (f) line = "gather-logs: wrote " + save_files::u8(out) + " (" + std::to_string(size / 1024) + " KB: the server and " +
                      std::to_string(answered) + " of " + std::to_string(g.players.size()) + " players)";
        else line = "gather-logs: FAILED: cannot write " + save_files::u8(out);
    } else {
        line = "gather-logs: FAILED: " + err;
    }
    if (buf) mz_free(buf);
    NXLOG_I(kTag, "logs: %s", line.c_str());
    std::lock_guard<std::mutex> lk(g_mu);
    g_results.push_back(line);
}

void finish(double now_s, const char* why) {
    int answered = 0;
    for (const auto& [slot, a] : g_gather.players) answered += a.answered;
    NXLOG_I(kTag, "logs: gather %u ends (%s): %d of %zu players answered; the zip is written on a worker", g_gather.id, why, answered,
            g_gather.players.size());
    std::thread(write, std::move(g_gather), now_s).detach();
    g_gather = {};
}

bool all_in() {
    for (const auto& [slot, a] : g_gather.players)
        if (!a.answered && !a.left) return false;
    return true;
}

}  // namespace

std::string begin(const std::vector<Player>& players, double now_s, std::vector<proto::Logs>* requests) {
    if (g_gather.on)
        return "gather-logs: one is running already (" + std::to_string(static_cast<int>(now_s - g_gather.started_s)) + " s in); wait for its zip";
    g_gather = {};
    g_gather.on = true;
    g_gather.id = ++g_runs;
    g_gather.started_s = now_s;
    std::string names;
    for (const Player& p : players) {
        Answer a;
        a.who = p;
        g_gather.players[p.slot] = std::move(a);
        proto::Logs r;
        r.type = proto::LogsType::Request;
        r.id = g_gather.id;
        r.prefix = folder_name(p);
        requests->push_back(std::move(r));
        names += (names.empty() ? "" : ", ") + p.name;
    }
    NXLOG_I(kTag, "logs: gather %u starts: asking %zu players (%s)", g_gather.id, players.size(), names.c_str());
    if (players.empty()) {
        finish(now_s, "no players connected");
        return "gather-logs: no players connected; zipping the server's logs";
    }
    return "gather-logs: asked " + std::to_string(players.size()) + " players (" + names + ") for their logs; the zip is written when they answer (at most " +
           std::to_string(static_cast<int>(kWaitSeconds)) + " s)";
}

void on_bundle(unsigned slot, proto::Logs bundle, double now_s) {
    auto it = g_gather.players.find(slot);
    if (!g_gather.on || bundle.id != g_gather.id || it == g_gather.players.end() || it->second.answered) {
        NXLOG_I(kTag, "logs: a bundle for gather %u from slot %u is not awaited (gather %u %s): dropped", bundle.id, slot, g_gather.id,
                g_gather.on ? "running" : "not running");
        return;
    }
    NXLOG_I(kTag, "logs: gather %u: slot %u (%s) answered after %.1f s: %zu bytes zipped%s%s", g_gather.id, slot, it->second.who.name.c_str(),
            now_s - g_gather.started_s, bundle.zip.size(), bundle.note.empty() ? "" : "; ", bundle.note.c_str());
    it->second.answered = true;
    it->second.at_s = now_s;
    it->second.bundle = std::move(bundle);
}

void gone(unsigned slot) {
    auto it = g_gather.players.find(slot);
    if (!g_gather.on || it == g_gather.players.end() || it->second.answered) return;
    it->second.left = true;
    NXLOG_I(kTag, "logs: gather %u: slot %u (%s) left before answering", g_gather.id, slot, it->second.who.name.c_str());
}

std::vector<std::string> frame(double now_s) {
    if (g_gather.on) {
        if (all_in()) finish(now_s, "every player answered");
        else if (now_s - g_gather.started_s >= kWaitSeconds) finish(now_s, "the wait ran out");
    }
    std::lock_guard<std::mutex> lk(g_mu);
    std::vector<std::string> out;
    out.swap(g_results);
    return out;
}

}  // namespace nxrt::games::pkp::world::server::logs

// SPDX-License-Identifier: GPL-3.0-or-later
// The runtime's one co-op flight recorder (nxrt/coop_flight.h) on third_party/coop-flight: config, the channel taps with their redaction
// set, identity and session, and the dump files (naming, the 20-file limit, the log line).
// Lock: State::dump_mu serializes dump files (rename, prune); the recorder has its own lock for the ring. The crash path takes neither.
// The State is created on first use and never freed: a tap or the crash handler can run while the process exits.
#include "nxrt/coop_flight.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>

#include "cofr.h"
#include "nxrt/config.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::coop_flight {
namespace {

namespace fs = std::filesystem;

constexpr size_t kRawBytes = 512;      // bytes of a message kept in a Net record (cofr maxRawBytes): u32 type + payload
constexpr size_t kKeepFiles = 20;      // .cofr files kept in the flight folder
constexpr size_t kMaxRedacted = 32;
constexpr const char* kReasons[] = {"manual", "desync", "crash", "shutdown", "test"};   // cofr::DumpReason order

struct State {
    std::unique_ptr<cofr::Recorder> rec;   // null while [net] coop_flight is off
    std::string dir;                       // "" when the log has no file
    std::atomic<int> node{-1};
    std::atomic<uint32_t> redacted_n{0};
    std::atomic<uint32_t> redacted[kMaxRedacted]{};
    std::mutex dump_mu;
    bool no_dir_logged = false;
};

State* create() {
    auto* s = new State;
    if (!config_get_bool("net", "coop_flight", true)) {
        NXLOG_I("net", "coop flight: off ([net] coop_flight = 0)");
        return s;
    }
    const int64_t mb = std::clamp<int64_t>(config_get_int("net", "coop_flight_mb", 8), 1, 64);
    const std::string log = log_path();
    if (!log.empty()) s->dir = (fs::path(log).parent_path() / "flight").string();
    cofr::Config cfg;
    cfg.ringBytes = static_cast<size_t>(mb) << 20;
    cfg.maxRawBytes = kRawBytes;
    cfg.label = "nxrt";
    cfg.dir = s->dir;
    s->rec = std::make_unique<cofr::Recorder>(std::move(cfg));
    s->rec->setClockSource([] { return qpc::scale(qpc::ticks(), 1000000ull); });
    NXLOG_I("net", "coop flight: recording (%lld MiB ring, messages cut at %zu bytes), files in %s (at most %zu kept)",
            static_cast<long long>(mb), kRawBytes, s->dir.empty() ? "(no log file: no dumps)" : s->dir.c_str(), kKeepFiles);
    return s;
}

std::atomic<State*> g_state{nullptr};

State& state() {
    static State* const s = [] {
        State* p = create();
        g_state.store(p, std::memory_order_release);
        return p;
    }();
    return *s;
}

cofr::IObserver& null_observer() {
    static cofr::IObserver n;
    return n;
}

void put_le32(uint8_t* d, uint32_t x) {
    for (int k = 0; k < 4; ++k) d[k] = static_cast<uint8_t>(x >> (8 * k));
}

bool is_redacted(const State& s, uint32_t type) {
    const uint32_t n = s.redacted_n.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < n; ++i)
        if (s.redacted[i].load(std::memory_order_relaxed) == type) return true;
    return false;
}

void tap(bool out, int peer, uint32_t type, const void* payload, size_t size) {
    State& s = state();
    if (!s.rec) return;
    uint8_t buf[kRawBytes];
    put_le32(buf, type);
    size_t total;   // the message's full length; the recorder keeps the first min(total, kRawBytes) bytes, all of them in buf
    if (is_redacted(s, type)) {
        put_le32(buf + 4, static_cast<uint32_t>(std::min<size_t>(size, 0xFFFFFFFFu)));
        total = 8;
    } else {
        const size_t keep = std::min(size, kRawBytes - 4);
        if (keep) std::memcpy(buf + 4, payload, keep);
        total = 4 + size;
    }
    if (out) s.rec->netOut(static_cast<uint32_t>(peer), buf, total);
    else s.rec->netIn(static_cast<uint32_t>(peer), buf, total);
}

std::string utc_stamp() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%Y%m%dT%H%M%SZ", &tm);
    return b;
}

// Deletes the oldest .cofr files of the folder beyond kKeepFiles.
void prune(const fs::path& dir) {
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->path().extension() != ".cofr") continue;
        const auto t = it->last_write_time(e2);
        if (!e2) files.emplace_back(t, it->path());
    }
    if (files.size() <= kKeepFiles) return;
    std::sort(files.begin(), files.end());
    for (size_t i = 0; i + kKeepFiles < files.size(); ++i) {
        std::error_code e2;
        fs::remove(files[i].second, e2);
        NXLOG_I("net", "coop flight: removed the oldest file %s (more than %zu kept)%s", files[i].second.string().c_str(), kKeepFiles,
                e2 ? ", failed" : "");
    }
}

// Header of a .cofr file (FORMAT.md): dropped records at 32, record count at 40, both u64 LE.
bool read_counts(const std::string& path, uint64_t& records, uint64_t& dropped) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t h[cofr::kHeaderSize];
    const bool ok = std::fread(h, 1, sizeof h, f) == sizeof h;
    std::fclose(f);
    if (!ok) return false;
    dropped = records = 0;
    for (int k = 7; k >= 0; --k) {
        dropped = (dropped << 8) | h[32 + k];
        records = (records << 8) | h[40 + k];
    }
    return true;
}

std::string write_dump(State& s, uint8_t reason, const std::string& why) {
    const uint8_t r = reason < 5 ? reason : cofr::kDumpManual;
    std::string path;
    if (r == cofr::kDumpCrash) {
        path = s.rec->dumpCrash();
    } else if (r == cofr::kDumpDesync) {
        path = s.rec->onDesync(why);
    } else {
        s.rec->marker(cofr::kMarkNote, std::string("dump: ") + kReasons[r] + ": " + why);
        path = s.rec->dumpToDir(r);
    }
    if (path.empty()) {
        const cofr::Recorder::Stats st = s.rec->stats();
        NXLOG_W("net", "coop flight: no file written (%s, %s): rate limit or write failure (%llu failed writes, %llu desync dumps skipped so far)", kReasons[r],
                why.c_str(), static_cast<unsigned long long>(st.dumpFailures), static_cast<unsigned long long>(st.autoDumpsSkipped));
        return {};
    }
    // The recorder names a file by its label and the unix time; ours sort by date and say whose they are.
    const int node = s.node.load(std::memory_order_relaxed);
    const std::string base = utc_stamp() + "-n" + (node >= 0 ? std::to_string(node) : std::string("x")) + "-" + kReasons[r];
    const fs::path dir = fs::path(path).parent_path();
    std::error_code ec;
    fs::path dst = dir / (base + ".cofr");
    for (int i = 2; fs::exists(dst, ec) && i < 100; ++i) dst = dir / (base + "-" + std::to_string(i) + ".cofr");
    fs::rename(path, dst, ec);
    if (!ec) path = dst.string();
    uint64_t records = 0, dropped = 0;
    read_counts(path, records, dropped);
    const std::uintmax_t bytes = fs::file_size(path, ec);
    NXLOG_I("net", "coop flight: wrote %s (%s, %s, %llu bytes, %llu records, dropped %llu)", path.c_str(), kReasons[r], why.c_str(),
            static_cast<unsigned long long>(ec ? 0 : bytes), static_cast<unsigned long long>(records),
            static_cast<unsigned long long>(dropped));
    return path;
}

}  // namespace

cofr::IObserver& obs() {
    State& s = state();
    return s.rec ? static_cast<cofr::IObserver&>(*s.rec) : null_observer();
}

bool on() { return state().rec != nullptr; }

void set_identity(int node, bool authority) {
    State& s = state();
    s.node.store(node, std::memory_order_relaxed);
    if (!s.rec) return;
    s.rec->setIdentity(node >= 0 && node < 0xFF ? static_cast<uint8_t>(node) : cofr::kNoSlot,
                       authority ? cofr::kRoleHost : cofr::kRoleClient);
    NXLOG_I("net", "coop flight: node %d, %s", node, authority ? "authority" : "member");
}

void set_session(uint32_t session, uint32_t epoch) {
    State& s = state();
    if (!s.rec) return;
    s.rec->setSession(session, epoch);
    NXLOG_I("net", "coop flight: session %u, epoch %u", session, epoch);
}

void set_frame(uint32_t frame) {
    State& s = state();
    if (s.rec) s.rec->setFrame(frame);
}

void meta(const std::string& key, const std::string& value) {
    State& s = state();
    if (s.rec) s.rec->meta(key, value);
}

void set_schema(std::string json) {
    State& s = state();
    if (s.rec) s.rec->setSchema(std::move(json));
}

void digest_detail(uint8_t category, uint32_t epoch, uint64_t seq, const std::vector<std::pair<uint64_t, uint32_t>>& entries) {
    State& s = state();
    if (s.rec) s.rec->digestDetail(category, epoch, seq, entries);
}

void entry_text(uint64_t key, uint32_t value_hash, const std::string& text) {
    State& s = state();
    if (s.rec) s.rec->entryText(key, value_hash, text);
}

void net_out(int to, uint32_t type, const void* payload, size_t size) { tap(true, to, type, payload, size); }
void net_in(int from, uint32_t type, const void* payload, size_t size) { tap(false, from, type, payload, size); }

void redact_types(std::vector<uint32_t> types) {
    State& s = state();
    std::sort(types.begin(), types.end());
    types.erase(std::unique(types.begin(), types.end()), types.end());
    if (types.size() > kMaxRedacted) {
        NXLOG_W("net", "coop flight: %zu redacted types given, only the first %zu are kept", types.size(), kMaxRedacted);
        types.resize(kMaxRedacted);
    }
    for (size_t i = 0; i < types.size(); ++i) s.redacted[i].store(types[i], std::memory_order_relaxed);
    s.redacted_n.store(static_cast<uint32_t>(types.size()), std::memory_order_release);
    std::string list;
    for (const uint32_t t : types) list += (list.empty() ? "" : ",") + std::to_string(t);
    NXLOG_I("net", "coop flight: message types recorded without their payload: [%s]", list.c_str());
    if (s.rec) s.rec->meta("redacted_types", list);
}

std::string dump(uint8_t reason, const char* why) {
    State& s = state();
    if (!s.rec) return {};
    const std::string w = why ? why : "";
    if (reason == cofr::kDumpCrash) return s.dir.empty() ? std::string() : write_dump(s, reason, w);
    std::lock_guard<std::mutex> lk(s.dump_mu);
    if (s.dir.empty()) {
        if (!s.no_dir_logged) NXLOG_W("net", "coop flight: no dump (%s): the log has no file, so there is no flight folder", w.c_str());
        s.no_dir_logged = true;
        return {};
    }
    const std::string path = write_dump(s, reason, w);
    if (!path.empty()) prune(fs::path(path).parent_path());
    return path;
}

void dump_crash() {
    State* s = g_state.load(std::memory_order_acquire);
    if (!s || !s->rec || s->dir.empty()) return;
    write_dump(*s, cofr::kDumpCrash, "crash");
    log_flush();
}

}  // namespace nxrt::coop_flight

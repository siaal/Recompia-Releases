// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, test tool: a loopback TCP server (127.0.0.1, port from [test] bridge_port = env NXRT_TEST_BRIDGE_PORT; 0: off) speaking JSON
// lines, for a driver that watches co-op processes (tools/coop-test/run2.py). One request per line:
//   {"id":1,"method":"ping"}   -> {"id":1,"ok":true,"result":{...}}   or   {"id":1,"ok":false,"error":"..."}
// The socket thread only reads and writes lines; each request waits in a queue and runs on the game thread once a frame (a request not
// run within 10 s answers an error: the game thread is not running frames). Methods:
//   ping     frame counter
//   status   node, role (launch), standing, authority, in_session, synced, members, frame
//   stores   every co-op store (pkp_coop_stores.h): {"<Store>":{"readable":bool,"entries":[[key,value],...]}}
//   log      {"text":"..."} writes a marker line to the game's log
// Every start, request (method, result size, time) and error is logged with tag "pkp".
#include "test/pkp_test_bridge.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_coop_stores.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nxrt/config.h"
#include "nxrt/log.h"

#ifdef _WIN32
#include "win_sock.h"
#pragma comment(lib, "ws2_32.lib")
#endif

namespace nxrt::games::pkp {

namespace {

constexpr const char* kTag = "pkp";
constexpr auto kRunTimeout = std::chrono::seconds(10);

struct Req {
    std::string line, method, reply;
    bool ok = false, done = false;
};

struct Bridge {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::shared_ptr<Req>> q;
    std::atomic<bool> on{false}, stop{false};
    std::atomic<uint64_t> frame{0};
    std::thread th;
};
Bridge& bridge() {
    static Bridge b;
    return b;
}

// The value of "key" in a one-line JSON object: a string unescaped, anything else as its raw token ("" when absent).
std::string field(const std::string& s, const char* key) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = s.find(k);
    if (p == std::string::npos || (p = s.find(':', p + k.size())) == std::string::npos) return {};
    for (++p; p < s.size() && s[p] == ' '; ++p) {}
    std::string out;
    if (p < s.size() && s[p] == '"') {
        for (size_t e = p + 1; e < s.size() && s[e] != '"'; ++e) {
            if (s[e] == '\\' && e + 1 < s.size()) ++e;
            out += s[e];
        }
        return out;
    }
    for (; p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ' '; ++p) out += s[p];
    return out;
}

std::string jstr(const std::string& s) {
    std::string out = "\"";
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') out += '\\';
        out += (static_cast<unsigned char>(ch) < 0x20) ? ' ' : ch;
    }
    return out + "\"";
}

const char* b2s(bool v) { return v ? "true" : "false"; }

// Game thread. true: *out is the result object; false: *out is the error text.
bool run(::Ctx* c, const Req& r, std::string* out) {
    if (r.method == "ping") {
        *out = "{\"frame\":" + std::to_string(bridge().frame.load()) + "}";
        return true;
    }
    if (r.method == "status") {
        using namespace coop;
        const link::Standing st = link::standing();
        *out = "{\"node\":" + std::to_string(link::self()) + ",\"role\":\"" + (role() == CoopRole::Host ? "host" : "visit") +
               "\",\"standing\":\"" + link::standing_name(st) + "\",\"authority\":" + b2s(link::is_authority()) +
               ",\"in_session\":" + b2s(link::in_session()) + ",\"synced\":" + b2s(entry::synced()) +
               ",\"members\":" + std::to_string(link::member_count()) + ",\"frame\":" + std::to_string(bridge().frame.load()) + "}";
        return true;
    }
    if (r.method == "stores") {
        namespace st = coop::stores;
        std::string s = "{";
        std::vector<st::Entry> v;
        for (size_t i = 0; i < st::count(); ++i) {
            const bool ok = st::read(c, static_cast<st::Store>(i), v);
            s += std::string(i ? "," : "") + "\"" + st::name(static_cast<st::Store>(i)) + "\":{\"readable\":" + b2s(ok) + ",\"entries\":[";
            for (size_t k = 0; k < v.size(); ++k)
                s += std::string(k ? "," : "") + "[" + std::to_string(v[k].key) + "," + std::to_string(v[k].value) + "]";
            s += "]}";
        }
        *out = s + "}";
        return true;
    }
    if (r.method == "log") {
        const std::string text = field(r.line, "text");
        NXLOG_I(kTag, "Test bridge marker: %s", text.c_str());
        *out = "{}";
        return true;
    }
    *out = "unknown method '" + r.method + "'";
    return false;
}

// Game thread, once a frame.
void game_frame(::Ctx* c) {
    Bridge& b = bridge();
    if (!b.on) return;
    b.frame.fetch_add(1);
    std::deque<std::shared_ptr<Req>> todo;
    {
        std::lock_guard<std::mutex> lk(b.m);
        todo.swap(b.q);
    }
    for (const auto& r : todo) {
        r->ok = run(c, *r, &r->reply);
        std::lock_guard<std::mutex> lk(b.m);
        r->done = true;
        b.cv.notify_all();
    }
}

// Socket thread: one request line -> its reply line (waits for the game thread).
std::string answer(const std::string& line) {
    Bridge& b = bridge();
    auto r = std::make_shared<Req>();
    r->line = line;
    r->method = field(line, "method");
    std::string id = field(line, "id");
    if (id.empty()) id = "null";
    else if (id.find_first_not_of("0123456789-") != std::string::npos) id = jstr(id);
    const auto t0 = std::chrono::steady_clock::now();
    std::string out;
    {
        std::unique_lock<std::mutex> lk(b.m);
        b.q.push_back(r);
        if (!b.cv.wait_for(lk, kRunTimeout, [&] { return r->done || b.stop.load(); }) || !r->done) {
            std::erase(b.q, r);
            NXLOG_E(kTag, "Test bridge: request %s id %s was not run by the game thread within 10 s", r->method.c_str(), id.c_str());
            return "{\"id\":" + id + ",\"ok\":false,\"error\":\"game thread did not run the request\"}";
        }
    }
    const long ms = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    if (r->ok) {
        out = "{\"id\":" + id + ",\"ok\":true,\"result\":" + r->reply + "}";
        NXLOG_I(kTag, "Test bridge: %s id %s ok, result %zu bytes, %ld ms", r->method.c_str(), id.c_str(), r->reply.size(), ms);
    } else {
        out = "{\"id\":" + id + ",\"ok\":false,\"error\":" + jstr(r->reply) + "}";
        NXLOG_W(kTag, "Test bridge: %s id %s refused: %s", r->method.c_str(), id.c_str(), r->reply.c_str());
    }
    return out;
}

#ifdef _WIN32
bool send_all(SOCKET s, const std::string& text) {
    for (size_t off = 0; off < text.size();) {
        const int n = send(s, text.data() + off, static_cast<int>(text.size() - off), 0);
        if (n <= 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
}

void client(SOCKET cs) {
    Bridge& b = bridge();
    std::string buf;
    char tmp[4096];
    while (!b.stop) {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(cs, &rd);
        timeval tv{0, 200000};
        const int ready = select(0, &rd, nullptr, nullptr, &tv);
        if (ready < 0) break;
        if (ready == 0) continue;
        const int n = recv(cs, tmp, sizeof tmp, 0);
        if (n <= 0) break;
        buf.append(tmp, static_cast<size_t>(n));
        for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (!send_all(cs, answer(line) + "\n")) {
                NXLOG_W(kTag, "Test bridge: the client went away while a reply was sent");
                return;
            }
        }
    }
}

void serve(int port) {
    Bridge& b = bridge();
    if (!nxrt::vnet::ensure_winsock()) {
        NXLOG_E(kTag, "Test bridge: Winsock did not start; no bridge");
        return;
    }
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(static_cast<u_short>(port));
    if (ls == INVALID_SOCKET || bind(ls, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(ls, 2) != 0) {
        NXLOG_E(kTag, "Test bridge: cannot listen on 127.0.0.1:%d (Winsock error %d)", port, WSAGetLastError());
        if (ls != INVALID_SOCKET) closesocket(ls);
        return;
    }
    NXLOG_I(kTag, "Test bridge: listening on 127.0.0.1:%d", port);
    b.on = true;
    while (!b.stop) {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(ls, &rd);
        timeval tv{0, 200000};
        if (select(0, &rd, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        NXLOG_I(kTag, "Test bridge: client connected");
        client(cs);
        closesocket(cs);
        NXLOG_I(kTag, "Test bridge: client disconnected");
    }
    b.on = false;
    closesocket(ls);
    NXLOG_I(kTag, "Test bridge: stopped");
}
#endif

void install(const FeatureInstall&) {
    const int port = static_cast<int>(nxrt::config_get_int("test", "bridge_port", 0));
    if (port <= 0 || port > 65535) {
        if (port != 0) NXLOG_E(kTag, "Test bridge: port %d is not valid; no bridge", port);
        return;
    }
#ifdef _WIN32
    bridge().stop = false;
    bridge().th = std::thread(serve, port);
#else
    NXLOG_E(kTag, "Test bridge: only built for Windows; no bridge on port %d", port);
#endif
}

void remove() {
    Bridge& b = bridge();
    b.stop = true;
    b.cv.notify_all();
    if (b.th.joinable()) b.th.join();
    b.on = false;
}

}  // namespace

const Feature kTestBridgeFeature = {.name = "test_bridge", .install = &install, .remove = &remove, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp

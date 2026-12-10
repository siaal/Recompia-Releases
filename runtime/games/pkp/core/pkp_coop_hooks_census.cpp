// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's hook census (pkp_coop_hooks_census.h).
#include "core/pkp_coop_hooks_census.h"

#include <atomic>
#include <cstdio>
#include <string>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::hooks_census {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kWindowSeconds = 300.0;   // between the count lines
constexpr size_t kMaxListed = 64;          // never-fired sites named at an end
constexpr size_t kPerLine = 16;            // names on one line of that list

struct State {
    uint64_t base = 0;
    size_t n = 0;
    size_t installed = 0;
    bool active = false;      // armed: the site check passed, the counts are read
    bool owed = false;        // the end lines have not been written since install or the last join
    double window_start = 0;  // qpc seconds
    Row rows[kMaxSites] = {};
    uint64_t seen[kMaxSites] = {};   // the counts at the last count line
};
State& st() {
    static State s;
    return s;
}

std::atomic<uint64_t> g_fired[kMaxSites];

std::string label(const Row& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "main+0x%llx(%.*s)", static_cast<unsigned long long>(r.at.site), static_cast<int>(r.name.size()),
                  r.name.data());   // a size 0 view prints nothing
    return buf;
}

uint64_t count_of(size_t i) { return g_fired[i].load(std::memory_order_relaxed); }

// The count line; also moves the window on.
void count_line(State& s, const char* head, double now) {
    size_t window = 0, never = 0;
    for (size_t i = 0; i < s.n; ++i) {
        if (!s.rows[i].installed) continue;
        const uint64_t c = count_of(i);
        window += c != s.seen[i];
        never += c == 0;
        s.seen[i] = c;
    }
    if (head) {
        NXLOG_I(kTag, "Co-op hooks: %s: fired %zu of %zu sites in the last %.0f s; never fired since start: %zu", head, window,
                s.installed, now - s.window_start, never);
    } else {
        NXLOG_I(kTag, "Co-op hooks: fired %zu of %zu sites in the last 5 min; never fired since start: %zu", window, s.installed, never);
    }
    s.window_start = now;
}

void never_fired_list(const State& s) {
    size_t never = 0;
    for (size_t i = 0; i < s.n; ++i) never += s.rows[i].installed && count_of(i) == 0;
    if (!never) return;
    NXLOG_I(kTag, "Co-op hooks: %zu sites never fired since start%s", never, never > kMaxListed ? " (the first 64 are named)" : "");
    std::string line;
    size_t shown = 0, on_line = 0;
    for (size_t i = 0; i < s.n && shown < kMaxListed; ++i) {
        if (!s.rows[i].installed || count_of(i) != 0) continue;
        line += (on_line ? " " : "") + label(s.rows[i]);
        ++shown;
        if (++on_line == kPerLine || shown == kMaxListed || shown == never) {
            NXLOG_I(kTag, "Co-op hooks: never fired: %s", line.c_str());
            line.clear();
            on_line = 0;
        }
    }
    if (never > shown) NXLOG_I(kTag, "Co-op hooks: never fired: and %zu more", never - shown);
}

void end_lines(State& s, const char* head) {
    s.owed = false;
    count_line(s, head, qpc::seconds());
    never_fired_list(s);
}

}  // namespace

void install(uint64_t base, const Row* rows, size_t n) {
    State& s = st();
    s = State{};
    for (std::atomic<uint64_t>& c : g_fired) c.store(0, std::memory_order_relaxed);
    s.base = base;
    s.n = n < kMaxSites ? n : kMaxSites;
    for (size_t i = 0; i < s.n; ++i) {
        s.rows[i] = rows[i];
        s.installed += rows[i].installed;
    }
    NXLOG_I(kTag, "Co-op hooks: %zu of %zu installed", s.installed, n);
    if (n > s.n) NXLOG_W(kTag, "Co-op hooks: the census counts %zu sites, %zu more are not counted", s.n, n - s.n);
    for (size_t i = 0; i < s.n; ++i)
        if (!rows[i].installed) NXLOG_W(kTag, "Co-op hooks: not installed: %s (the hook add gave no id)", label(rows[i]).c_str());
    s.owed = true;
}

void report_bad_sites() {
    State& s = st();
    size_t bad = 0;
    for (size_t i = 0; i < s.n; ++i) {
        uint32_t word = 0;
        const Row& r = s.rows[i];
        if (!r.installed || site_ok(s.base, r.at, &word)) continue;
        ++bad;
        NXLOG_W(kTag, "Co-op hooks: site check failed: %s: word %08x, expected %08x%s", label(r).c_str(), word, r.at.word,
                site_missing_from_lift(r.at, word) ? " (the lift has no hook site there)" : "");
    }
    NXLOG_W(kTag, "Co-op hooks: %zu of %zu sites failed the site check; co-op is off", bad, s.installed);
    s.active = false;
    s.owed = false;
}

void armed() {
    State& s = st();
    s.active = true;
    s.window_start = qpc::seconds();
    NXLOG_I(kTag, "Co-op hooks: site check passed for %zu sites; counting fires", s.installed);
}

void fired(size_t index) {
    if (index < kMaxSites) g_fired[index].fetch_add(1, std::memory_order_relaxed);
}

void tick(::Ctx*, bool) {
    State& s = st();
    if (!s.active) return;
    const double now = qpc::seconds();
    if (now - s.window_start >= kWindowSeconds) count_line(s, nullptr, now);
}

void on_session_change(bool joined, bool) {
    State& s = st();
    if (!s.active) return;
    if (joined) s.owed = true;
    else end_lines(s, "session end");
}

void reset() {
    State& s = st();
    if (s.active && s.owed) end_lines(s, "co-op stopped");
    s = State{};
}

}  // namespace nxrt::games::pkp::coop::hooks_census

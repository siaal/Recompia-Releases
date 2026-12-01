// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's refusals (pkp_coop_refuse.h): the rate-limited journal line per reason, the counts and the summaries.
#include "core/pkp_coop_refuse.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/pkp_coop_internal.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::refuse {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kSummaryEvery = 300.0;
constexpr size_t kTextMax = 512;

struct Count {
    uint64_t window = 0;     // since the last summary
    uint64_t session = 0;    // since this process's last session change
    uint64_t quiet = 0;      // left out by the rate since the last line
    double written = -1.0;   // the last line, or < 0 for none yet
};
struct State {
    std::unordered_map<const Reason*, Count> counts;
    std::vector<const Reason*> order;   // first-seen order, so the summaries read the same on every run
    double summarised = 0.0;
};
State& st() {
    static State s;
    return s;
}

std::string who(int node) {
    if (node < 0 || node == wire::kNobody) return {};
    if (node == link::self()) return journal::fmt("n%d (this player)", node);
    return journal::fmt("n%d (%s)", node, notice::name_of(static_cast<uint8_t>(node)).c_str());
}

void record(const Reason& r, int node, const char* fmt, va_list ap) {
    State& s = st();
    auto [it, fresh] = s.counts.try_emplace(&r);
    if (fresh) s.order.push_back(&r);
    Count& n = it->second;
    ++n.window;
    ++n.session;
    const double now = qpc::seconds();
    if (n.written >= 0.0 && r.every > 0.0 && now - n.written < r.every) {
        ++n.quiet;
        return;
    }
    char text[kTextMax];
    std::vsnprintf(text, sizeof text, fmt, ap);
    const std::string for_whom = who(node);
    journal::Rec rec(r.area, r.id);
    rec.in("%s", text);
    if (for_whom.empty()) rec.refused("%s", r.id);
    else rec.refused("%s for %s", r.id, for_whom.c_str());
    if (n.quiet) rec.note("+%llu since %.1f s", static_cast<unsigned long long>(n.quiet), now - n.written);
    n.quiet = 0;
    n.written = now;
}

// The player's line, {0} filled with the node's name (a teammate's stand-in when it is not known).
std::string player_line(const Reason& r, int node) {
    return strings::fmt(base(), r.line, node >= 0 && node < wire::kNobody ? notice::name_of(static_cast<uint8_t>(node))
                                                                         : std::string(strings::get(base(), strings::Str::CoopTeammate)));
}

void summary(const char* when, bool session) {
    State& s = st();
    std::string line;
    for (const Reason* r : s.order) {
        const uint64_t n = session ? s.counts[r].session : s.counts[r].window;
        if (n) line += journal::fmt("%s%s x%llu", line.empty() ? "" : ", ", r->id, static_cast<unsigned long long>(n));
    }
    if (!line.empty()) NXLOG_I(kTag, "Co-op refusals (%s): %s", when, line.c_str());
    for (auto& [r, n] : s.counts) n.window = 0;
}

}  // namespace

void say(const Reason& r, int node, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    record(r, node, fmt, ap);
    va_end(ap);
    if (r.tell == Tell::Player) notice::post(player_line(r, node));
}

void say_now(::Ctx* c, uint8_t slot, const Reason& r, int node, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    record(r, node, fmt, ap);
    va_end(ap);
    if (r.tell == Tell::Player) notice::line(c, slot, player_line(r, node).c_str());
}

void tick() {
    State& s = st();
    const double now = qpc::seconds();
    if (now - s.summarised < kSummaryEvery) return;
    s.summarised = now;
    summary(journal::fmt("%.0f min", kSummaryEvery / 60.0).c_str(), false);
}

void on_session_change(bool joined) {
    State& s = st();
    if (!joined) summary("the session that ended", true);
    s.counts.clear();
    s.order.clear();
    s.summarised = qpc::seconds();
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::refuse

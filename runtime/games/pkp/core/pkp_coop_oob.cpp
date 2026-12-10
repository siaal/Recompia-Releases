// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: a member's writes outside the sync path (pkp_coop_oob.h).
#include "core/pkp_coop_oob.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_effects.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_coop_stores.h"
#include "nxrt/coop_flight.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::oob {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint32_t kEvery = 10;            // frames between two diffs
constexpr uint8_t kLocalWrite = 32, kRecordWrite = 33;
constexpr int kPerMinute = 20;
constexpr double kSummarySeconds = 300.0;
constexpr size_t kStores = 3;
enum Kind { Applied, Record, Local, kKinds };

struct Limiter {
    double start = 0;
    int n = 0, skipped = 0, pending = 0;
    bool allow(double now) {
        if (now - start >= 60.0) {
            start = now;
            n = 0;
            pending = skipped;
            skipped = 0;
        }
        if (n < kPerMinute) {
            ++n;
            return true;
        }
        ++skipped;
        return false;
    }
    int take() {
        const int p = pending;
        pending = 0;
        return p;
    }
};

struct State {
    uint32_t frame = 0;
    bool baseline = true;
    uint32_t epoch = 0;
    uint32_t applied_seen = 0;
    std::vector<stores::Entry> last[kStores];
    std::vector<stores::Entry> now[kStores];
    uint32_t counts[kStores][kKinds] = {};
    Limiter limit[kKinds];
    double summary_at = 0;
};
State& st() {
    static State s;
    return s;
}

// A change worth a record: ContentProgress ignores the low byte moving between 0 and 1.
bool flagged(stores::Store s, uint32_t old, uint32_t now) {
    if (s != stores::Store::ContentProgress) return old != now;
    const uint32_t lo_old = old & 0xff, lo_new = now & 0xff;
    if ((old ^ now) & 0x10300) return true;
    if (lo_old == lo_new) return false;
    return !(lo_old <= 1 && lo_new <= 1);
}

void record(State& s, stores::Store store, uint64_t key, uint32_t old, uint32_t now, bool applied, uint64_t running, double t) {
    const size_t si = static_cast<size_t>(store);
    if (applied) {
        ++s.counts[si][Applied];
        return;
    }
    const Kind kind = running ? Record : Local;
    ++s.counts[si][kind];
    uint8_t p[25];
    const uint8_t sb = static_cast<uint8_t>(store);
    std::memcpy(p, &sb, 1);
    std::memcpy(p + 1, &key, 8);
    std::memcpy(p + 9, &old, 4);
    std::memcpy(p + 13, &now, 4);
    std::memcpy(p + 17, &s.frame, 4);
    if (running) {
        const uint16_t content = static_cast<uint16_t>(running >> 48), index = static_cast<uint16_t>(running >> 32);
        std::memcpy(p + 21, &content, 2);
        std::memcpy(p + 23, &index, 2);
    }
    coop_flight::obs().custom(running ? kRecordWrite : kLocalWrite, p, running ? 25 : 21);
    if (running) effects::capture(store, key, old, now, running, claims::running_gen());
    Limiter& l = s.limit[kind];
    if (!l.allow(t)) return;
    const int skipped = l.take();
    if (running)
        NXLOG_I(kTag, "Co-op oob: record write %s key %llu 0x%x -> 0x%x (claimed record %llx running here)%s%.0d", stores::name(store),
                static_cast<unsigned long long>(key), old, now, static_cast<unsigned long long>(running), skipped ? "; skipped before: " : "",
                skipped);
    else
        NXLOG_W(kTag, "Co-op oob: local write %s key %llu 0x%x -> 0x%x outside sync%s%.0d", stores::name(store),
                static_cast<unsigned long long>(key), old, now, skipped ? "; skipped before: " : "", skipped);
}

void diff(State& s, stores::Store store, bool applied, uint64_t running, double t) {
    const size_t si = static_cast<size_t>(store);
    const auto& a = s.last[si];
    const auto& b = s.now[si];
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        uint64_t key;
        uint32_t old = 0, now = 0;
        if (j >= b.size() || (i < a.size() && a[i].key < b[j].key)) {
            key = a[i].key;
            old = a[i++].value;
        } else if (i >= a.size() || b[j].key < a[i].key) {
            key = b[j].key;
            now = b[j++].value;
        } else {
            key = a[i].key;
            old = a[i++].value;
            now = b[j++].value;
        }
        if (old != now && flagged(store, old, now)) record(s, store, key, old, now, applied, running, t);
    }
}

void summary(State& s, double t) {
    s.summary_at = t;
    for (size_t i = 0; i < kStores; ++i)
        NXLOG_I(kTag, "Co-op oob: last 5 min, %s: applied %u, record writes %u, local writes %u", stores::name(static_cast<stores::Store>(i)),
                s.counts[i][Applied], s.counts[i][Record], s.counts[i][Local]);
    std::memset(s.counts, 0, sizeof s.counts);
}

// One read and diff of the three stores (tick every kEvery frames, sync_now on demand).
void scan(State& s, ::Ctx* c) {
    const double t = qpc::seconds();
    if (s.summary_at == 0) s.summary_at = t;
    bool ok = true;
    for (size_t i = 0; i < kStores && ok; ++i) ok = stores::read(c, static_cast<stores::Store>(i), s.now[i]);
    const uint32_t applied_now = link::from_authority_count();
    if (!ok) {
        s.baseline = true;
        return;
    }
    if (!s.baseline) {
        const bool applied = applied_now != s.applied_seen;
        const uint64_t running = claims::running_key();
        for (size_t i = 0; i < kStores; ++i) diff(s, static_cast<stores::Store>(i), applied, running, t);
    } else {
        NXLOG_I(kTag, "Co-op oob: baseline taken (%zu quest, %zu content, %zu build entries)", s.now[0].size(), s.now[1].size(),
                s.now[2].size());
    }
    s.baseline = false;
    s.applied_seen = applied_now;
    for (size_t i = 0; i < kStores; ++i) s.last[i].swap(s.now[i]);
    if (t - s.summary_at >= kSummarySeconds) summary(s, t);
}

// A member that can diff now: in the session, synced, outside the trip window; the baseline restarts at an area entry.
bool active_now(State& s) {
    const bool active = link::standing() == link::Standing::Member && !entry::in_trip() && entry::synced();
    if (!active || entry::epoch() != s.epoch) {
        s.baseline = true;
        s.epoch = entry::epoch();
    }
    return active;
}

}  // namespace

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!active_now(s) || !in_game) {
        if (!in_game) s.baseline = true;
        return;
    }
    if (++s.frame % kEvery) return;
    scan(s, c);
}

void sync_now(::Ctx* c) {
    State& s = st();
    if (!active_now(s)) return;
    scan(s, c);
}

void on_session_change(bool, bool) {
    State& s = st();
    s.baseline = true;
    s.summary_at = 0;
    std::memset(s.counts, 0, sizeof s.counts);
    for (size_t i = 0; i < kStores; ++i) s.last[i].clear();
}

}  // namespace nxrt::games::pkp::coop::oob
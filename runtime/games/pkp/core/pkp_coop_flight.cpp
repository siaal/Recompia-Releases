// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's flight recorder part (pkp_coop_flight.h).
#include "core/pkp_coop_flight.h"

#include <random>
#include <string>
#include <utility>
#include <vector>

#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_stores.h"
#include "core/pkp_coop_wire.h"
#include "nxrt/coop_flight.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::flight {

namespace {

namespace cf = nxrt::coop_flight;

constexpr double kDigestEvery = 30.0;
constexpr uint8_t kIntentType = 34, kClaimType = 35, kRepairType = 36;
constexpr uint8_t kEffectMode = 0xFE;   // a repair record's mode: a member's record effect the authority has no applier for
constexpr double kRepairWindow = 60.0;
constexpr unsigned kRepairLines = 30;   // repair lines written per window, the rest counted

const char kSchema[] =
#include "core/pkp_coop_flight_schema.inc"
    ;

struct State {
    bool active = false;
    uint32_t frame = 0;
    uint64_t round = 0;
    double next_digest = 0;
    std::vector<stores::Entry> entries;
    double window_at = 0;
    unsigned repairs = 0, lines = 0, skipped = 0;   // this window's repairs, lines written, lines held back
};

State& st() {
    static State s;
    return s;
}

struct Buf {   // little-endian payload
    std::vector<uint8_t> b;
    Buf& u8(uint8_t v) { b.push_back(v); return *this; }
    Buf& u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); return *this; }
    Buf& u64(uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); return *this; }
    void send(uint8_t type) const { cf::obs().custom(type, b.data(), b.size()); }
};

uint64_t fnv64(const std::vector<stores::Entry>& es) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v, int n) { for (int i = 0; i < n; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 1099511628211ull; };
    for (const stores::Entry& e : es) {
        mix(e.key, 8);
        mix(e.value, 4);
    }
    return h;
}

// Every kRepairWindow s: the repair count of the window as one line (in a session), then a new window.
void roll(double now) {
    State& s = st();
    if (s.window_at == 0) s.window_at = now;
    if (now - s.window_at < kRepairWindow) return;
    if (s.active && link::in_session()) {
        if (s.repairs)
            NXLOG_I("pkp", "Co-op repair: %u repairs last minute (%u lines held back by the rate limit)", s.repairs, s.skipped);
        else
            NXLOG_I("pkp", "Co-op repair: copies match (no repair in the last minute)");
    }
    s.window_at = now;
    s.repairs = s.lines = s.skipped = 0;
}

}  // namespace

void on_session_change(bool joined, bool authority) {
    State& s = st();
    if (!joined) {
        if (s.active) cf::obs().marker(cofr::kMarkNote, "session end");
        s.active = false;
        return;
    }
    std::random_device rd;
    const uint32_t session = rd();
    cf::set_identity(link::self(), authority);
    cf::set_session(session, 0);
    cf::redact_types({static_cast<uint32_t>(wire::Type::MemberName), static_cast<uint32_t>(wire::Type::Purchase),
                      static_cast<uint32_t>(wire::Type::PurchaseLog), static_cast<uint32_t>(wire::Type::SaveHave),
                      static_cast<uint32_t>(wire::Type::SaveOffer), static_cast<uint32_t>(wire::Type::SaveChunk)});
    cf::set_schema(kSchema);
    cf::obs().marker(cofr::kMarkNote, "session start");
    s.active = true;
    s.round = 0;
    s.next_digest = qpc::seconds() + kDigestEvery;
    NXLOG_I("pkp", "Co-op flight: session %08x as node %d%s", session, static_cast<int>(link::self()), authority ? " (authority)" : "");
    NXLOG_I("pkp",
            "Co-op prototype: rules \"%s\", wire %u, flight %s, oob, stores 3, slow reconcile 120 s, waits: fade 6/30 s + generic 20 s, talk 300 s, "
            "escort 120/600 s, departure 180 s, trip chain 240 s, scene hold 300 s, record claim 600 s, polls log-only; epochs %u; effects on",
            kCoopRules, static_cast<unsigned>(wire::kVersion), cf::on() ? "on" : "off", epoch::world());
}

void on_member(int node, bool joined) {
    cf::obs().marker(joined ? cofr::kMarkJoin : cofr::kMarkLeave, "node " + std::to_string(node));
}

void tick(::Ctx* c, bool) {
    State& s = st();
    cf::set_frame(++s.frame);
    if (!s.active || !link::in_session()) return;
    const double now = qpc::seconds();
    roll(now);
    if (now < s.next_digest) return;
    s.next_digest = now + kDigestEvery;
    ++s.round;
    for (size_t i = 0; i < stores::count(); ++i) {
        const auto store = static_cast<stores::Store>(i);
        if (!stores::read(c, store, s.entries)) continue;
        cofr::DigestEvent d;
        d.category = stores::category(store);
        d.seq = s.round;
        d.hash = fnv64(s.entries);
        d.itemCount = static_cast<uint32_t>(s.entries.size());
        cf::obs().digest(d);
        std::vector<std::pair<uint64_t, uint32_t>> keys;
        keys.reserve(s.entries.size());
        for (const stores::Entry& e : s.entries) keys.emplace_back(e.key, e.value);
        cf::digest_detail(d.category, 0, s.round, keys);
    }
}

void intent(uint8_t kind, uint32_t seq, uint8_t phase, uint8_t verdict) {
    Buf().u8(kind).u32(seq).u8(phase).u8(verdict).send(kIntentType);
}

void claim(uint8_t lease_kind, uint64_t key, int owner, uint8_t op, double ttl_s) {
    Buf().u8(lease_kind).u64(key).u8(static_cast<uint8_t>(owner)).u8(op).u32(static_cast<uint32_t>(ttl_s * 1000.0)).send(kClaimType);
}

void repair(uint8_t domain, const std::string& what, uint64_t key, uint32_t host, uint32_t member, uint8_t mode) {
    State& s = st();
    roll(qpc::seconds());
    ++s.repairs;
    Buf().u8(domain).u64(key).u32(host).u32(member).u8(mode).send(kRepairType);
    if (s.lines < kRepairLines) {
        ++s.lines;
        NXLOG_I("pkp", "Co-op repair: %s key %llu host 0x%x member 0x%x", what.c_str(), static_cast<unsigned long long>(key), host, member);
    } else {
        ++s.skipped;
    }
}

void effect_unapplied(uint8_t store_category, uint64_t key, uint32_t host, uint32_t member) {
    Buf().u8(store_category).u64(key).u32(host).u32(member).u8(kEffectMode).send(kRepairType);
}

void mismatch(uint8_t domain, const char* name, uint32_t host_hash, uint32_t host_count, uint32_t here_hash, uint32_t here_count) {
    cofr::DigestEvent d;
    d.category = domain;
    d.seq = st().round;
    d.hash = here_hash;
    d.itemCount = here_count;
    cf::obs().digest(d);
    d.hash = host_hash;
    d.itemCount = host_count;
    cf::obs().digest(d, cofr::kFlagDerived);
    cf::dump(cofr::kDumpDesync, (std::string(name) + " mismatch").c_str());
}

}  // namespace nxrt::games::pkp::coop::flight
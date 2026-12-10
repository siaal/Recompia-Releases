// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: a member's capture and send of a claimed record's effects (pkp_coop_effects.h).
#include "core/pkp_coop_effects.h"

#include <algorithm>
#include <vector>

#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_internal.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::effects {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kSendEvery = 2.0;
constexpr size_t kPerMessage = 64;    // items in one RecordEffects
constexpr size_t kPendingMax = 512;   // items kept for one claim between two sends

struct Item {
    uint8_t store;
    uint64_t key;
    uint32_t old_value, new_value;
};

struct Batch {
    uint64_t claim = 0;
    uint32_t gen = 0;
    std::vector<Item> items;
    double sent_at = 0;    // the last send (the batch's first capture before any)
    uint32_t sent = 0;     // items sent for this claim so far
    uint32_t dropped = 0;  // captured with the batch full
};

struct State {
    std::vector<Batch> batches;
};
State& st() {
    static State s;
    return s;
}

Batch* find(uint64_t claim) {
    for (Batch& b : st().batches)
        if (b.claim == claim) return &b;
    return nullptr;
}

void send(Batch& b, const char* why) {
    const size_t n = b.items.size();
    size_t at = 0, messages = 0;
    while (at < n) {
        const size_t take = std::min(kPerMessage, n - at);
        wire::Writer w(link::self());
        w.u64(b.claim).u32(b.gen).u32(epoch::world()).u16(static_cast<uint16_t>(take));
        for (size_t i = at; i < at + take; ++i) w.u8(b.items[i].store).u64(b.items[i].key).u32(b.items[i].old_value).u32(b.items[i].new_value);
        if (!link::to_authority(wire::Type::RecordEffects, w.take()))
            NXLOG_W(kTag, "Co-op effects: claim %s: a RecordEffects of %zu effect(s) was not sent (no channel to the authority now)",
                    claims::record_name(b.claim).c_str(), take);
        at += take;
        ++messages;
    }
    b.sent += static_cast<uint32_t>(n);
    NXLOG_I(kTag, "Co-op effects: batch sent: claim %s (key 0x%llx) gen %u epoch %u, %zu effect(s) in %zu message(s) (%s; %u sent for this claim)",
            claims::record_name(b.claim).c_str(), static_cast<unsigned long long>(b.claim), b.gen, epoch::world(), n, messages, why, b.sent);
    b.items.clear();
    b.sent_at = qpc::seconds();
}

}  // namespace

void capture(stores::Store store, uint64_t key, uint32_t old_value, uint32_t new_value, uint64_t claim, uint32_t gen) {
    Batch* b = find(claim);
    if (b && b->gen != gen) {
        NXLOG_W(kTag, "Co-op effects: claim %s: generation %u -> %u while %zu effect(s) wait: they go out under the old one",
                claims::record_name(claim).c_str(), b->gen, gen, b->items.size());
        send(*b, "the claim's generation changed");
        b->gen = gen;
    }
    if (!b) {
        st().batches.push_back(Batch{claim, gen, {}, qpc::seconds(), 0, 0});
        b = &st().batches.back();
    }
    if (b->items.size() >= kPendingMax) {
        if (!b->dropped++)
            NXLOG_W(kTag, "Co-op effects: claim %s: %zu effects wait unsent: further ones are dropped (counted)",
                    claims::record_name(claim).c_str(), b->items.size());
        return;
    }
    b->items.push_back(Item{static_cast<uint8_t>(store), key, old_value, new_value});
    NXLOG_I(kTag, "Co-op effects: captured %s key %llu 0x%x -> 0x%x in claim %s (gen %u); %zu waiting", stores::name(store),
            static_cast<unsigned long long>(key), old_value, new_value, claims::record_name(claim).c_str(), gen, b->items.size());
}

void flush(uint64_t claim, uint32_t gen, const char* why) {
    State& s = st();
    const auto it = std::find_if(s.batches.begin(), s.batches.end(), [claim](const Batch& b) { return b.claim == claim; });
    if (it == s.batches.end()) {
        NXLOG_I(kTag, "Co-op effects: claim %s (gen %u) %s: no effects were captured for it", claims::record_name(claim).c_str(), gen, why);
        return;
    }
    if (it->gen != gen && gen) {
        NXLOG_W(kTag, "Co-op effects: claim %s: its end carries gen %u, its effects were captured at gen %u: sent under the latter",
                claims::record_name(claim).c_str(), gen, it->gen);
    }
    if (it->items.empty())
        NXLOG_I(kTag, "Co-op effects: claim %s (gen %u) %s: nothing waits to send (%u sent for it, %u dropped)",
                claims::record_name(claim).c_str(), it->gen, why, it->sent, it->dropped);
    else
        send(*it, why);
    if (it->dropped) NXLOG_W(kTag, "Co-op effects: claim %s: %u effect(s) were dropped, the batch was full", claims::record_name(claim).c_str(), it->dropped);
    s.batches.erase(it);
}

void tick() {
    State& s = st();
    if (s.batches.empty()) return;
    if (!link::in_session() || link::is_authority()) {
        NXLOG_I(kTag, "Co-op effects: %zu batch(es) dropped: this process is not a member of a session", s.batches.size());
        s.batches.clear();
        return;
    }
    const double now = qpc::seconds();
    for (Batch& b : s.batches)
        if (!b.items.empty() && now - b.sent_at >= kSendEvery) send(b, "the claim still runs");
}

void on_session_change(bool, bool) {
    State& s = st();
    if (!s.batches.empty()) NXLOG_I(kTag, "Co-op effects: session change: %zu batch(es) dropped", s.batches.size());
    s.batches.clear();
}

}  // namespace nxrt::games::pkp::coop::effects

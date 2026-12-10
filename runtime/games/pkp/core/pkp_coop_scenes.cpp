// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's scene holds (pkp_coop_internal.h): which characters another member's running event (a scene) holds.
// Link Play gives an event's characters to the process that plays it (0x476100 takes them); a scene queued on another process
// meanwhile is refused at its start (pkp_coop_contents.cpp waits for it). The holder's reason is not in the game's shared state, so
// every process shares its own: the talk-lock keys (pkp_coop_talk.cpp) of the characters its event runners' events list, while a
// runner is in states 1..5 (past its start, to its callback; a start that aborts goes 0 to 6 and is not sent). Sent on a change,
// again when a member joins; a leaver's set is dropped. Each key goes with its u16 actor id, and the set with the sender's Link Play
// index: on the authority a member's set is its claim on those characters (pkp_coop_charown.h), so the game's owner byte names the
// member while its event runs, and its talk-end entries
// are taken by the host's apply.
//   ER = [main+0x35650f8], slot * 0x2010: u32 +8 the state, u16 +0x10 the event, +0x1a88 the u16 actor ids, +0x1a90 their count
#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::scenes {

namespace {

constexpr uint64_t kRunners = 0x35650f8, kRunnerSize = 0x2010;
constexpr uint64_t kRunNow = 8, kRunEvent = 0x10, kRunActors = 0x1a88, kRunActorCount = 0x1a90;
constexpr uint32_t kSlots = 2;
constexpr uint32_t kFirstHeld = 1, kLastHeld = 5;   // wait .. callback; 0 is the start, 6.. end it
constexpr const char* kTag = "pkp";
constexpr size_t kMaxKeys = 16;
// A member: a character its event let go stays in the set kLingerFrames more frames, and while a talk-end record of it is kept back in
// the Link Play queue (pkp_coop_linkqueue.cpp): the event's record is built at the chain's end (0x480b60, after state 5), and the host
// frees the owner byte kClearAfter after the set drops it, so a record still to come was dropped whole by the host's owner test.
constexpr int kLingerFrames = 10;
// A non-empty set is sent again every kBeat, and a node's set not heard for kHoldTtl is gone: the talk claim's rule (6 s), for a
// process whose game thread hangs while its channel stays up (the only way a set goes stale on a reliable channel: before, its
// characters stayed held for every other player, and a lost scene waited contents' 180 s kForceAfter for them).
constexpr double kBeat = 2.0, kHoldTtl = 8.0;
constexpr double kStuckMax = 300.0;   // the same runner events and states this long: the set stops being sent (the others' ttl drops it)
constexpr refuse::Reason kCut{"scenes.holds_cut", journal::Area::Event, 30.0};

struct Held {
    uint32_t key;
    uint16_t actor;
    bool operator==(const Held&) const = default;
};

struct State {
    uint64_t sign = 0;                                       // the runners' (event, busy) last looked at
    std::vector<Held> mine;                                  // the characters last sent
    std::vector<std::pair<Held, int>> ending;                // a member: let go by its event, kept in the set a while (kLingerFrames)
    std::unordered_map<uint8_t, std::vector<Held>> others;   // node -> the characters its scenes hold
    std::unordered_map<uint8_t, double> heard;               // node -> when its set last came
    double sent_at = 0;
    uint64_t seen = 0;       // the runners' (event, state) last looked at, for the stuck cap
    double seen_at = 0;      // when it last changed
    bool stuck = false;      // the set is no longer beaten
    double ticked = 0;   // the last tick that looked at the others' sets
};
State& st() {
    static State s;
    return s;
}

void send(const std::vector<Held>& keys) {
    wire::Writer w(link::self());
    w.u8(charown::own_index()).u8(static_cast<uint8_t>(keys.size()));
    for (const Held& k : keys) w.u32(k.key).u16(k.actor);
    link::share(wire::Type::SceneHolds, w.take());
    st().sent_at = qpc::seconds();
}

// Every node's set not heard for kHoldTtl is dropped (on the authority its owner bytes are let go).
void expire(double now) {
    State& s = st();
    if (now - s.ticked > 1.0)   // this process stalled (a load, its trip window: held routes wait): the others' beats wait too
        for (auto& [node, at] : s.heard) at = std::max(at, now);
    s.ticked = now;
    for (auto it = s.others.begin(); it != s.others.end();) {
        const auto h = s.heard.find(it->first);
        if (h != s.heard.end() && now - h->second <= kHoldTtl) {
            ++it;
            continue;
        }
        NXLOG_W(kTag, "Co-op scenes: node %u's scene holds (%zu characters) not heard for %.0f s: dropped", it->first, it->second.size(),
                h == s.heard.end() ? kHoldTtl : now - h->second);
        if (link::is_authority())
            for (const Held& held : it->second) charown::let_go(it->first, held.key, charown::Cause::Scene, "its holds stopped coming");
        s.heard.erase(it->first);
        it = s.others.erase(it);
    }
}

bool has(const std::vector<Held>& v, uint32_t key) {
    return std::find_if(v.begin(), v.end(), [key](const Held& h) { return h.key == key; }) != v.end();
}

}  // namespace

void tick(::Ctx* c) {
    State& s = st();
    if (!c || !link::in_session()) {
        s.sign = 0;
        s.mine.clear();
        s.ending.clear();
        s.stuck = false;
        return;
    }
    const double at = qpc::seconds();
    expire(at);
    const uint64_t got = base() + kRunners;
    const uint64_t er = guest::ok(got, 8) ? guest::rd<uint64_t>(got) : 0;
    if (er && guest::ok(er + kSlots * kRunnerSize - 8, 8)) {
        uint64_t full = 0;
        for (uint32_t slot = 0; slot < kSlots; ++slot) {
            const uint64_t run = er + slot * kRunnerSize;
            full = full * 0x9e3779b97f4a7c15ull + (static_cast<uint64_t>(guest::rd<uint32_t>(run + kRunNow)) << 16 | guest::rd<uint16_t>(run + kRunEvent));
        }
        if (full != s.seen) {
            s.seen = full;
            s.seen_at = at;
            if (s.stuck) {
                s.stuck = false;
                NXLOG_I(kTag, "Co-op scenes: runners moved again after the stuck cut (slot 0 event %u state %u): scene holds (%zu characters) are sent again",
                        guest::rd<uint16_t>(er + kRunEvent), guest::rd<uint32_t>(er + kRunNow), s.mine.size());
                if (!s.mine.empty()) send(s.mine);
            }
        } else if (!s.stuck && !s.mine.empty() && at - s.seen_at >= kStuckMax) {
            s.stuck = true;
            NXLOG_W(kTag, "Co-op scenes: scene hold of %zu characters stuck %.0f s with the same runner events and states (slot 0 event %u state %u): no longer sent",
                    s.mine.size(), at - s.seen_at, guest::rd<uint16_t>(er + kRunEvent), guest::rd<uint32_t>(er + kRunNow));
        }
    }
    if (!s.mine.empty() && !s.stuck && at - s.sent_at >= kBeat) send(s.mine);   // the beat
    if (!er || !guest::ok(er + kSlots * kRunnerSize - 8, 8)) return;
    uint64_t sign = 0;
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        const uint64_t run = er + slot * kRunnerSize;
        const uint32_t now = guest::rd<uint32_t>(run + kRunNow);
        const bool busy = now >= kFirstHeld && now <= kLastHeld;
        sign = sign << 32 | (busy ? 0x10000u | guest::rd<uint16_t>(run + kRunEvent) : 0);
    }
    if (sign == s.sign && s.ending.empty()) return;
    s.sign = sign;
    std::vector<Held> keys;
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        const uint64_t run = er + slot * kRunnerSize;
        const uint32_t now = guest::rd<uint32_t>(run + kRunNow);
        if (now < kFirstHeld || now > kLastHeld) continue;
        const uint64_t list = guest::rd<uint64_t>(run + kRunActors), count = guest::rd<uint64_t>(run + kRunActorCount);
        if (count > 64 || (count && !guest::ok(list, count * 2))) {
            refuse::say(kCut, -1, "runner %u (event %u) names %llu characters (list 0x%llx): its holds are not sent", slot, guest::rd<uint16_t>(run + kRunEvent),
                        static_cast<unsigned long long>(count), static_cast<unsigned long long>(list));
            continue;
        }
        for (uint64_t i = 0; i < count; ++i) {
            const uint16_t actor = guest::rd<uint16_t>(list + i * 2);
            const uint32_t kind = actor >> 12u;
            if (kind < 2 || kind > 4) continue;   // players and empty entries
            const uint32_t key = talk::character_key(c, list + i * 2);
            if (!key || has(keys, key)) continue;
            if (keys.size() >= kMaxKeys) {
                refuse::say(kCut, -1, "runner %u (event %u) holds more than %zu characters: the rest are not sent", slot, guest::rd<uint16_t>(run + kRunEvent), kMaxKeys);
                break;
            }
            keys.push_back(Held{key, actor});
        }
    }
    if (!link::is_authority()) {
        for (const Held& h : s.mine)
            if (!has(keys, h.key) && std::none_of(s.ending.begin(), s.ending.end(), [&](const auto& e) { return e.first.key == h.key; }))
                s.ending.emplace_back(h, 0);
        for (size_t i = 0; i < s.ending.size();) {
            auto& [h, frames] = s.ending[i];
            const bool kept = linkqueue::kept_talk_end(h.actor);
            if (has(keys, h.key) || (++frames >= kLingerFrames && !kept)) {
                if (!has(keys, h.key))
                    NXLOG_I(kTag, "Co-op scenes: character 0x%08x (actor 0x%04x) let go %d frames after its event%s", h.key, h.actor, frames,
                            frames > kLingerFrames ? " (its talk-end record was kept back until now)" : "");
                s.ending.erase(s.ending.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (keys.size() < kMaxKeys) keys.push_back(h);
            ++i;
        }
    }
    if (keys == s.mine) return;
    NXLOG_I(kTag, "Co-op scenes: hold set %zu -> %zu characters (runner 0 event %u state %u); stuck cap %.0f s starts", s.mine.size(), keys.size(),
            guest::rd<uint16_t>(er + kRunEvent), guest::rd<uint32_t>(er + kRunNow), kStuckMax);
    s.mine = keys;
    send(keys);
}

void on_holds_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    State& s = st();
    const uint8_t index = r.u8();
    const uint8_t n = r.u8();
    std::vector<Held> keys;
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        const uint32_t key = r.u32();
        keys.push_back(Held{key, r.u16()});
    }
    if (!r.ok() || origin == link::self()) return;
    s.heard[origin] = qpc::seconds();
    if (link::is_authority()) {   // the member's claim on its event's characters: the game's owner byte follows it
        charown::learn_index(origin, index, "scene holds");
        const auto was = s.others.find(origin);
        if (was != s.others.end())
            for (const Held& h : was->second)
                if (!has(keys, h.key)) charown::let_go(origin, h.key, charown::Cause::Scene, "event ended");
        for (const Held& h : keys) charown::hold(origin, h.key, h.actor, charown::Cause::Scene);
    }
    if (keys.empty()) {
        s.others.erase(origin);
        s.heard.erase(origin);
    } else {
        s.others[origin] = std::move(keys);
    }
}

void on_member(int node, bool joined, bool self) {
    State& s = st();
    if (self) {
        s.others.clear();
        s.heard.clear();
        s.sign = 0;
        s.mine.clear();
        s.ending.clear();
        return;
    }
    if (!joined) {
        s.others.erase(static_cast<uint8_t>(node));
        s.heard.erase(static_cast<uint8_t>(node));
    }
    else if (!s.mine.empty()) send(s.mine);   // the newcomer learns what this process's scenes hold
}

int holder_elsewhere(uint32_t key) {
    if (!key) return -1;
    for (const auto& [node, keys] : st().others)
        if (has(keys, key)) return node;
    return -1;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::scenes

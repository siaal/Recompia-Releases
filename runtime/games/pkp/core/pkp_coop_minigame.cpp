// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the game's minigame state watched (pkp_coop_minigame.h).
#include "core/pkp_coop_minigame.h"

#include <cstring>
#include <string>

#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::minigame {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kMinInterval = 0.5;

constexpr uint64_t kMinigameRef = 0x3483b90;     // **(main+this): the minigame state X
constexpr uint64_t kKindsA = 0x220;              // X + : u8 [2], the +0x10 half's kinds
constexpr uint64_t kKindsB = 0x350;              // X + : u8 [2], the +0x240 half's kinds
constexpr uint64_t kResult = 0x510;              // X + : u8 [2], written by 0xd8360 from a kind 4 / 5 poll's end
constexpr uint64_t kRunning = 0xd7818;           // (X) -> 1 the +0x240 half runs a game, 0xff neither
constexpr uint64_t kInMinigame = 0x16918;        // (X, member index) -> bool
constexpr uint64_t kOwnSlot = 0xb3381;           // NM + : u8 this player's member index
constexpr uint64_t kSneakingSave = 0x6bec06;     // R + : m_SneakingSaveParam
constexpr uint64_t kSneakingVisitor = 0x1718602; // R + : the visitor's copy
constexpr uint32_t kSaveBytes = 8;

struct Snap {
    bool seen = false;
    uint8_t kinds_a[2] = {}, kinds_b[2] = {}, result[2] = {};
    uint8_t save[kSaveBytes] = {}, visitor[kSaveBytes] = {};
    bool operator==(const Snap& o) const {
        return seen == o.seen && !std::memcmp(kinds_a, o.kinds_a, 2) && !std::memcmp(kinds_b, o.kinds_b, 2) &&
               !std::memcmp(result, o.result, 2) && !std::memcmp(save, o.save, kSaveBytes) && !std::memcmp(visitor, o.visitor, kSaveBytes);
    }
};

struct State {
    Snap last;
    bool logged = false;   // a line was written this session (the first one says "session start")
    double at = 0;
};
State& st() {
    static State s;
    return s;
}

uint64_t minigame_state() {
    const uint64_t ref = guest::rd<uint64_t>(base() + kMinigameRef);
    const uint64_t x = guest::ok(ref, 8) ? guest::rd<uint64_t>(ref) : 0;
    return guest::ok(x, kResult + 2) ? x : 0;
}

uint8_t own_slot() {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    return guest::ok(nm, kOwnSlot + 1) ? guest::rd<uint8_t>(nm + kOwnSlot) : 0xff;
}

std::string hex(const uint8_t* b, uint32_t n) {
    std::string s;
    for (uint32_t i = 0; i < n; ++i) s += journal::fmt("%02x", b[i]);
    return s;
}

Snap read(uint64_t x) {
    Snap s;
    s.seen = true;
    for (int i = 0; i < 2; ++i) {
        s.kinds_a[i] = guest::rd<uint8_t>(x + kKindsA + i);
        s.kinds_b[i] = guest::rd<uint8_t>(x + kKindsB + i);
        s.result[i] = guest::rd<uint8_t>(x + kResult + i);
    }
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    if (guest::ok(r + kSneakingVisitor, kSaveBytes) && guest::ok(r + kSneakingSave, kSaveBytes))
        for (uint32_t i = 0; i < kSaveBytes; ++i) {
            s.save[i] = guest::rd<uint8_t>(r + kSneakingSave + i);
            s.visitor[i] = guest::rd<uint8_t>(r + kSneakingVisitor + i);
        }
    return s;
}

}  // namespace

void tick(::Ctx* c) {
    State& s = st();
    if (!link::in_session()) {
        s = State{};
        return;
    }
    const double now = qpc::seconds();
    if (s.logged && now - s.at < kMinInterval) return;
    const uint64_t x = minigame_state();
    if (!x) return;
    const Snap cur = read(x);
    if (cur == s.last) return;
    const uint8_t own = own_slot();
    const uint64_t running = guest::call(c, base() + kRunning, x, 0, 0, 0, 0, guest::scratch(c)) & 0xff;
    const bool in_game = own < layout::kMemberCount && (guest::call(c, base() + kInMinigame, x, own, 0, 0, 0, guest::scratch(c)) & 1);
    NXLOG_I(kTag, "Co-op minigame: %s (%s, own index %u): kinds +0x220 %u/%u, +0x350 %u/%u, +0x510 %u/%u, 0xd7818 %llu (%s), this player "
                  "in a minigame (0x16918) %d; Sneaking save %s, visitor %s",
            s.logged ? "state changed" : "session start", link::is_authority() ? "authority" : "member", own, cur.kinds_a[0], cur.kinds_a[1],
            cur.kinds_b[0], cur.kinds_b[1], cur.result[0], cur.result[1], static_cast<unsigned long long>(running),
            running == 1 ? "a game runs" : running == 0xff ? "no game runs" : "other", in_game ? 1 : 0, hex(cur.save, kSaveBytes).c_str(),
            hex(cur.visitor, kSaveBytes).c_str());
    s.last = cur;
    s.logged = true;
    s.at = now;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::minigame

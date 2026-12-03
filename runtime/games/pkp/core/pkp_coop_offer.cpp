// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's follow offer census (pkp_coop_internal.h offer): log lines only, no answer is changed. RE: modding-docs
// coop-v2/FOLLOW-OFFER-RE.md.
//
// Why: a host and its group reported that no creature ever offered to come along to the next area, where another group gets that
// talk. Its likely gate is talk condition 0x4e (0x4d2f98, talk table slot 77, tail 0x3ba100), which every process evaluates for its
// own player's talk. Its terms, in the game's order (f_71004d2f98 in the lift); the offer needs each as shown:
//   0x1145ac() 1      ability 92 and m_effectCommandSaveData flag bit 2 (R + 0x972ba8) clear
//   0x114524() 1      the current stage's town ability (stage 1..5: 86, 87, 88, 89, 151; above 5 true)
//   0xb62e4() 0       the game state's session byte GM+0x90 bit 3
//   [[0x3565138]] bit 2 clear
//   GM+0x18 not 5     the stage the player is in
//   0xb530c(GM) 0     GM+0x98 set, then the local player's vt+0x148
//   0x4da0e0() 0      party list 9 (the story's followers) empty
//   0x267c4(obj, 0xff) 0, obj = [[0x3483b90]]
// then per creature (x1 of the condition, not read here): 0x286d68 0, 0x286c48 0 (not a special one), 0x286f18 1, and 0x2821f4.
// Called here only the terms read whole in the lift as getters (0x1145ac, 0x114524, 0xb62e4, 0x4da0e0); 0xb530c (it tail-calls the
// local player's vt+0x148) and 0x267c4 (it walks the player table) are not, so only 0xb530c's GM+0x98 test is read for them.
// Each process logs the terms whenever one changes, and at every talk start
// (once per talk), so a log of a player who never got the offer shows which term refused it. Nothing outside a session.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstdio>
#include <string>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::offer {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kAbility92 = 0x1145ac, kTownAbility = 0x114524, kSessionBit3 = 0xb62e4;
constexpr uint64_t kStoryFollowers = 0x4da0e0;
constexpr uint64_t kFlagHolder = 0x3565138;   // main + : the pointer to the byte whose bit 2 refuses
constexpr uint64_t kPlayerTestAt = 0x98;      // GM + : 0xb530c answers 0 when it is null
constexpr uint8_t kRefusedStage = 5;
constexpr double kEvery = 1.0;                // the terms are read this often

struct State {
    std::string last;
    bool talking = false;
    double read_at = -1e9;
};
State& st() {
    static State s;
    return s;
}

std::string terms(::Ctx* c) {
    const uint64_t sp = guest::scratch(c);
    const uint64_t gm = guest::deref(base() + layout::kGameState);
    const int ability = static_cast<int>(guest::call(c, base() + kAbility92, 0, 0, 0, 0, 0, sp) & 1);
    const int town = static_cast<int>(guest::call(c, base() + kTownAbility, 0, 0, 0, 0, 0, sp) & 1);
    const int bit3 = static_cast<int>(guest::call(c, base() + kSessionBit3, 0, 0, 0, 0, 0, sp) & 1);
    const uint64_t holder = guest::deref(base() + kFlagHolder);
    const int flag = holder && guest::ok(holder, 1) ? (guest::rd<uint8_t>(holder) >> 2) & 1 : -1;
    const int stage = gm && guest::ok(gm + layout::kStateStage, 1) ? guest::rd<uint8_t>(gm + layout::kStateStage) : -1;
    // 0xb530c's own first test (its tail call, the local player's vt+0x148, is not read: not called here)
    const int player_test = gm && guest::ok(gm + kPlayerTestAt, 8) ? guest::rd<uint64_t>(gm + kPlayerTestAt) != 0 : -1;
    const int story = static_cast<int>(guest::call(c, base() + kStoryFollowers, 0, 0, 0, 0, 0, sp) & 1);
    const bool open = ability == 1 && town == 1 && bit3 == 0 && flag == 0 && stage >= 0 && stage != kRefusedStage && story == 0;
    char line[384];
    std::snprintf(line, sizeof line,
                  "0x1145ac %d, 0x114524 %d, 0xb62e4 %d, [[0x3565138]] bit 2 %d, stage %d, 0x4da0e0 (story followers) %d, GM+0x98 set %d "
                  "(0xb530c and 0x267c4 not asked): %s",
                  ability, town, bit3, flag, stage, story, player_test,
                  open ? "the terms read allow the offer (0xb530c, 0x267c4 and each creature's own terms decide the rest)"
                       : "a term read refuses the offer");
    return line;
}

}  // namespace

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c || !link::in_session()) {
        s = State{};
        return;
    }
    if (!in_game || !session::area_stage()) return;
    const bool talking = talk::talking();
    const bool talk_start = talking && !s.talking;
    s.talking = talking;
    const double now = qpc::seconds();
    if (!talk_start && now - s.read_at < kEvery) return;
    s.read_at = now;
    const std::string line = terms(c);
    if (!talk_start && line == s.last) return;
    s.last = line;
    NXLOG_I(kTag, "Co-op offer: %s (talk condition 0x4e's global terms, %s): %s", link::is_authority() ? "the authority" : "a member",
            talk_start ? "a talk starts" : "changed", line.c_str());
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::offer

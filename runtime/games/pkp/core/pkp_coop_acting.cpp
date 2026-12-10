// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's acting player (pkp_coop_acting.h): the player manager's first slot swapped with the member's slot.
#include "core/pkp_coop_acting.h"

#include <cstring>
#include <vector>

#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::acting {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kLogGap = 5.0;   // a kind's enter / exit / no-swap lines: at most one set this often

struct Open {
    bool swapped = false;
    uint64_t own = 0;
};
Open& open() {
    static Open o;
    return o;
}

// One kind's line budget. Game thread only.
struct Gap {
    const char* kind;
    char phase;
    double at = -1e9;
    uint32_t skipped = 0;
};

// True when a line of this kind and phase (enter / exit) may be written now; *skipped the lines left out since the last one.
bool may_log(const char* kind, char phase, uint32_t* skipped) {
    static std::vector<Gap> gaps;
    Gap* g = nullptr;
    for (Gap& x : gaps)
        if (x.phase == phase && std::strcmp(x.kind, kind) == 0) g = &x;
    if (!g) {
        gaps.push_back(Gap{kind, phase});
        g = &gaps.back();
    }
    const double now = qpc::seconds();
    if (now - g->at < kLogGap) {
        ++g->skipped;
        return false;
    }
    g->at = now;
    *skipped = g->skipped;
    g->skipped = 0;
    return true;
}

uint64_t slot_addr(uint64_t pm, unsigned slot) { return pm + layout::kManagerPlayer + 8ull * slot; }

}  // namespace

int player_index(int node) { return charown::member_index(node); }

ActingAs::ActingAs(int player_index, const char* kind, int node) : kind_(kind), node_(node), index_(player_index), at_(qpc::seconds()) {
    const char* why = nullptr;
    uint64_t pm = 0;
    if (!link::is_authority()) why = "this process is not the authority";
    else if (player_index < 0 || player_index >= static_cast<int>(layout::kManagerPlayers)) why = "the member's player index is not known here";
    else if (open().swapped) why = "a scope is open already (the outer swap holds)";
    else if (pm = guest::rd<uint64_t>(base() + layout::kPlayerManager); !guest::ok(pm, layout::kManagerPlayer + layout::kManagerPlayers * 8))
        why = "no player manager";
    else if (own_ = guest::rd<uint64_t>(slot_addr(pm, 0)); !guest::ok(own_, layout::kPlayerMemberIndex + 1)) why = "no local player";
    else if (guest::rd<uint8_t>(own_ + layout::kPlayerMemberIndex) == player_index) why = "that index is this process's own player";
    if (!why) {
        for (unsigned k = 1; k < layout::kManagerPlayers && !slot_; ++k) {
            const uint64_t ch = guest::rd<uint64_t>(slot_addr(pm, k));
            if (guest::ok(ch, layout::kPlayerMemberIndex + 1) && guest::rd<uint8_t>(ch + layout::kPlayerMemberIndex) == player_index) {
                slot_ = k;
                member_ = ch;
            }
        }
        if (!slot_) why = "its character is not in the manager's slots 1..3 (not in this world)";
    }
    uint32_t skipped = 0;
    const bool say = may_log(kind_, 'e', &skipped);
    if (why) {
        if (say)
            NXLOG_I(kTag, "Co-op acting: %s for n%d (player index %d): no swap, %s (%u lines skipped)", kind_, node_, index_, why, skipped);
        return;
    }
    guest::wr<uint64_t>(slot_addr(pm, 0), member_);
    guest::wr<uint64_t>(slot_addr(pm, slot_), own_);
    open() = Open{true, own_};
    if (say)
        NXLOG_I(kTag, "Co-op acting: %s for n%d: the game's player is now index %d (character 0x%llx, from slot %u); the own player 0x%llx "
                "waits in slot %u (%u lines skipped)", kind_, node_, index_, static_cast<unsigned long long>(member_), slot_,
                static_cast<unsigned long long>(own_), slot_, skipped);
}

ActingAs::~ActingAs() {
    if (!slot_) return;
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    open() = Open{};
    const bool pm_ok = guest::ok(pm, layout::kManagerPlayer + layout::kManagerPlayers * 8);
    const uint64_t now0 = pm_ok ? guest::rd<uint64_t>(slot_addr(pm, 0)) : 0, nowk = pm_ok ? guest::rd<uint64_t>(slot_addr(pm, slot_)) : 0;
    const bool as_left = now0 == member_ && nowk == own_;
    if (as_left) {
        guest::wr<uint64_t>(slot_addr(pm, 0), own_);
        guest::wr<uint64_t>(slot_addr(pm, slot_), member_);
    } else {
        NXLOG_W(kTag, "Co-op acting: %s for n%d: the manager's slots changed inside the scope (slot 0 0x%llx, slot %u 0x%llx; left as "
                "0x%llx / 0x%llx): not swapped back, the game's own writes stand", kind_, node_, static_cast<unsigned long long>(now0),
                slot_, static_cast<unsigned long long>(nowk), static_cast<unsigned long long>(member_), static_cast<unsigned long long>(own_));
    }
    uint32_t skipped = 0;
    if (may_log(kind_, 'x', &skipped))
        NXLOG_I(kTag, "Co-op acting: %s for n%d: left after %.3f s, slots %s (%u lines skipped)", kind_, node_, qpc::seconds() - at_,
                as_left ? "swapped back" : "not as left", skipped);
}

uint64_t own_player() { return open().swapped ? open().own : 0; }

}  // namespace nxrt::games::pkp::coop::acting

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's Environment Levels (pkp_coop_internal.h levels). The 32 area-level bytes are field 10 of the group
// record (pkp_coop_group.cpp): the authority's own levels, written into every member's own save and its visitor mirror at each area
// entry and at once when they change, so a member's levels do not wait for the game's own late fill. Between area entries the
// record only raises a level (the game's writers 0x5804ec and 0x57f1ac only raise them as read); an area entry writes its value.
// This part keeps the one thing the record's byte write does not make: the level-up cue.
//
// The game, 2.0.1a (modding-docs coop-v2/MEMBER-PC-WAIT-RE.md sections 3 and 4):
//   the getter 0x58042c(stage) reads, on a visitor, the mirror R+0x1718490+stage (Cloud Island: its own byte R+0xfd84a7); on the host
//   the own levels R+0x741494+stage. The PC's tick (0x7d41f4) opens a pressed PC only while that level is 1..10.
//   The mirror is filled by Link Play's GameReplication kind 0x16 (applier 0x548e60 -> 0x57f1ac), a bulk after the join whose delay
//   depends on the host (26 s and 77 s in two logs). Until it lands every level reads 0, and nothing ends the PC press that waits on it.
//   0x57f1ac(_, stage 1..31, &reader, &flag) (V, c_032.cpp 0x57f1ac..0x57f2c4): it reads the level the getter's copy holds (Cloud
//   Island's byte, the mirror on a visitor, else the own level), and when that old level is 1..10 and below the new one it calls
//   0xb5960(0, 0x30), the level-up cue (a table lookup of the UI owner's +0x18 list, local only); then it writes the new level.
// A record write that reaches the mirror before the game's kind 0x16 leaves that apply with old == new, so the member would never get
// the cue. So the record tells this part what it wrote (Field::applied, the mirror's bytes before and after), and a live rise of a
// level that was 1..10 plays the same cue here at the next tick. The game's own kind-0x16 write stays on: it then finds the record's
// value and stays quiet. When it lands first (it carries later rises too, and the record's look is once a second) it plays its cue,
// and the record's live take, which never lowers a level (Field::rises), leaves that level as it is until the record shows it and
// then finds its own value and writes nothing: the cue plays once either way. A write at an area entry (the load gave an older level
// back) plays nothing, as a load does not. The record's mask leaves stage 0 and Cloud Island out (a member's own island). The digest
// (pkp_coop_digest.cpp) keeps comparing the levels the game reads.
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <cstddef>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::levels {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kCue = 0xb5960;   // (0, kCueId): the level-up cue, as 0x57f1ac calls it
constexpr uint32_t kCueId = 0x30;
constexpr uint8_t kCueLow = 1, kCueHigh = 10;   // 0x57f1ac plays it only for an old level in 1..10

struct State {
    unsigned cues = 0;   // rises the record wrote since the last tick
    uint8_t last_stage = 0, last_from = 0, last_to = 0;
};
State& st() {
    static State s;
    return s;
}

}  // namespace

void on_applied(const uint8_t* before, const uint8_t* after, size_t n, bool live) {
    if (!live) return;
    State& s = st();
    for (size_t stage = 1; stage < n; ++stage) {
        if (before[stage] < kCueLow || before[stage] > kCueHigh || after[stage] <= before[stage]) continue;
        ++s.cues;
        s.last_stage = static_cast<uint8_t>(stage);
        s.last_from = before[stage];
        s.last_to = after[stage];
    }
}

void tick(::Ctx* c) {
    State& s = st();
    if (!s.cues) return;
    guest::call(c, base() + kCue, 0, kCueId);   // once a tick: 0x57f1ac would play it per area, but the same cue twice in a frame is one
    NXLOG_I(kTag, "Co-op levels: the group's record raised %u area levels here (area %u: %u -> %u); the level-up cue played", s.cues,
            s.last_stage, s.last_from, s.last_to);
    s.cues = 0;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::levels

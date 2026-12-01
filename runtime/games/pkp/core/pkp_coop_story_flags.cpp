// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's story flags (pkp_coop_internal.h): the 20 flags the story's content records set, clear and test are
// the group's, not each player's.
//
// The game, 2.0.1. m_storyCtrlFlag is 4 bytes of the save (layout::kSaveStoryFlags): flag n (1..20) is bit n & 7 of byte n >> 3.
// Contents condition 0x32 reads a flag; the only code that writes one is contents action 0xbbd, 0x12c46c(x0 = the action's words:
// u8 n at +4, u32 value at +8): value 1 sets the bit, any other value clears it. It runs on the process whose own content
// scheduler runs the record, so a flag set by a record that waits for one player's scene end or talk existed in that player's
// save alone, and the records of every other player that test it went another way (another hint scene at a gate, a creature's
// arc one step behind).
//
// The rule. A flag set by any player's record is set for the group. A flag is cleared for the group only by the authority's
// records: the clears are stage-entry and content-start records, which the authority runs for the group's move, and a member
// that joins late runs its own stage-entry record, which must not clear what the group has. The four bytes are a field of the
// group record (pkp_coop_group.cpp), so every member's are the authority's; this part keeps the two ways a member's record
// reaches them:
//   a member's set    runs as the game runs it, is held over the record (group::hold) and is sent to the authority
//                     (StoryFlagSet), which sets its own bit; the record then shows it. Asked again every kAgain while the record
//                     does not show it, and let go when the hold ends (the authority cleared the flag since)
//   a member's clear  does not run (the entry hook returns 1): the authority's bytes decide
// Before the record's flags first arrive (the frames between a member's world load and the first GroupState) a member's records
// read and write its own save's flags as the game does; the arrival then replaces them, and a set made in that window is not
// sent: a record whose own guard is that flag runs again against the group's flags.
// A record another player's set closes does not run its other actions on this process: for the flags set with a creature's
// release the escort's own rule decides who may release (pkp_coop_follow.cpp); for the others the set is the record's only
// story action.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::storyflags {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kActionFlag = 4, kActionValue = 8;   // contents action 0xbbd's words: u8 the flag, u32 1 to set
constexpr double kAgain = 5.0;   // a member: a set the record does not show is sent again
constexpr group::Domain kField = group::Domain::StoryFlags;

struct State {
    // A member.
    uint32_t waiting = 0;   // sets asked of the authority that the record does not show yet (bit n: flag n)
    double asked_at = -1e9;
    uint32_t refused = 0;   // clears not run, logged once per flag
};
State& st() {
    static State s;
    return s;
}

size_t byte_of(uint32_t n) { return n >> 3; }
uint8_t bit_of(uint32_t n) { return static_cast<uint8_t>(1u << (n & 7)); }
bool in_record(uint32_t n) { return group::byte(kField, byte_of(n)) & bit_of(n); }

uint64_t flags_at() {
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return root && guest::ok(root + layout::kSaveStoryFlags, layout::kStoryFlagBytes) ? root + layout::kSaveStoryFlags : 0;
}

void ask(uint32_t bits) {
    for (uint32_t n = 1; n <= layout::kStoryFlagMax; ++n)
        if (bits >> n & 1) link::to_authority(wire::Type::StoryFlagSet, wire::Writer(link::self()).u8(static_cast<uint8_t>(n)).take());
}

// The authority, a set by a record that runs for a member: credited to that member (leaf 0x32 reads the flag: the polled records
// that wait on it run for that member too, RE-Q1-Q25 Q1).
void credit_set(::Ctx* c) {
    actor::Cause who;
    const uint64_t words = c->x[0];
    if (!link::is_authority() || !guest::ok(words, kActionValue + 4)) return;
    const uint32_t n = guest::rd<uint8_t>(words + kActionFlag);
    if (n < 1 || n > layout::kStoryFlagMax || !actor::member_now(&who)) return;
    if (guest::rd<uint32_t>(words + kActionValue) == 1) {
        actor::credit(actor::Domain::StoryFlag, n, who);
        return;
    }
    // C-32: a member runs no content record (pkp_coop_memberhold.cpp), so a clear that only a member's record would make is made
    // here, by the authority's run of that record for it: the group's flag.
    NXLOG_I(kTag, "Co-op story flags: flag %u cleared for the group by a record that runs here for %s", n, actor::name(who).c_str());
}

}  // namespace

int on_flag_action(::Ctx* c) {
    if (!quests::member_rules()) {   // the authority and a game outside a session: the game's own write
        credit_set(c);
        return 0;
    }
    State& s = st();
    const uint64_t words = c->x[0];
    if (!group::have(kField) || !guest::ok(words, kActionValue + 4)) return 0;
    const uint32_t n = guest::rd<uint8_t>(words + kActionFlag);
    if (n < 1 || n > layout::kStoryFlagMax) return 0;
    const uint32_t bit = 1u << n;
    if (guest::rd<uint32_t>(words + kActionValue) == 1) {
        if (!in_record(n) && !(s.waiting & bit)) {
            group::hold(kField, byte_of(n), bit_of(n), bit_of(n));
            s.waiting |= bit;
            s.asked_at = qpc::seconds();
            ask(bit);
            NXLOG_I(kTag, "Co-op story flags: flag %u set by this player's record, asked of the authority", n);
        }
        return 0;
    }
    if (!(s.refused & bit)) {
        s.refused |= bit;
        NXLOG_I(kTag, "Co-op story flags: this player's record would clear flag %u; a clear is the authority's (not run here)", n);
    }
    return 1;   // the action's whole job is the write
}

void on_set_message(::Ctx*, int from, uint8_t origin, wire::Reader& r) {
    const uint32_t n = r.u8();
    if (!r.ok() || !link::is_authority() || n < 1 || n > layout::kStoryFlagMax) return;
    const uint64_t at = flags_at();
    if (!at) return;
    const uint32_t here = guest::rd<uint32_t>(at);
    if (here >> n & 1) return;
    guest::wr<uint32_t>(at, here | 1u << n);
    actor::credit(actor::Domain::StoryFlag, n, actor::Cause{origin, actor::Why::Shared, n, 0});
    NXLOG_I(kTag, "Co-op story flags: flag %u set for the group (node %d's record)", n, from);
}

void tick() {
    State& s = st();
    if (!s.waiting) return;
    uint32_t again = 0, lost = 0;
    for (uint32_t n = 1; n <= layout::kStoryFlagMax; ++n) {
        if (!(s.waiting >> n & 1)) continue;
        if (in_record(n)) s.waiting &= ~(1u << n);
        else if (group::held(kField, byte_of(n), bit_of(n))) again |= 1u << n;
        else lost |= 1u << n;
    }
    if (lost) {
        NXLOG_W(kTag, "Co-op story flags: sets 0x%06x never showed in the group's flags; let go", lost);
        s.waiting &= ~lost;
    }
    if (again && qpc::seconds() - s.asked_at >= kAgain) {
        s.asked_at = qpc::seconds();
        ask(again);
    }
}

void on_session_change() {
    State& s = st();
    s.waiting = 0;
    s.refused = 0;
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::storyflags

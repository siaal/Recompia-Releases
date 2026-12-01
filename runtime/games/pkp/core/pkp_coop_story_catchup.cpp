// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's story, the authority's catch-up (pkp_coop_story_internal.h; the account is pkp_coop_story.cpp's
// header: "An authority behind a received state catches up through its own pump" to "logged once per reason", and the chase's
// bound). It moves the lowest quest behind another member's state (story::targets) one pump step on through the quest's flag, one
// quest at a time, prerequisites first; a flag the pump leaves for kStall seconds is passed over (kStallSkip doubled per stall, up to
// kStallSkipMax); a stalled quest with its stage here and every prerequisite closed is put in its list as the game would. Every
// chased quest holds a lease claim (kind CatchUp): kChaseLooks looks with tries and no step give it up and clear our flag.
#include "core/pkp_coop_story_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::story::catchup {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kPrereqOf = 0x114e40, kUnlockFollowUps = 0x11c220;
constexpr unsigned kPrereqs = 5;
constexpr unsigned kPrereqDepth = 4;     // prerequisites of prerequisites looked through, at most
constexpr double kRebuildGap = 60.0;     // the stage start's list rebuild, at most once per this many seconds
constexpr double kStall = 1.0, kStallSkip = 5.0, kStallSkipMax = 120.0;   // a catch-up flag the pump leaves: passed over
constexpr double kChaseLook = 30.0;      // the catch-up's claim of a quest: looked at this often
constexpr uint8_t kChaseLooks = 4;       // looks in a row with tries and no step: the quest is given up

struct State {
    uint8_t logged[kQuestMax] = {};       // per quest: the target the catch-up was last logged for
    double stall_until[kQuestMax] = {};   // per quest: passed over by the catch-up until then
    uint8_t stalls[kQuestMax] = {};       // per quest: how often the pump left its flag (the skip doubles each time)
    uint16_t prereq[kQuestMax][kPrereqs] = {};   // per quest: its prerequisites (0x114e40), once read
    bool prereq_read[kQuestMax] = {};
    uint8_t closed_prereqs[kQuestMax] = {};      // per quest: how many of its prerequisites were closed here at the last look
    uint8_t why[kQuestMax] = {};                 // per quest: the "not listed" reason last logged
    double rebuilt_at = -1e9;
    uint8_t rebuilt_for[kQuestMax] = {};         // per quest: the state the rebuild was last made for (once per quest and state)
    uint32_t stepping = 0;                // the quest the catch-up flagged last (id), and its state then
    uint8_t stepping_state = 0;
    double stepping_since = 0.0;
    bool chased[kQuestMax] = {};          // per quest: the catch-up holds its claim (CatchUp)
    uint8_t chase_seen[kQuestMax] = {};   // and the quest's state at the claim's last look
    bool chase_tried[kQuestMax] = {};     // the catch-up flagged it since that look (a look counts only then)
    uint8_t gave_up_for[kQuestMax] = {};  // the target the chase was given up at (0: none); not chased while it is the target
    bool flagged[kQuestMax] = {};         // the catch-up set this quest's flag and the pump has not taken it yet
    std::vector<uint32_t> clear_due;      // flags of ours to clear at the next tick (a given-up chase, a session's end)
};
State& st() {
    static State s;
    return s;
}

// Quest (index i)'s prerequisites as its row has them; read once the row is there (its stage nonzero: a stage-0 row is never listed).
const uint16_t* prereqs_of(::Ctx* c, uint32_t i) {
    State& s = st();
    if (!s.prereq_read[i]) {
        const uint32_t id = i + 1;
        for (unsigned k = 0; k < kPrereqs; ++k) s.prereq[i][k] = static_cast<uint16_t>(guest::call(c, base() + kPrereqOf, id, k));
        s.prereq_read[i] = (guest::call(c, base() + layout::kQuestStage, id) & 0xff) != 0;
    }
    return s.prereq[i];
}

bool quest_id(uint16_t id) { return static_cast<uint16_t>(id - 1) < kQuestMax; }

// Quest id is in the list for its state here (C for 1, A for 2, B for 3).
bool listed(uint64_t ql, uint32_t id, uint8_t state) {
    if (state == kListed) {
        const uint32_t n = std::min(guest::rd<uint32_t>(ql + kListC), kListCap);
        for (uint32_t k = 0; k < n; ++k)
            if (guest::rd<uint16_t>(ql + kListCIds + k * 2) == id) return true;
    } else if (state == kStarted) {
        const uint32_t n = std::min(guest::rd<uint32_t>(ql + kListA), kListCap);
        for (uint32_t k = 0; k < n; ++k)
            if ((guest::rd<uint32_t>(ql + kListAEntries + k * 8) & 0xffff) == id) return true;
    } else if (state == kComplete) {
        const uint32_t n = std::min(guest::rd<uint32_t>(ql + kListB), kListCap);
        for (uint32_t k = 0; k < n; ++k)
            if (guest::rd<uint16_t>(ql + kListBIds + k * 2) == id) return true;
    }
    return false;
}

// A prerequisite of quest (index i) that is not closed here and that another member is ahead on, and is not passed over now: the
// one to move on first (looked through up to kPrereqDepth levels). 0 if none.
uint32_t prereq_to_step(::Ctx* c, uint64_t words, uint32_t i, double now, unsigned depth = 0) {
    State& s = st();
    if (depth >= kPrereqDepth) return 0;
    const uint16_t* pre = prereqs_of(c, i);
    for (unsigned k = 0; k < kPrereqs; ++k) {
        if (!quest_id(pre[k])) continue;
        const uint32_t p = pre[k] - 1u;
        if (state_at(words, p) >= kClosed) continue;
        if (const uint32_t deeper = prereq_to_step(c, words, p, now, depth + 1)) return deeper;
        if (targets()[p] > state_at(words, p) && now >= s.stall_until[p] && s.gave_up_for[p] != targets()[p]) return p + 1;
    }
    return 0;
}

// Why the stalled quest (index i, at state here) is not stepped; logged once per reason.
enum class Why : uint8_t { None, Listed, Stage, Prereq, Full, Unlisted };
Why why_not(::Ctx* c, uint64_t words, uint64_t ql, uint32_t i, uint8_t state, uint16_t* prereq_open) {
    const uint32_t id = i + 1;
    *prereq_open = 0;
    if (listed(ql, id, state)) return Why::Listed;
    if ((guest::call(c, base() + layout::kQuestStage, id) & 0xff) != area_stage()) return Why::Stage;
    const uint16_t* pre = prereqs_of(c, i);
    for (unsigned k = 0; k < kPrereqs; ++k)
        if (quest_id(pre[k]) && state_at(words, pre[k] - 1u) != kClosed) {
            *prereq_open = pre[k];
            return Why::Prereq;
        }
    if (state == kListed && guest::rd<uint32_t>(ql + kListC) >= kListCap) return Why::Full;
    return Why::Unlisted;
}

void log_why(::Ctx* c, uint32_t i, uint8_t state, Why why, uint16_t prereq, uint64_t words) {
    State& s = st();
    if (s.why[i] == static_cast<uint8_t>(why)) return;
    s.why[i] = static_cast<uint8_t>(why);
    const uint32_t id = i + 1;
    switch (why) {
        case Why::Listed:
            NXLOG_I(kTag, "Co-op story: quest %u is listed here at state %u; the pump does not step it yet (its condition, or busy)", id,
                    state);
            break;
        case Why::Stage:
            NXLOG_I(kTag, "Co-op story: quest %u is not listed here: its stage is %u, this area's %u", id,
                    static_cast<unsigned>(guest::call(c, base() + layout::kQuestStage, id) & 0xff), area_stage());
            break;
        case Why::Prereq:
            NXLOG_I(kTag, "Co-op story: quest %u is not listed here: its prerequisite %u is at state %u here (%u on the group)", id, prereq,
                    state_at(words, prereq - 1u), targets()[prereq - 1u]);
            break;
        case Why::Full:
            NXLOG_I(kTag, "Co-op story: quest %u is not listed here: the list of listed quests is full (%u)", id, kListCap);
            break;
        case Why::Unlisted:
            NXLOG_I(kTag, "Co-op story: quest %u is not listed here (state %u): its prerequisites closed after this area's quests were listed",
                    id, state);
            break;
        default: break;
    }
}

// A stalled quest whose stage is this area's and whose prerequisites are all closed, but which is in no list: put in the list as the
// game does (0x11c220 for each closed prerequisite; the stage start's rebuild when that does not do it). Only when the pump could
// run now. True when it is listed afterwards.
bool list_quest(::Ctx* c, uint64_t words, uint64_t ql, uint32_t i, uint8_t state) {
    State& s = st();
    const uint32_t id = i + 1;
    if (guest::call(c, base() + kStoryBusy, 0) & 1) return false;
    if (state == kListed) {
        const uint16_t* pre = prereqs_of(c, i);
        unsigned called = 0;
        for (unsigned k = 0; k < kPrereqs; ++k) {
            if (!quest_id(pre[k]) || state_at(words, pre[k] - 1u) != kClosed) continue;
            guest::call(c, base() + kUnlockFollowUps, ql, pre[k]);
            ++called;
        }
        if (listed(ql, id, state)) {
            NXLOG_I(kTag, "Co-op story: quest %u listed here through its %u closed prerequisites (0x11c220)", id, called);
            return true;
        }
    }
    const double now = qpc::seconds();
    if (now - s.rebuilt_at < kRebuildGap || s.rebuilt_for[i] == state || !stage_listing_open(c)) return false;
    s.rebuilt_at = now;
    s.rebuilt_for[i] = state;
    if (!rebuild_lists(c, ql)) {
        NXLOG_W(kTag, "Co-op story: the quest list rebuild for quest %u listed nothing; the lists were put back", id);
        return false;
    }
    const bool ok = listed(ql, id, state);
    NXLOG_W(kTag, "Co-op story: this area's quest lists rebuilt as at a stage start, for quest %u at state %u: %s", id, state,
            ok ? "listed now" : "still not listed");
    return ok;
}

uint8_t closed_prereqs(::Ctx* c, uint64_t words, uint32_t i) {
    const uint16_t* pre = prereqs_of(c, i);
    uint8_t closed = 0;
    for (unsigned k = 0; k < kPrereqs; ++k)
        if (quest_id(pre[k]) && state_at(words, pre[k] - 1u) == kClosed) ++closed;
    return closed;
}

// A quest passed over after a stall is tried again at once when one of its prerequisites closed here since it stalled.
void retry_on_prereq_close(::Ctx* c, uint64_t words, double now) {
    State& s = st();
    for (uint32_t i = 0; i < kQuestMax; ++i) {
        const bool given_up = s.gave_up_for[i] && s.gave_up_for[i] == targets()[i];
        if (!targets()[i] || (s.stall_until[i] <= now && !given_up)) continue;
        if (closed_prereqs(c, words, i) <= s.closed_prereqs[i]) continue;
        s.stall_until[i] = 0.0;
        s.stalls[i] = 0;
        s.gave_up_for[i] = 0;
        NXLOG_I(kTag, "Co-op story: a prerequisite of quest %u closed here; it is tried again%s", i + 1, given_up ? " (it was given up)" : "");
    }
}

// The catch-up's claim of quest (key = id): live while its state rose since the last look; the give-up clears our flag.
lease::Live check_chase(uint64_t key, int);
void give_up_chase(uint64_t key, int, const char* why);
constexpr lease::Kind kChase{lease::KindId::CatchUp, "catch-up", kChaseLook, false, &check_chase, &give_up_chase, kChaseLooks, true};

lease::Live check_chase(uint64_t key, int) {
    State& s = st();
    const uint64_t words = quest_words();
    if (!quest_id(static_cast<uint16_t>(key)) || !words) return lease::Live::Unknown;
    const uint32_t i = static_cast<uint32_t>(key) - 1;
    const uint8_t here = state_at(words, i);
    if (here >= targets()[i]) return lease::Live::Yes;   // reached: the next pass ends the claim
    const bool tried = s.chase_tried[i];
    s.chase_tried[i] = false;
    if (here > s.chase_seen[i]) {
        s.chase_seen[i] = here;
        return lease::Live::Yes;
    }
    return tried ? lease::Live::Unknown : lease::Live::Yes;   // passed over meanwhile (a stall's skip): the look does not count
}

void give_up_chase(uint64_t key, int, const char* why) {
    State& s = st();
    if (!quest_id(static_cast<uint16_t>(key))) return;
    const uint32_t i = static_cast<uint32_t>(key) - 1;
    s.chased[i] = false;
    s.gave_up_for[i] = targets()[i];
    if (s.stepping == i + 1) s.stepping = 0;
    if (s.flagged[i]) {
        s.flagged[i] = false;
        s.clear_due.push_back(i + 1);
    }
    const uint64_t words = quest_words();
    const unsigned here = words ? state_at(words, i) : 0;
    NXLOG_W(kTag, "Co-op story: quest %u given up by the catch-up (%s): it stays at state %u here (%u wanted, %u stalls); its flag is "
            "cleared; chased again when its target changes, a prerequisite closes here or at an area entry", i + 1, why, here,
            targets()[i], s.stalls[i]);
    journal::Rec(journal::Area::Quest, "catch-up")
        .in("id=%u state=%u target=%u stalls=%u", i + 1, here, targets()[i], s.stalls[i])
        .out("given up: %s; flag cleared", why)
        .warn();
}

// The chase of quest (index i) ends: it reached its target.
void end_chase(uint32_t i, const char* why) {
    State& s = st();
    s.flagged[i] = false;
    if (!s.chased[i]) return;
    s.chased[i] = false;
    lease::end(lease::find(kChase, i + 1), why);
}

// Our flags to clear (a given-up chase, the session's end), once the save is there: through the game's own setter, value 0.
void clear_flags(::Ctx* c) {
    State& s = st();
    const uint64_t story_obj = story();
    if (s.clear_due.empty() || !story_obj) return;
    unsigned cleared = 0, left = 0;
    for (const uint32_t id : s.clear_due)
        if (quest_flag(c, story_obj, id)) {
            quests::clear_flag(c, story_obj, id);
            ++cleared;
            left += quest_flag(c, story_obj, id);
        }
    NXLOG_I(kTag, "Co-op story: %u of %zu catch-up flags were still set and are cleared here (%u still set after the clear)", cleared,
            s.clear_due.size(), left);
    s.clear_due.clear();
}

// Moves the lowest quest that is behind another member's state one pump step on (its flag set in this process's own state), and
// waits for the pump to make that step before it flags another. Not on a member: its pump is held, its steps are its own path
// (pkp_coop_story_steps.cpp).
void catch_up(::Ctx* c) {
    State& s = st();
    const uint64_t words = quest_words(), story_obj = story();
    if (!words || !story_obj || !story_shared_here() || quests::member_rules()) return;
    const double now = qpc::seconds();
    retry_on_prereq_close(c, words, now);
    for (uint32_t q = 0; q < kQuestMax; ++q) {
        if (!targets()[q]) continue;
        if (state_at(words, q) >= targets()[q]) {
            if (s.chased[q] || s.flagged[q]) end_chase(q, "reached its target");
            continue;
        }
        if (now < s.stall_until[q] || s.gave_up_for[q] == targets()[q]) continue;
        // Its prerequisites first: a quest is listed only once they are closed here. i is the quest moved on now.
        uint32_t i = q;
        if (const uint32_t first = prereq_to_step(c, words, q, now)) i = first - 1;
        const uint8_t state = state_at(words, i);
        const uint32_t id = i + 1;
        if (s.stepping != id || s.stepping_state != state) {   // a new quest, or the pump made the last step
            s.stepping = id;
            s.stepping_state = state;
            s.stepping_since = now;
            if (i != q) NXLOG_I(kTag, "Co-op story: quest %u waits for its prerequisite %u here; that one is moved on first", q + 1, id);
        } else if (now - s.stepping_since > kStall) {
            if (const uint64_t ql = quest_lists()) {
                uint16_t open = 0;
                const Why why = why_not(c, words, ql, i, state, &open);
                log_why(c, i, state, why, open, words);
                if (why == Why::Unlisted && list_quest(c, words, ql, i, state)) {
                    s.stepping_since = now;   // listed now: the pump gets its frames again
                    return;
                }
            }
            const double skip = std::min(kStallSkipMax, kStallSkip * static_cast<double>(1u << std::min<unsigned>(s.stalls[i], 5)));
            s.stall_until[i] = now + skip;
            s.closed_prereqs[i] = closed_prereqs(c, words, i);   // one more closing here ends the skip (retry_on_prereq_close)
            s.stepping = 0;
            if (s.stalls[i]++ == 0)
                NXLOG_W(kTag, "Co-op story: quest %u stays at state %u here (the pump does not step it yet; %u wanted); passed over for now",
                        id, state, targets()[i]);
            continue;
        }
        if (s.logged[i] != targets()[i]) {
            s.logged[i] = targets()[i];
            NXLOG_I(kTag, "Co-op story: quest %u catching up here, state %u -> %u", id, state, targets()[i]);
        }
        if (!s.chased[i]) {
            s.chased[i] = true;
            s.chase_seen[i] = state;
            lease::take(kChase, id, link::self());
        }
        s.chase_tried[i] = true;
        if (!quest_flag(c, story_obj, id)) {
            quests::set_flag(c, story_obj, id);
            s.flagged[i] = true;
        }
        return;   // one quest at a time
    }
}

// A pump step the catch-up replays here, for the quest music: a quest whose flag is set and whose state is more
// than one step below another member's. The pump runs a step's effects before it writes the state and clears the flag (0x11bd3c,
// and 0x11b600's close path), so while such a step runs the quest is still at the state the step starts from. A step to the group's
// state of the quest (target == state + 1) is the group's latest: it is the live step, and it plays (the authority's catch-up only:
// a member's steps say it themselves, steps::live). The quest the catch-up is stepping decides; a quest passed over earlier keeps
// its flag, and is looked at only when the stepping one is not being stepped (no flag, or moved on), so one stalled quest far behind
// does not mute every live step.
bool catch_up_step(::Ctx* c) {
    const State& s = st();
    const uint64_t words = quest_words(), story_obj = story();
    if (!words || !story_obj) return false;
    if (quest_id(static_cast<uint16_t>(s.stepping))) {
        const uint32_t i = s.stepping - 1;
        const uint8_t here = state_at(words, i);
        if (here == s.stepping_state && targets()[i] > here && quest_flag(c, story_obj, s.stepping)) return targets()[i] > here + 1;
    }
    for (uint32_t i = 0; i < kQuestMax; ++i) {
        const uint8_t here = state_at(words, i);
        if (targets()[i] > here + 1 && quest_flag(c, story_obj, i + 1)) return true;
    }
    return false;
}

}  // namespace

void tick(::Ctx* c) {
    clear_flags(c);
    catch_up(c);
}

void run(::Ctx* c) { catch_up(c); }

bool replaying(::Ctx* c) { return catch_up_step(c); }

void on_session_change() {
    State& s = st();
    for (uint32_t i = 0; i < kQuestMax; ++i)   // the claims end with the session (lease); our flags are cleared at the next tick
        if (s.flagged[i]) s.clear_due.push_back(i + 1);
    if (!s.clear_due.empty())
        NXLOG_I(kTag, "Co-op story: the session changed: %zu catch-up flags the pump did not take are cleared", s.clear_due.size());
    std::memset(s.flagged, 0, sizeof s.flagged);
    std::memset(s.chased, 0, sizeof s.chased);
    std::memset(s.gave_up_for, 0, sizeof s.gave_up_for);
    std::memset(s.logged, 0, sizeof s.logged);
    std::fill(std::begin(s.stall_until), std::end(s.stall_until), 0.0);
    std::memset(s.stalls, 0, sizeof s.stalls);
    std::memset(s.closed_prereqs, 0, sizeof s.closed_prereqs);
    std::memset(s.why, 0, sizeof s.why);
    std::memset(s.rebuilt_for, 0, sizeof s.rebuilt_for);
    s.stepping = 0;
}

void on_area_entry() {
    State& s = st();
    unsigned rearmed = 0;
    for (uint32_t i = 0; i < kQuestMax; ++i)   // another area may list a given-up quest: it is chased again
        if (s.gave_up_for[i]) {
            s.gave_up_for[i] = 0;
            s.stalls[i] = 0;
            ++rearmed;
        }
    if (rearmed) NXLOG_I(kTag, "Co-op story: area entry: %u given-up quests are chased again", rearmed);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::story::catchup

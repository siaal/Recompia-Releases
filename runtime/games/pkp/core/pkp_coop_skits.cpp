// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's story talks (pkp_coop_internal.h). The story talk each character has to give, its talk bubble and
// the objective that follows it are the authority's on every member. RE: modding-docs coop-v2/STORY-SKITS-RE.md.
//
// A character's story talk ("skit": the scene its next talk plays) lives in its talk record, one 0x38-byte record per data id
// (index data id + 4, data ids 1..0x415): +0x14 f32 a timer, +0x18 u8 the timer is on, +0x1a u16 the scene, +0x1c u16 the content
// that set it. A process reads its own records (R+0x93ba0) or, on a Link Play visitor (every co-op member), the visitor copy
// (R+0x15567a8); Cloud Island has its own (R+0xae5138). The professor (data id 0x2c) keeps his in the stage data instead, at
// R+0x95bbe0 with the same field offsets. The talk fields +0x8..+0x13 of these records are co-op stage mode's (pkp_coop_stage.cpp:
// in a session every process keeps them in the Cloud Island set); the story-skit fields stay here. The getter 0x3b2278(data id) picks the record that way; the talk selector (0x4c1a18..
// 0x4c7058, through 0x3ad37c), the "has something to say" test 0x3b1f9c and the objective list's state 0x10f180 (a row's goal or
// start scene against the getter) read it. The only writers of a story are the contents actions (0x7da "set story talk",
// 0x3b2570, by the talking component, which makes the setter's writes itself; 0x7df), quest effect 0x2c (0x3b2360, a world kind
// the authority alone runs) and the timer tick, the last two through the setter 0x3ad540(data id, scene, content): it writes the
// record, turns its timer off, and for the professor refreshes his talk mark (0x3b1800), then tells the story-talk marker set
// (0x11dbc0 on [0x3484660]) the new scene.
// The contents run per process, and nothing of the game carries the records: so a member's story talks stayed where its own
// scheduler left them (alpha 13: after the first habitat's confirm only the host saw the creature's and the professor's next talks).
// Since slice R14 a record runs on one process only (pkp_coop_claims.h): a member's granted record sets its story talks on the
// member alone, and the authority's copy of it is spent, not run. So the group's story talks take two ways:
//   The authority: every kSendEvery seconds it sends the records that changed since it last sent them (StorySkits), and every one
//   of them every kAllEvery seconds and at a member's pull. The professor's (stage data) is sent only once play has run in this
//   area, with the area, and a member takes it only there.
//   A member: at a safe moment (in the group's world, can walk, no talk) it compares its own record with the authority's latest copy
//   every kScanEvery seconds and, where the scene or content differ, calls the game's own setter 0x3ad540 with the authority's
//   values (so the talk mark and the marker set follow), then the authority's timer when it is on.
//   A member's own change (a record differs from the last look and is not the authority's copy):
//     - a record of this member's claims ran since the last look (claims::last_run): the change is that run's step, which only
//       this process makes. It goes to the authority as an intent (intents::Kind::StorySkit: the data id, the new scene and
//       content, the scene before it). The record is held while the intent is open and then kShow seconds more for the
//       authority's copy to show it; shown, it is the group's; not shown (refused there), the authority's is set here.
//     - none ran (a quest cancel of the member's steps, the skit timer, a per-player record): the authority makes its own, so the
//       record is held kHold seconds and then takes the authority's value.
//   The authority applies a member's change through the setter only while its own record still holds the member's scene before
//   it (another change made here since wins: refused, with both scenes in the line), the professor's only in the member's area.
//   The look misses a run's steps that end where they began, and a run before this member's first look (a join: its records match
//   a frame after the entry, before it can walk): its base is then the run's own result, and the authority's older scene is set
//   back over it (0.22.2: a creature kept its "follow me" talk after the record that clears it ran on the member). So the authority
//   makes a member's run's story talks itself too (member_ran, from the claims' spend of its copy): every 0x7da of the record, in
//   its order, through the setter, as its own run would have; the member's forwarded change then finds it there already (Done).
//   The game's own writers do not all go through 0x3ad540 (action 0x7da's 0x3b2570 makes the same writes itself), so the member
//   finds its change by comparing, not by a hook.
//   A value the setter did not leave in this save (stuck) is tried again every kStuckRetry seconds, kStuckTries tries in all; then
//   it is given up (refuse "skits.stuck_given_up", naming the character) until the authority's value changes (census C-113).
#include "core/pkp_contents_actions.h"
#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::skits {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kOwnRecords = 0x93ba0;        // save root + : this save's talk records
constexpr uint64_t kVisitorRecords = 0x15567a8;  // save root + : a visitor's copy of them
constexpr uint64_t kProfessorBlock = 0x95bbe0;   // save root + : the professor's story talk (stage data)
constexpr uint64_t kRecordBytes = 0x38;
constexpr uint64_t kTimer = 0x14;                // f32
constexpr uint64_t kTimerOn = 0x18;              // u8
constexpr uint64_t kScene = 0x1a;                // u16
constexpr uint64_t kContent = 0x1c;              // u16
constexpr uint64_t kSetter = 0x3ad540;           // (data id, scene, content): the game's own story-talk setter
constexpr uint16_t kProfessor = 0x2c;
constexpr uint32_t kActTalk = 0x7da;             // contents action [0x7da, data id, scene]: set a character's story talk
constexpr uint32_t kActTimedTalk = 0x7df;        // its timed form (0x12b780 -> 0x3b2a44)
constexpr uint16_t kSceneMax = layout::kPlaySceneMax;   // a valid scene: 1..0xbb7 (0x3ad540's own bound)
constexpr uint16_t kIds = 0x416;                 // data ids 1..0x415 have a record of their own (0x3b2278's bound)
constexpr size_t kPerMessage = 256;
constexpr double kSendEvery = 1.0;
constexpr double kAllEvery = 30.0;
constexpr double kScanEvery = 0.5;
constexpr double kHold = 15.0;
constexpr double kShow = 2.5;                    // a forwarded change: after its intent ended, the authority's copy may show it this late
constexpr size_t kApplyMax = 16;                 // setter calls per look
constexpr double kLogGap = 5.0;                  // a look's "set" lines after its first: at most once per this many seconds
constexpr double kStuckRetry = 10.0;             // a stuck value is tried again this long after its last try
constexpr uint8_t kStuckTries = 4;               // tries in all before it is given up
constexpr refuse::Reason kStuckGivenUp{"skits.stuck_given_up", journal::Area::Talk, 0.0};

struct Talk {
    uint16_t scene = 0, content = 0;
    uint8_t on = 0;
    float timer = -1.0f;
    // The setter keeps the content only with a valid scene (1..0xbb7), so the content counts only then.
    bool valid() const { return static_cast<uint16_t>(scene - 1) < kSceneMax; }
    bool same(const Talk& o) const { return scene == o.scene && (!valid() || content == o.content); }
};

struct State {
    // The authority.
    std::array<Talk, kIds> sent{};
    std::array<bool, kIds> sent_have{};
    double sent_at = -1e9, all_at = -1e9;
    bool send_all = true;
    // A member.
    std::array<Talk, kIds> theirs{};
    std::array<bool, kIds> known{};
    uint8_t professor_stage = 0;
    std::array<Talk, kIds> seen{};       // this save's value at the last look (or right after the last write)
    std::array<double, kIds> hold{};     // own change: not written before this time
    std::array<uint32_t, kIds> fwd_seq{};   // own change sent to the authority: its intent's sequence (0: none)
    std::array<Talk, kIds> fwd_to{};        // its value
    std::array<double, kIds> fwd_at{};      // when it was sent
    std::array<double, kIds> fwd_ended{};   // when its intent was first seen retired (0: open)
    std::array<Talk, kIds> fwd_next{};      // a later own change while that intent is open: sent once it is retired
    std::array<bool, kIds> fwd_next_have{};
    std::array<Talk, kIds> stuck{};      // an authority value the setter did not leave in this save: tried again later
    std::array<bool, kIds> is_stuck{};
    std::array<double, kIds> stuck_at{}; // its last try
    std::array<uint8_t, kIds> tries{};   // its tries so far (kStuckTries: given up)
    bool seen_valid = false;
    double scan_at = -1e9;
    double logged_at = -1e9;
};
State& st() {
    static State s;
    return s;
}

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

// The record 0x3b2278 reads for this data id on this process (Cloud Island excluded by the callers), or 0.
uint64_t record_of(uint64_t root, uint16_t id) {
    if (!root || id == 0 || id >= kIds) return 0;
    const uint64_t at = id == kProfessor ? root + kProfessorBlock
                                         : root + ((session_bits() & layout::kSessionVisitor) ? kVisitorRecords : kOwnRecords) +
                                               (static_cast<uint64_t>(id) + 4) * kRecordBytes;
    return guest::ok(at, kRecordBytes) ? at : 0;
}

Talk read_talk(uint64_t at) {
    Talk t;
    t.scene = guest::rd<uint16_t>(at + kScene);
    t.content = guest::rd<uint16_t>(at + kContent);
    t.on = guest::rd<uint8_t>(at + kTimerOn);
    t.timer = guest::rd<float>(at + kTimer);
    return t;
}

// The authority: the records that changed since last sent (all of them when due), kPerMessage per message.
void send(bool in_game) {
    State& s = st();
    if (!link::is_authority() || !(session_bits() & layout::kSessionOnline) || !link::member_count() || !local_player()) return;
    const uint8_t stage = session::area_stage();
    const bool settled = session::area_settled(in_game);
    const double now = qpc::seconds();
    if (now - s.sent_at < kSendEvery || stage == layout::kStageCloudIsland) return;
    s.sent_at = now;
    const uint64_t root = save_root();
    if (!root) return;
    const bool all = s.send_all || now - s.all_at >= kAllEvery;
    std::vector<uint16_t> ids;
    for (uint16_t id = 1; id < kIds; ++id) {
        if (id == kProfessor && !settled) continue;   // stage data: only once this area is settled
        const uint64_t at = record_of(root, id);
        if (!at) continue;
        const Talk t = read_talk(at);
        if (!all && s.sent_have[id] && s.sent[id].same(t) && s.sent[id].on == t.on) continue;
        s.sent[id] = t;
        s.sent_have[id] = true;
        ids.push_back(id);
    }
    for (size_t first = 0; first < ids.size(); first += kPerMessage) {
        const size_t n = std::min(kPerMessage, ids.size() - first);
        wire::Writer w(link::self());
        w.u8(stage).u16(static_cast<uint16_t>(n));
        for (size_t i = first; i < first + n; ++i) {
            const Talk& t = s.sent[ids[i]];
            uint32_t timer_bits = 0;
            std::memcpy(&timer_bits, &t.timer, sizeof timer_bits);
            w.u16(ids[i]).u16(t.scene).u16(t.content).u8(t.on).u32(timer_bits);
        }
        link::to_members(wire::Type::StorySkits, w.take());
    }
    const size_t total = ids.size();
    if (all) {
        s.send_all = false;
        s.all_at = now;
    } else if (total) {
        NXLOG_I(kTag, "Co-op skits: %zu story talks changed here, sent to the members", total);
    }
}

bool member_safe(bool in_game) {
    return link::standing() == link::Standing::Member && session::can_walk(in_game) && !talk::talking();
}

// A member: one change of character id sent to the authority over its scene before (an intent; 0: not made).
uint32_t forward(State& s, uint16_t id, const Talk& before, const Talk& to, uint8_t stage, double now) {
    const uint32_t a = id | uint32_t{to.scene} << 16;
    const uint32_t b = uint32_t{to.valid() ? to.content : uint16_t{0}} | uint32_t{before.scene} << 16;
    const uint32_t seq = intents::add(intents::Kind::StorySkit, stage, a, b);
    if (!seq) return 0;
    s.fwd_seq[id] = seq;
    s.fwd_to[id] = to;
    s.fwd_at[id] = now;
    s.fwd_ended[id] = 0;
    NXLOG_I(kTag, "Co-op skits: character %u's story talk, scene %u (content %u) -> %u (content %u), made by a record of this member's "
            "claims: sent to the authority (seq %u); held until the authority's copy shows it", id, before.scene, before.content,
            to.scene, to.content, seq);
    return seq;
}

// A member: an own change, sent to the authority when a record of this member's claims ran in its window, else held kHold. One
// intent per character at a time: the authority may apply a later one first after a Wait (pkp_coop_intents.cpp authority_tick
// skips an intent whose retry time has not come), and its compare would then refuse the later step; so a change made while this
// character's intent is open waits for it and goes over its value.
void own_change(State& s, uint16_t id, const Talk& before, const Talk& here, uint8_t stage, bool claimed, double now) {
    if (claimed) {
        if (s.fwd_seq[id] && intents::open(s.fwd_seq[id])) {
            s.fwd_next[id] = here;
            s.fwd_next_have[id] = true;
            NXLOG_I(kTag, "Co-op skits: character %u's story talk changed here again, to scene %u (content %u), while seq %u is open: sent "
                    "once that one is retired", id, here.scene, here.content, s.fwd_seq[id]);
            return;
        }
        if (forward(s, id, before, here, stage, now)) return;
    }
    s.hold[id] = now + kHold;
    NXLOG_I(kTag, "Co-op skits: character %u's story talk changed here, scene %u (content %u) -> %u (content %u), %s; the authority's "
            "is kept back for %.0f s", id, before.scene, before.content, here.scene, here.content,
            claimed ? "but no intent was made (see the intents line)"
                    : "with no record of this member's claims running (a quest cancel, the timer, a per-player record: the authority "
                      "makes its own)",
            kHold);
}

// A member: a forwarded change still holds the record (its intent open, or ended less than kShow ago and not shown yet).
bool forward_holds(State& s, uint16_t id, bool usable, const Talk& t, uint8_t stage, double now) {
    if (!s.fwd_seq[id]) return false;
    if (s.fwd_next_have[id] && !intents::open(s.fwd_seq[id])) {   // the one queued behind it, over its value
        s.fwd_next_have[id] = false;
        const Talk before = s.fwd_to[id];
        if (forward(s, id, before, s.fwd_next[id], stage, now)) return true;
    }
    if (usable && t.same(s.fwd_to[id])) {
        NXLOG_I(kTag, "Co-op skits: character %u: the authority's copy shows this member's scene %u (content %u), %.1f s after it was "
                "sent (seq %u)", id, t.scene, t.content, now - s.fwd_at[id], s.fwd_seq[id]);
        s.fwd_seq[id] = 0;
        return false;
    }
    if (intents::open(s.fwd_seq[id])) return true;
    if (!s.fwd_ended[id]) s.fwd_ended[id] = now;
    if (now - s.fwd_ended[id] < kShow) return true;
    NXLOG_W(kTag, "Co-op skits: character %u: this member's scene %u (content %u, seq %u) is not in the authority's copy %.1f s after "
            "its intent ended (refused there, or changed there since); the authority's scene %u (content %u)%s is set here", id,
            s.fwd_to[id].scene, s.fwd_to[id].content, s.fwd_seq[id], now - s.fwd_ended[id], t.scene, t.content,
            usable ? "" : " (no copy of it yet: when it comes)");
    s.fwd_seq[id] = 0;
    return false;
}

// A member: the authority's story talks written where this save differs.
void take(::Ctx* c, bool in_game) {
    State& s = st();
    const double now = qpc::seconds();
    if (now - s.scan_at < kScanEvery || !member_safe(in_game)) return;
    const double last_look = s.scan_at;
    s.scan_at = now;
    const uint8_t stage = session::area_stage();
    const uint64_t root = save_root();
    if (!root || stage == layout::kStageCloudIsland) return;
    // A record of this member's claims ran since the last look: an own change in that window is taken as its step (another writer
    // in the same window is refused by the authority's compare unless the authority still holds its base).
    const bool claimed = claims::last_run() >= last_look;
    size_t applied = 0;
    for (uint16_t id = 1; id < kIds; ++id) {
        const uint64_t at = record_of(root, id);
        if (!at) continue;
        const Talk here = read_talk(at);
        const Talk& t = s.theirs[id];
        const bool usable = s.known[id] && (id != kProfessor || s.professor_stage == stage);
        if (s.seen_valid && !here.same(s.seen[id]) && !(usable && here.same(t)))
            own_change(s, id, s.seen[id], here, stage, claimed, now);
        s.seen[id] = here;
        const bool forwarded = forward_holds(s, id, usable, t, stage, now);
        if (!usable || here.same(t)) continue;
        const bool again = s.is_stuck[id] && s.stuck[id].same(t);
        if (forwarded || now < s.hold[id] || applied == kApplyMax ||
            (again && (s.tries[id] >= kStuckTries || now - s.stuck_at[id] < kStuckRetry)))
            continue;
        guest::call(c, base() + kSetter, id, t.scene, t.content);
        if (t.on) {
            guest::wr<float>(at + kTimer, t.timer);
            guest::wr<uint8_t>(at + kTimerOn, 1);
        }
        s.seen[id] = read_talk(at);
        ++applied;
        s.is_stuck[id] = !s.seen[id].same(t);
        if (s.is_stuck[id]) {
            s.tries[id] = again ? static_cast<uint8_t>(s.tries[id] + 1) : 1;
            s.stuck[id] = t;
            s.stuck_at[id] = now;
            if (s.tries[id] >= kStuckTries)
                refuse::say(kStuckGivenUp, -1, "skits character %u given up: %u tries %.0f s apart left scene %u (content %u), not the "
                            "authority's %u (content %u); not tried again until the authority's changes", id, s.tries[id], kStuckRetry,
                            s.seen[id].scene, s.seen[id].content, t.scene, t.content);
            else
                NXLOG_W(kTag, "Co-op skits: character %u: the setter left scene %u (content %u), not the authority's %u (content %u); "
                        "tried again in %.0f s (%u/%u)", id, s.seen[id].scene, s.seen[id].content, t.scene, t.content, kStuckRetry,
                        s.tries[id], kStuckTries);
        } else if (again) {
            NXLOG_I(kTag, "Co-op skits: character %u took the authority's scene %u on try %u", id, t.scene, s.tries[id] + 1);
            s.tries[id] = 0;
        }
        if (applied == 1 || now - s.logged_at >= kLogGap)
            NXLOG_I(kTag, "Co-op skits: character %u's story talk set to the authority's: scene %u -> %u (content %u)", id, here.scene,
                    t.scene, t.content);
    }
    if (applied) s.logged_at = now;
    s.seen_valid = true;
}

}  // namespace

void on_skits_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    const uint8_t stage = r.u8();
    const uint16_t n = r.u16();
    if (!r.ok() || link::is_authority()) return;
    for (uint16_t i = 0; i < n; ++i) {
        const uint16_t id = r.u16();
        Talk t;
        t.scene = r.u16();
        t.content = r.u16();
        t.on = r.u8();
        const uint32_t timer_bits = r.u32();
        if (!r.ok()) return;
        if (id == 0 || id >= kIds) continue;
        std::memcpy(&t.timer, &timer_bits, sizeof t.timer);
        s.theirs[id] = t;
        s.known[id] = true;
        if (id == kProfessor) s.professor_stage = stage;
    }
}

bool valid_intent(const intents::Intent& it) {
    const uint32_t id = it.a & 0xffff, scene = it.a >> 16, before = it.b >> 16;
    return id >= 1 && id < kIds && scene <= kSceneMax && before <= kSceneMax;
}

intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool) {
    const uint16_t id = static_cast<uint16_t>(it.a);
    Talk to;
    to.scene = static_cast<uint16_t>(it.a >> 16);
    to.content = to.valid() ? static_cast<uint16_t>(it.b) : 0;
    const uint16_t before = static_cast<uint16_t>(it.b >> 16);
    const uint8_t stage = session::area_stage();
    if (stage == layout::kStageCloudIsland) return {intents::Verdict::Wait, 0, "the authority is on Cloud Island (its own talk records)"};
    if (id == kProfessor && it.stage != stage)
        return {intents::Verdict::Wait, 0, "the professor's story talk is the member's area's stage data: waits for the authority there"};
    const uint64_t at = record_of(save_root(), id);
    if (!at) return {intents::Verdict::Wait, 0, "no talk record here yet"};
    const Talk here = read_talk(at);
    if (here.same(to)) {
        NXLOG_I(kTag, "Co-op skits: node %u's story talk for character %u (scene %u, content %u) is this record's already", it.origin,
                id, to.scene, to.content);
        return {intents::Verdict::Done, 0, "the authority's record holds it already"};
    }
    if (here.scene != before) {
        NXLOG_W(kTag, "Co-op skits: node %u's story talk for character %u refused: it set scene %u (content %u) over its scene %u, the "
                "authority's is %u (content %u) (changed here since)", it.origin, id, to.scene, to.content, before, here.scene,
                here.content);
        return {intents::Verdict::Refused, 0, "the authority's scene is not the one the member's change was made over"};
    }
    guest::call(c, base() + kSetter, id, to.scene, to.content);
    const Talk got = read_talk(at);
    if (!got.same(to)) {
        NXLOG_W(kTag, "Co-op skits: node %u's story talk for character %u: the setter left scene %u (content %u), not its %u (content %u)",
                it.origin, id, got.scene, got.content, to.scene, to.content);
        return {intents::Verdict::Refused, 0, "the setter did not leave it in the authority's record"};
    }
    NXLOG_I(kTag, "Co-op skits: node %u's story talk set for the group: character %u scene %u -> %u (content %u), through the setter",
            it.origin, id, here.scene, to.scene, to.content);
    return {intents::Verdict::Applied, 0, "set through the game's setter"};
}

void tick(::Ctx* c, bool in_game) {
    if (!c) return;
    if (!link::in_session()) {
        if (st().seen_valid || !st().send_all) st() = State{};   // left the session: nothing kept
        return;
    }
    send(in_game);
    take(c, in_game);
}

bool story_talk(uint16_t id, uint16_t* scene, uint16_t* content, bool here_area) {
    if ((id == kProfessor && !here_area) || session::area_stage() == layout::kStageCloudIsland) return false;
    const uint64_t at = record_of(save_root(), id);
    if (!at) return false;
    const Talk t = read_talk(at);
    *scene = t.scene;
    *content = t.valid() ? t.content : 0;
    return true;
}

bool set_story_talk(::Ctx* c, uint16_t id, uint16_t scene, uint16_t content, bool here_area) {
    if (!c || scene > kSceneMax || (id == kProfessor && !here_area) || session::area_stage() == layout::kStageCloudIsland) return false;
    const uint64_t at = record_of(save_root(), id);
    if (!at) return false;
    guest::call(c, base() + kSetter, id, scene, content);
    return guest::rd<uint16_t>(at + kScene) == scene;
}

void member_ran(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from) {
    if (!c || !link::is_authority()) return;
    const uint16_t content = contentslists::content_id(sc, guest::rd<uint32_t>(rec + layout::kContentsRecEntry));
    struct Step {
        uint16_t who, scene;
    };
    std::vector<Step> steps;
    unsigned timed = 0, seen = 0;
    uint32_t stop = 0;
    const contentsactions::Walk w = contentsactions::each_action(sc, rec, [&](uint64_t at, uint32_t id, uint32_t) {
        ++seen;
        if (id == kActTimedTalk) {
            ++timed;
            NXLOG_W(kTag, "Co-op skits: record %s (ran on n%d) has a timed story talk 0x7df for character %u (scene %u): not made here "
                    "(its timer form is not read; the member's own look forwards it)", name.c_str(), from, guest::rd<uint32_t>(at + 4),
                    guest::rd<uint32_t>(at + 8) & 0xffff);
        } else if (id == kActTalk) {
            steps.push_back(Step{static_cast<uint16_t>(guest::rd<uint32_t>(at + 4)), static_cast<uint16_t>(guest::rd<uint32_t>(at + 8))});
        }
        return false;
    }, &stop);
    if (w != contentsactions::Walk::Ended) {
        // A part of the list could leave this save on a step the run went past: nothing is made, the member's look forwards it.
        if (!steps.empty() || timed)
            NXLOG_W(kTag, "Co-op skits: record %s ran on n%d: its action list %s after %u actions; its %zu story talks are not made here",
                    name.c_str(), from, w == contentsactions::Walk::Unknown ? journal::fmt("stopped at 0x%x (no known length)", stop).c_str()
                                                                            : "could not be read",
                    seen, steps.size());
        return;
    }
    for (const Step& t : steps) {
        uint16_t scene = 0, had = 0;
        if (!story_talk(t.who, &scene, &had)) {   // as apply_intent: those wait for the member's forward
            NXLOG_I(kTag, "Co-op skits: record %s (ran on n%d) story talk for character %u scene %u: %s: left to the member's forward",
                    name.c_str(), from, t.who, t.scene,
                    t.who == kProfessor ? "the professor's (stage data)" : "no talk record here, or on Cloud Island");
            continue;
        }
        const bool ok = set_story_talk(c, t.who, t.scene, content);
        uint16_t now_scene = 0, now_content = 0;
        story_talk(t.who, &now_scene, &now_content);
        NXLOG_I(kTag, "Co-op skits: record %s ran on n%d: its story talk for character %u made here too, scene %u (content %u) -> %u "
                "(content %u)%s", name.c_str(), from, t.who, scene, had, now_scene, now_content,
                ok ? "" : " (the setter did not leave the record's scene)");
    }
}

void on_session_change() { st() = State{}; }

void send_whole() { st().send_all = true; }

// Cloud Island sends nothing (send), so nothing is owed there.
bool whole_due() { return st().send_all && session::area_stage() != layout::kStageCloudIsland; }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::skits

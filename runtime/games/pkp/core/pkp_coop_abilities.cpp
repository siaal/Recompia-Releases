// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's abilities (pkp_coop_internal.h abilities): the unlocks such as the creature list and its menu entries
// are the group's. The bits are field 7 of the group record (pkp_coop_group.cpp), so every member's are the authority's; this part
// keeps what a member's own play does to them and the fix-ups a byte write does not make.
//
// The game, 2.0.1a. The bits live at save root + 0x4a26a8 (layout::kSaveAbilities): id 1..0xf9 is bit id & 7 of byte id >> 3. Writers
// (RE-Q9-Q10-pump.md 5.3, RE-Q7-Q8-fields.md 3.2):
//   quest effect 0x01  0x121bb8: up to 8 ids set (a complete's or a close's command; set B at state 3, set A at 4)
//   quest effect 0x19  0x1227fc: one id, +4 value 0 clears, else sets (quest 664 clears 99, quest 680 sets it again)
//   quest abilities    0x11a800: the close's listed ids, set
//   step action 2      0x10c0d0(_, x1): story-line step action, record *(x1 + 8): +4 the id (low byte), +6 s16 0 clears, else sets
//   step action 8      0x10c33c (row 8 of the step-action table 0x322d658; c_006.cpp 0x10c33c..0x10c4b4): the next tier of a
//                      ladder: tier 3 when the check 0x113f10(0x68, 0xff) is on, else 2 for 0x67, else 1 for 0x66, else 0; sets id
//                      *(u8*)(main + 0x280805c + tier) (ids 102..105), the map refresh for 0x95 / 0x96, the play report, then
//                      0x2f50e8(player, the tier's stat delta, 0, 1, 1) on the local player (a gauge raise, not an ability)
//   stage start        0x11a100: unless 0x257e44() bit 0 (not read), sets every id 1..0xf9 that is off and whose table row
//                      (slot 0xa5) asks for it, with the play report
//   script command     0x12c35c(x0 = its words): +4 u32 the id (low byte, 1..0xf9), +8 u32 1 sets / 2 clears, any other value
//                      writes nothing; then, for ids 0x95 and 0x96, the map refresh below; then the play report 0x1137158(id)
// Every writer of ids 0x95 and 0x96 then refreshes the map: `*(main+0x3561960) + 0x16b4 = 1` (when that object is there) and
// 0x1042fa8(*(*(main+0x3561780) + 0x1200)) (when that one is), V in the lift of 0x12c35c (c_006.cpp 0x12c424..0x12c458), as
// 0x121bb8 and 0x1227fc do (RE-Q9-Q10 5.3). Readers: the ability check 0x113f10, live.
//
// Who writes what in a session:
//   0x11a100 runs at every process's stage start, a member's too: its writes there are not held or asked, so the record puts the
//   group's bits back (the authority's own stage start runs the same writer on the group's save).
//   the quest effects 0x01 / 0x19 and the close's 0x11a800 do not run on a member: its pump is held (pkp_coop_memberhold.cpp) and
//   its own steps leave those kinds out (pkp_coop_story_steps.cpp), so the bits a step of the authority left reach it by the record
//   alone; an old step a member takes late (quest 664 after the group passed 680) cannot take an ability from the group. Nothing is
//   asked for them.
//   step actions 2 and 8 run on a member for its own story line step (the line goes to the authority, which steps it and runs the
//   action there, pkp_coop_events.cpp): the write is held over the record (group::hold) until the record shows it, renewed while a
//   line of this member's is still asked of the authority (events::asking_lines: up to 2 min, the authority steps a line only in its
//   area); once no line is asked the hold runs out and the record's bit is taken. Step action 8's id is worked out here as the game
//   does, before the game's write (the tier reads the bits it writes).
//   script command 0x12c35c runs in the talker's talk, on its process alone: on a member the write is held and asked of the
//   authority (AbilitySet), which runs the same command through the game's own function (the refresh and the report with it); asked
//   again every kAgain while the record does not show it, let go when the hold ends (the authority's story wrote the bit since). A
//   clear (value 2) is asked as a set is: the talk is the member's, and no other writer of the group would make it.
// Before the record's bits first arrive (the frames between a member's world load and the first GroupState) a member's writers
// write its own save's bits as the game does; the arrival then replaces them. A talk's write (0x12c35c) in that window is noted, and
// once the record is here each one the record does not show is held and asked as a later one is (census A-015: it was lost). The
// story's writes in that window are not asked (the authority's story makes them for the group).
// After the record wrote a member's bits (Field::applied), this part makes at its next tick what the writers make beside the byte:
// the map refresh when id 0x95 or 0x96 changed (at an area entry too), and, for a live write, a line in the message log for the ids
// that turned on and were not this member's own held write ("<the authority's player> unlocked ..."; the authority's story or another
// member's ask wrote them: the record carries no origin, so another member's talk is named as the authority's until slice 4 puts the
// presentation on the player who caused it). The record's first write after a join (the frame its bits arrive) is said in no line:
// what the group had before this member came is not news. The authority says the line for a member's AbilitySet it ran, naming that
// member; its own story's writes get none (the game's own writer ran there).
// The ability check 0x113f10 makes a visitor read some abilities from the host's join-time record instead of these bits; on a co-op
// member it reads its own (on_check), so the group's abilities count there as they do offline.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include <bitset>
#include <cstring>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::abilities {

namespace {

constexpr const char* kTag = "pkp";
constexpr group::Domain kField = group::Domain::Abilities;
constexpr uint32_t kIdMax = 0xf9;
constexpr uint64_t kScriptFn = 0x12c35c;                  // script command: (words) +4 u32 id, +8 u32 1 set / 2 clear
constexpr uint64_t kScriptId = 4, kScriptValue = 8;
constexpr uint32_t kSet = 1, kClear = 2;
constexpr uint64_t kStepRecord = 8, kStepId = 4, kStepValue = 6;   // step action 2: record *(x1 + 8): +4 id, +6 s16 0 clears
constexpr uint64_t kCheckFn = 0x113f10;                   // (id, 0xff) -> bit 0: the ability check
constexpr uint64_t kTierTable = 0x280805c;                // main +: u8 per tier 0..3 (bytes 66 67 68 69), the id step action 8 sets
constexpr uint32_t kTierAsked = 3;                        // step action 8 asks about table[0..2]: tier n + 1 when table[n] is on (the highest wins)
// The ability writers' map refresh test is one compare in all seven copies (RE-Q20): `(id + 107) & 0xff <= 1`, true for 0x95 and
// 0x96 only, no table behind it. The words at 0x12c3d0 (in 0x12c35c) are checked at start-up (log only).
constexpr uint64_t kMapCompare = 0x12c3d0;
constexpr uint32_t kMapCompareWords[4] = {0x68ae0111, 0x081d0012, 0x1f050071, 0x49020054};   // add w8,w19,#0x6b; and w8,w8,#0xff; cmp w8,#1; b.ls
constexpr uint64_t kMapFlagObj = 0x3561960, kMapFlag = 0x16b4;     // *(main + kMapFlagObj) + kMapFlag = 1
constexpr uint64_t kMapOwner = 0x1200, kMapRefresh = 0x1042fa8;    // 0x1042fa8(*(*(main + layout::kUiOwner) + kMapOwner))
constexpr double kAgain = 5.0;   // a member: an asked write the record does not show is asked again

// The abilities a line names (pkp_strings_table.h); any other is "something new".
struct Name {
    uint16_t id;
    strings::Str name;
};
constexpr Name kNames[] = {{17, strings::Str::CoopAbilityCreatureList}, {76, strings::Str::CoopAbilityCreatureList},
                           {10, strings::Str::CoopAbilityWater},        {55, strings::Str::CoopAbilityWater},
                           {101, strings::Str::CoopAbilityWater}};

struct State {
    // A member.
    std::bitset<kIdMax + 1> waiting;   // ids asked of the authority that the record does not show yet
    uint8_t asked[kIdMax + 1] = {};    // per id: the value asked (kSet / kClear)
    double asked_at = -1e9;
    std::bitset<kIdMax + 1> early;     // ids this member's talk wrote before the record's bits first arrived: asked once they are here
    uint8_t early_value[kIdMax + 1] = {};
    std::bitset<kIdMax + 1> stepped;   // ids this member's own line step wrote, held while its line is asked
    uint8_t step_value[kIdMax + 1] = {};
    double stepped_at[kIdMax + 1] = {};
    bool refresh = false;              // the record changed id 0x95 or 0x96: the map refresh is due
    bool baseline = true;              // the record's bits have not arrived yet: their first write is the join's, said in no line
    std::vector<uint16_t> turned_on;   // live record writes that turned an id on: their line is due
    std::string last_line;
    bool logged_check = false;
    // The authority.
    alignas(8) uint8_t words[0x10] = {};   // a member's script command, guest-readable
};
State& st() {
    static State s;
    return s;
}

size_t byte_of(uint32_t id) { return id >> 3; }
uint8_t bit_of(uint32_t id) { return static_cast<uint8_t>(1u << (id & 7)); }
bool map_refresh_id(uint32_t id) { return ((id + 107) & 0xff) <= 1; }   // the game's own compare (RE-Q20)

// Log only: the compare is read from the game's code once, so a build whose refresh test changed is said at once.
void check_map_compare() {
    static bool done = false;
    if (done) return;
    done = true;
    uint32_t w[4] = {};
    bool same = guest::ok(base() + kMapCompare, sizeof w);
    for (unsigned i = 0; same && i < 4; ++i) {
        w[i] = guest::rd<uint32_t>(base() + kMapCompare + 4 * i);
        same = w[i] == kMapCompareWords[i];
    }
    if (same) NXLOG_I(kTag, "Co-op abilities: the map-refresh compare at main+0x%llx is the one this was derived from",
                      static_cast<unsigned long long>(kMapCompare));
    else NXLOG_W(kTag, "Co-op abilities: ability map-refresh compare changed: the refresh id set must be re-derived "
                       "(main+0x%llx: %08x %08x %08x %08x)", static_cast<unsigned long long>(kMapCompare), w[0], w[1], w[2], w[3]);
}

bool valid(uint32_t id) { return id >= 1 && id <= kIdMax; }

uint64_t bits_at() {
    const uint64_t root = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return root && guest::ok(root + layout::kSaveAbilities, layout::kAbilityBytes) ? root + layout::kSaveAbilities : 0;
}
bool on_here(uint64_t at, uint32_t id) { return guest::rd<uint8_t>(at + byte_of(id)) & bit_of(id); }
bool in_record(uint32_t id) { return group::byte(kField, byte_of(id)) & bit_of(id); }
bool record_shows(uint32_t id, uint8_t value) { return in_record(id) == (value == kSet); }

// A member's own write of id (value kSet / kClear), held over the record so the record does not take it back before it shows it.
void hold(uint32_t id, uint8_t value) { group::hold(kField, byte_of(id), bit_of(id), value == kSet ? bit_of(id) : 0); }

void ask(uint32_t id, uint8_t value) {
    link::to_authority(wire::Type::AbilitySet, wire::Writer(link::self()).u8(static_cast<uint8_t>(id)).u8(value).take());
}

// The map refresh the writers of ids 0x95 / 0x96 make (0x12c35c's own tail).
void refresh_map(::Ctx* c) {
    const uint64_t flags = guest::rd<uint64_t>(base() + kMapFlagObj);
    if (flags && guest::ok(flags + kMapFlag, 1)) guest::wr<uint8_t>(flags + kMapFlag, 1);
    const uint64_t ui = guest::rd<uint64_t>(base() + layout::kUiOwner);
    const uint64_t map = ui && guest::ok(ui + kMapOwner, 8) ? guest::rd<uint64_t>(ui + kMapOwner) : 0;
    if (map) guest::call(c, base() + kMapRefresh, map);
    NXLOG_I(kTag, "Co-op abilities: the group's record changed ability 0x95 / 0x96 here; the map refreshed (%s)", map ? "both" : "flag only");
}

const char* name_of(uint16_t id) {
    for (const Name& n : kNames)
        if (n.id == id) return strings::get(base(), n.name);
    return nullptr;
}

// A line naming what `node`'s player unlocked; the same line twice in a row (the creature list is two ids) is said once.
void unlocked_line(uint16_t id, uint8_t node) {
    State& s = st();
    const char* name = name_of(id);
    const std::string who = notice::name_of(node);
    const std::string text = name ? strings::fmt(base(), strings::Str::CoopAbilityNamed, who, name)
                                  : strings::fmt(base(), strings::Str::CoopAbilityNew, who);
    if (text == s.last_line) return;
    s.last_line = text;
    notice::post(text);
}

// A member's own line step wrote id: held over the record while the line is asked (tick renews it).
void step_hold(uint32_t id, uint8_t v, const char* by) {
    if (record_shows(id, v)) return;
    State& s = st();
    hold(id, v);
    s.stepped.set(id);
    s.step_value[id] = v;
    s.stepped_at[id] = qpc::seconds();
    NXLOG_I(kTag, "Co-op abilities: ability %u %s by this player's story line step (%s); held while the line is asked of the authority",
            id, v == kSet ? "set" : "cleared", by);
}

}  // namespace

int on_script(::Ctx* c) {
    if (!quests::member_rules()) return 0;   // the authority, a game outside a session
    const uint64_t words = c->x[0];
    if (!guest::ok(words, kScriptValue + 4)) return 0;
    const uint32_t id = guest::rd<uint32_t>(words + kScriptId) & 0xff;
    const uint32_t value = guest::rd<uint32_t>(words + kScriptValue);
    if (!valid(id) || (value != kSet && value != kClear)) return 0;   // the command's own guards: it writes nothing
    State& s = st();
    const uint8_t v = static_cast<uint8_t>(value);
    if (!group::have(kField)) {   // no record yet: asked once it is here
        s.early.set(id);
        s.early_value[id] = v;
        NXLOG_I(kTag, "Co-op abilities: ability %u %s by this player's talk before the group's record arrived; asked once it is here", id,
                v == kSet ? "set" : "cleared");
        return 0;
    }
    hold(id, v);
    if (record_shows(id, v) || (s.waiting.test(id) && s.asked[id] == v)) return 0;
    s.waiting.set(id);
    s.asked[id] = v;
    s.asked_at = qpc::seconds();
    ask(id, v);
    journal::Rec(journal::Area::Sync, "ability ask")
        .in("id=%u %s by this player's talk (script 0x12c35c)", id, v == kSet ? "set" : "cleared")
        .out("held over the group's record, asked of the authority")
        .note("its end: an \"ability shown\" line");
    return 0;   // the game's own write runs too, so this talk sees it at once
}

int on_line_step(::Ctx* c) {
    if (!quests::member_rules() || !group::have(kField) || !guest::ok(c->x[1] + kStepRecord, 8)) return 0;
    const uint64_t rec = guest::rd<uint64_t>(c->x[1] + kStepRecord);
    if (!rec || !guest::ok(rec, kStepValue + 2)) return 0;
    const uint32_t id = guest::rd<uint16_t>(rec + kStepId) & 0xff;
    if (!valid(id)) return 0;
    step_hold(id, guest::rd<int16_t>(rec + kStepValue) ? kSet : kClear, "step action 2");
    return 0;
}

int on_tier_step(::Ctx* c) {
    if (!quests::member_rules() || !group::have(kField)) return 0;
    uint32_t tier = 0;
    for (uint32_t n = 0; n < kTierAsked; ++n)
        if (guest::call(c, base() + kCheckFn, guest::rd<uint8_t>(base() + kTierTable + n), 0xff) & 1) tier = n + 1;
    const uint32_t id = guest::rd<uint8_t>(base() + kTierTable + tier);
    if (valid(id)) step_hold(id, kSet, "step action 8");
    return 0;
}

int on_check(::Ctx* c) {
    // The ability check 0x113f10(id, member) (121 callers, 0x377cc(id) = (id, 0xff) has 652 more): row flag bit 0 answers 1, offline
    // (GM+0x90 bit 0 clear) or a visitor whose host index 0x27eae0() is above 3 reads this save's own bits (save root + 0x4a26a8),
    // flag bit 1 on Cloud Island answers 1, an explicit member 0..3 reads that member's record (its own bits for this player's index).
    // Member 0xff with flag bit 2 reaches this `tbz w8, #2, 0x114048` (w8 = GM+0x90): set, a visitor reads the host's member record
    // R+0x14c2a40 + host index * 0xb8 + 0x51 + id / 8 (0xb19d8), a snapshot the host builds at session start and sends only at a join,
    // so an ability the group got after the join stayed off there (a teammate's PC menu lacked the Environment Level panel, ability
    // 133). A co-op member's own bits are the group's (the record): bit 2 cleared, the check takes the own-bits branch, as offline. w8
    // is reloaded at 0x114048, nothing else reads it. Every other case never reaches this site.
    if (link::standing() != link::Standing::Member || !(c->x[8] & layout::kSessionVisitor)) return 0;
    c->x[8] &= ~static_cast<uint64_t>(layout::kSessionVisitor);
    State& s = st();
    if (!s.logged_check) {
        s.logged_check = true;
        NXLOG_I(kTag, "Co-op abilities: the ability check (ability %u) answers from this member's own bits, not the host's join-time record",
                static_cast<unsigned>(c->x[19] & 0xff));
    }
    return 0;
}

void on_set_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r) {
    const uint32_t id = r.u8();
    const uint8_t value = r.u8();
    journal::Rec rec(journal::Area::Sync, "ability set");
    rec.in("id=%u %s, asked by node %d (its talk)", id, value == kSet ? "set" : "clear", from);
    if (!r.ok()) {
        rec.refused("the message is cut short");
        return;
    }
    if (!link::is_authority()) {
        rec.refused("this process is not the authority");
        return;
    }
    if (!valid(id) || (value != kSet && value != kClear)) {
        rec.refused("not an ability id or value the command takes");
        return;
    }
    const uint64_t at = bits_at();
    if (!at) {
        rec.refused("no save here");
        return;
    }
    if (on_here(at, id) == (value == kSet)) {
        rec.out("already so in the group's save");
        return;
    }
    State& s = st();
    std::memset(s.words, 0, sizeof s.words);
    const uint32_t args[2] = {id, value};
    std::memcpy(s.words + kScriptId, args, sizeof args);
    guest::call(c, base() + kScriptFn, reinterpret_cast<uint64_t>(s.words));
    const bool done = on_here(at, id) == (value == kSet);
    rec.out("run here through the script command 0x12c35c: the bit is %s", on_here(at, id) ? "on" : "off")
        .expect(value == kSet ? "on" : "off")
        .ok(done);
    if (done && value == kSet) unlocked_line(static_cast<uint16_t>(id), origin);
}

void on_applied(const uint8_t* before, const uint8_t* after, size_t n, bool live) {
    State& s = st();
    for (size_t b = 0; b < n; ++b) {
        const uint8_t changed = before[b] ^ after[b];
        if (!changed) continue;
        for (unsigned k = 0; k < 8; ++k) {
            if (!(changed >> k & 1)) continue;
            const uint32_t id = static_cast<uint32_t>(b * 8 + k);
            if (map_refresh_id(id)) s.refresh = true;
            if (live && !s.baseline && (after[b] >> k & 1) && !group::held(kField, b, static_cast<uint8_t>(1u << k)))
                s.turned_on.push_back(static_cast<uint16_t>(id));
        }
    }
}

void tick(::Ctx* c) {
    State& s = st();
    check_map_compare();
    s.baseline = !group::have(kField);   // after the group record's tick: a write in the frame the bits arrive is still the join's
    if (!quests::member_rules()) s.early.reset();
    if (!s.baseline && s.early.any()) {   // the talk's writes made before the record: each one asked now, as a later one is
        for (uint32_t id = 1; id <= kIdMax; ++id) {
            if (!s.early.test(id)) continue;
            const uint8_t v = s.early_value[id];
            journal::Rec r(journal::Area::Sync, "ability ask");
            r.in("id=%u %s by this player's talk before the group's record arrived", id, v == kSet ? "set" : "cleared");
            if (record_shows(id, v)) {
                r.out("the group's record shows it already").ok(true);
                continue;
            }
            hold(id, v);
            s.waiting.set(id);
            s.asked[id] = v;
            s.asked_at = qpc::seconds();
            ask(id, v);
            r.out("held over the group's record, asked of the authority").note("its end: an \"ability shown\" line");
        }
        s.early.reset();
    }
    if (s.refresh) {
        s.refresh = false;
        refresh_map(c);
    }
    for (uint16_t id : s.turned_on) unlocked_line(id, static_cast<uint8_t>(link::authority()));
    if (!s.turned_on.empty())
        NXLOG_I(kTag, "Co-op abilities: %zu abilities the group's record turned on here", s.turned_on.size());
    s.turned_on.clear();
    const double now = qpc::seconds();
    if (s.stepped.any()) {
        const bool asking = events::asking_lines();
        for (uint32_t id = 1; id <= kIdMax; ++id) {
            if (!s.stepped.test(id)) continue;
            if (record_shows(id, s.step_value[id])) s.stepped.reset(id);   // the authority's step of the line wrote it too
            else if (asking || now - s.stepped_at[id] < kAgain) hold(id, s.step_value[id]);   // the line's first ask is a frame later
            else s.stepped.reset(id);   // no line asked any more: the hold runs out, the record's bit is taken
        }
    }
    if (s.waiting.none()) return;
    std::vector<uint32_t> again;
    for (uint32_t id = 1; id <= kIdMax; ++id) {
        if (!s.waiting.test(id)) continue;
        const char* how = s.asked[id] == kSet ? "set" : "cleared";
        if (record_shows(id, s.asked[id])) {
            s.waiting.reset(id);
            journal::Rec(journal::Area::Sync, "ability shown")
                .in("id=%u %s by this player's talk", id, how)
                .out("the group's record shows it")
                .ok(true);
        } else if (group::held(kField, byte_of(id), bit_of(id))) {
            again.push_back(id);
        } else {
            s.waiting.reset(id);
            journal::Rec(journal::Area::Sync, "ability shown")
                .in("id=%u %s by this player's talk", id, how)
                .refused("the group's record never showed it before the hold ran out; the record's bit taken here");
        }
    }
    if (again.empty() || now - s.asked_at < kAgain) return;
    s.asked_at = now;
    for (uint32_t id : again) ask(id, s.asked[id]);
}

void on_session_change() {
    State& s = st();
    s.waiting.reset();
    s.stepped.reset();
    s.refresh = false;
    s.baseline = true;
    s.turned_on.clear();
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::abilities

// The digests' reader (pkp_coop_digest.cpp): the ability bits as the save has them now.
namespace nxrt::games::pkp::coop::digest {

bool abilities(Entries& out) {
    const uint64_t at = coop::abilities::bits_at();
    if (!at) return false;
    for (uint32_t id = 1; id <= coop::abilities::kIdMax; ++id)
        if (coop::abilities::on_here(at, id)) out.push_back({id, 1});
    return true;
}

}  // namespace nxrt::games::pkp::coop::digest

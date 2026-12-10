// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's group record (pkp_coop_internal.h group). The shared save fields whose truth is the authority's,
// held in our own memory with sequence numbers and brought into the save of every process at every area load and on change.
//
// Why (modding-docs coop-v2/sync-overhaul PLAN.md 3.1-3.3, RE-Q1-Q2-stage-entry.md): an area move is, on every process, a save
// (maybe: the pre-trip save at GM+0x78 needs mask bit 28, and its result is not looked at), a reset of the save block and a reload
// of CMNDAT. So a value that only save memory held can go back to the last disk save at any move, on the authority too, and a
// member's copy of a field the authority's story wrote was only as good as the last message. The record holds those fields outside
// save memory; save memory is only where they are applied. Between sessions it lives in the group-state file, which travels with
// the save copy (pkp_coop_groupfile.cpp).
//
// The fields (CMNDAT, save root R +; offsets checked in the m_story serializer 0x5d7520 and the writers, gate G3 in
// RE-Q7-Q8-fields.md section 8):
//   1 town flags     R+0x4a27cc  u8 per chara index, 0x400 (m_charaTownFlag): effects 0x06 (bit 3) and 0x37 (bit 6) set or clear,
//                                story-line step action 6 (0x10c270) bit 0; the talk conditions and 0x115ee4 read it live (bit 4, a
//                                move pending, is acted on only by 0x115ee4, which skips a visitor: harmless as copied)
//   2 town targets   R+0x4a32e0  u8 per chara index, 0x400 (m_targetStageForEnableMoveStage): step action 6 writes 0
//   3 stage flags    R+0x4a26cc  8 bytes per stage 0..31 (m_storyStageUniqueFlag): effects 0x2d (bit 2) and 0x38 (bit 3) set or
//                                clear the byte of the running process's stage GM+0x18 (0x11b4a0, 0x123160)
//   4 mission UI     R+0x4a4100  u8 per mission row 1..200 (m_storyQuestUIState): the quest UI rows of a played scene, moved to 3
//                                or 5 by 0x1188c0
//   5 trainer level  R+0x4a4400  u8 (m_trainerLevel): story-line step action 5 (0x10c248, += 1); the rank condition 0xaf0 reads it
//   6 story flags    R+0x4a26c8  flags 1..20, bit n & 7 of byte n >> 3 (m_storyCtrlFlag): contents action 0xbbd (0x12c46c) sets
//                                at value 1, clears otherwise; contents condition 0x32 reads it
//   7 abilities      R+0x4a26a8  ids 1..0xf9, bit id & 7 of byte id >> 3, 0x20 bytes: quest effects 0x01 (0x121bb8) and 0x19
//                                (0x1227fc), step actions 2 (0x10c0d0) and 8 (0x10c33c), the close's quest abilities 0x11a800,
//                                the stage start's 0x11a100 and script command 0x12c35c set them, 0x1227fc, 0x10c0d0 and 0x12c35c also clear them; the ability check 0x113f10 reads
//                                them live (on a member its own bits, pkp_coop_abilities.cpp)
//   8 story lines    R+0x4a4410  b * 0x10 for line b 1..0xfe, the bytes +8..+0xd (m_StoryId u16, m_StoryCounter s16 the step,
//                                m_StoryConditionFlags u16; +0..+7 of each entry are not directory data): the event bus 0x10d260
//                                sets the condition bits, 0x10b580 steps the line and runs that step's actions, 0xb2f00 starts
//                                lines at the stage start (RE-Q9-Q10-pump.md 2, pkp_coop_events.cpp)
//   9 save flag      R+0xa0      bit 0 (step action 9; L, the CMNDAT header copy): bit 1 is the per-process unclean-exit flag, not ours
//  10 area levels    R+0x741494  u8 per stage 0..31 (m_developmentLevel), without stage 0 and Cloud Island (a member's own island):
//                                a visitor's getter 0x58042c reads the mirror R+0x1718490, which the game's own replication (kind
//                                0x16, 0x548e60 -> 0x57f1ac) fills only late after a join (26 s and 77 s in two logs); the record
//                                writes both copies (the level-up cue the kind-0x16 apply plays: pkp_coop_levels.cpp). That
//                                replication keeps running and can reach a member before the record's next look does, so a
//                                member's live take only raises a level (Field::rises); an area entry's apply writes the record's value
//  11 stage states   R+0x4a2bcc  8 bytes per stage 0..31 (m_storyStageState), bit 0 of byte stage * 8 and bit 1 of byte 0x10 only:
//                                contents action 0x122a (0x12e1d0) and event command 0x9f (0x44a724) set bit 0 for the stage's story
//                                building in state 1 and clear it for state 2, together with the building's own state (vt+0x2b0);
//                                quest effect 0x22 (0x122a8c, stage 2) sets bit 1 of byte 0x10. Both run on the authority alone (its
//                                contents scheduler; effect class N), so a member's bit stayed what its own save held, and a member
//                                that hosts next carried that bit into the group's world (history census row 1, E4). The building
//                                itself is world state: a member sees the authority's building, so the authority's bit is the one
//                                that matches it (the PC object's 0x114c1c reads the bit live; IMPL-3b-record.md "Left for 3c" held
//                                this field back for a byte-only apply on the authority's own world, which this is not)
//  12 home areas     R+0x6d7775  0x34 bytes per stage 0..31 (m_stageHistoryVer2), bit 2 of byte stage * 0x34 only, stages 1..31
//                                but Cloud Island (each player's own island): a home registered in that stage. Its only setters
//                                (the registered point gimmick 0x7df8b0 / 0x7e02e8) run for the current stage and never on a
//                                visitor, and its registered point is one record per stage of the world (STGDAT R+0xa31698), so the
//                                group world's homes are the authority's bits. The map / Return Home page reads them (0xabe940) on a
//                                member too once its role rows "home" answer as the host (#1201; before, a member read the live
//                                stage check 0xabe980, true for the current stage alone); those rows wait for this field's copy
//                                (pkp_coop_role.cpp Ready::HomeAreas). Bit 4 of the same byte (visited) is pkp_coop_unlocks.cpp's
// Not in the record: the personal effect bytes of kinds 02, 03, 1e, 1f and 30 (today's union parts recipes, unlocks and tutorials own
// three of them).
// Every one is "authority + sequence, never union" (PLAN.md 3.5): an area load can give any of them an older value back, and most have
// a writer that clears or lowers them (the area levels' setter 0x5804ec, from the level-up flow 0xefdfd0, and 0x57f1ac only raise
// them as read). Of the ordered ones, the story lines take a member's further line at its join (its asks, pkp_coop_events.cpp:
// "highest wins once"); the trainer level and the area levels take no join ask: every member's save is a copy of the group's save
// (launcher coop_save.rs, the newest copy hosts), so at a join a member's own copy holds no higher value than the record, and what a
// member's own play raises in a session (a line step's +1, step action 5) is put back to the record's. Only the area levels have a
// visitor mirror (RE-Q7-Q8-fields.md 2.1); a field with one (mirror != 0) is written in both copies on a visitor,
// so its readers see it and the member's save keeps it (PLAN.md 3.4 rule 3).
//
// Who does what:
//   the authority  keeps the record. At loader state 0xc of each of its area loads (0xb2874, on_stage_data) it applies the record
//                  to its save: a move whose pre-trip save did not run reloaded older bytes. That is after the CMNDAT read and before
//                  the stage start 0xb2920, whose story lines run their step 0 actions (0xb2f00 -> 0x10aaa8 -> 0x10afc0: stage
//                  flags, the trainer level's +1, the town record) on the record's bytes, and before 0xb4240 replays the messages
//                  its trip window held (a member's StoryFlagSet, AbilitySet and StoryLines write its save there). So what the load
//                  writes lands on top and the next look takes it. At each look outside its trip window with its player in the
//                  world, it reads its save, and a field that changed takes the next sequence number and goes to the members
//                  (GroupState: the changed fields, and all of them at a member's pull and every kAllEvery). Its first load seeds
//                  the record: from the group-state file when the save has one, else from its own save. It keeps the record while
//                  it plays alone (the next session and the file use it).
//   a member       keeps the authority's copy (each field the newest sequence), applies it at each 0xb4240 (after the held
//                  GroupState messages ran, so the copy is the newest) and, once a frame at a safe moment (it can walk and talks to
//                  no one; the live fields at any moment), wherever its save differs: its own writers (the story's contents
//                  actions that run on its process, its replayed steps) are put back to the group's. What it asked the authority
//                  for (a story flag: StoryFlagSet; an ability its talk set or cleared: AbilitySet; its own line step: StoryLines)
//                  is held over the copy until the copy has it or kHoldFor passes (hold(), hold_bytes(); a load that lost it gets
//                  it back). After a write the field's part hears what its readers' copy held before and after (Field::applied),
//                  for the fix-ups a byte write does not make (the map refresh of abilities 0x95 / 0x96, the level-up cue). Its
//                  copy is dropped when it joins or leaves a session: the next copy comes from the next pull.
// A member never changes the record; only the authority's save does.
// The digests' pull (pkp_coop_digest.cpp, pull_field): a member whose digest of a field's domain differs for good lets go of every
// hold on that field and writes the copy over its save at the next safe moment (a live field at the next tick) with no rise rule
// (the authority is the truth, an area level above the record's comes down too), with one line of what it wrote.
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_schema.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::group {

namespace {

constexpr const char* kTag = "pkp";

// The group's bits of byte j of a field (nullptr in the row: every bit).
uint8_t story_flag_bits(size_t j) {   // flags 1..20 of m_storyCtrlFlag (bits 1..20 of the four bytes read as one u32)
    constexpr uint8_t kBits[layout::kStoryFlagBytes] = {0xfe, 0xff, 0x1f, 0x00};
    return j < layout::kStoryFlagBytes ? kBits[j] : 0;
}
uint8_t ability_bits(size_t j) {   // ids 1..0xf9
    return j == 0 ? 0xfe : j + 1 == layout::kAbilityBytes ? 0x03 : 0xff;
}
uint8_t line_bits(size_t j) {   // lines 1..0xfe, each entry's +8..+0xd
    const size_t b = j / layout::kStoryLineSize, at = j % layout::kStoryLineSize;
    return b >= 1 && b <= layout::kStoryLineMax && at >= layout::kStoryLineData && at < layout::kStoryLineDataEnd ? 0xff : 0;
}
uint8_t save_flag_bits(size_t) { return layout::kSaveFlagStory; }
uint8_t level_bits(size_t j) { return j == 0 || j == layout::kCloudStage ? 0 : 0xff; }
uint8_t stage_state_bits(size_t j) {   // each stage's building bit, and quest effect 0x22's bit of stage 2's byte
    if (j % layout::kStoryStageStride) return 0;
    return j == layout::kStoryStageEffectByte ? layout::kStoryStageBuilt | layout::kStoryStageEffect22 : layout::kStoryStageBuilt;
}
uint8_t home_area_bits(size_t j) {   // each stage's home bit, stages 1..31 but Cloud Island
    const size_t stage = j / layout::kStageHistoryStride;
    if (j % layout::kStageHistoryStride || stage == 0 || stage == layout::kCloudStage) return 0;
    return layout::kStageHistoryHome;
}

// The group bits that differ between two copies of a field, for its lines: " s<stage>+" / " s<stage>-" for a stage's bit,
// " effect22+" / " effect22-" for quest effect 0x22's bit of the stage states.
std::string stage_state_diff(const uint8_t* was, const uint8_t* now) {
    std::string out;
    for (size_t j = 0; j < layout::kStoryStageStateBytes; j += layout::kStoryStageStride) {
        const uint8_t d = static_cast<uint8_t>((was[j] ^ now[j]) & stage_state_bits(j));
        if (d & layout::kStoryStageBuilt) out += journal::fmt(" s%zu%c", j / layout::kStoryStageStride, (now[j] & layout::kStoryStageBuilt) ? '+' : '-');
        if (d & layout::kStoryStageEffect22) out += journal::fmt(" effect22%c", (now[j] & layout::kStoryStageEffect22) ? '+' : '-');
    }
    return out;
}
std::string home_area_diff(const uint8_t* was, const uint8_t* now) {
    std::string out;
    for (size_t j = 0; j < layout::kStageHistoryStages * layout::kStageHistoryStride; j += layout::kStageHistoryStride)
        if ((was[j] ^ now[j]) & home_area_bits(j))
            out += journal::fmt(" s%zu%c", j / layout::kStageHistoryStride, (now[j] & layout::kStageHistoryHome) ? '+' : '-');
    return out;
}

struct Field {
    Domain id;
    const char* name;
    uint64_t own;               // save root +: the field's first byte in this process's own save
    uint64_t mirror;            // save root +: the copy a visitor's readers read (0: none)
    size_t size;
    uint8_t (*bits)(size_t j);  // the group's bits of byte j (nullptr: every bit)
    bool live;                  // a member writes it at any moment, not only when it can walk and talks to no one: its readers test
                                // it live and no screen caches it (RE-Q7-Q8-fields.md 2.2: the story flags, contents condition 0x32;
                                // the ability check 0x113f10; the level getter 0x58042c the PC press waits on)
    bool rises;                 // a member's live take never lowers a byte (the game's own replication may be ahead of the copy);
                                // its mask bytes are 0 or 0xff, so a byte is one value
    Applied applied;            // a member: told what its readers' copy held before and after a write (nullptr: no fix-ups)
    std::string (*diff)(const uint8_t* was, const uint8_t* now);   // the group bits that changed, named, for the field's own lines
                                                                   // (its change, send, arrival and write; nullptr: none)
};
constexpr Field kFields[] = {
    {Domain::TownFlags, "town flags", layout::kSaveTownFlags, 0, layout::kTownRecordBytes, nullptr, false, false, nullptr, nullptr},
    {Domain::TownTargets, "town targets", layout::kSaveTownTargets, 0, layout::kTownRecordBytes, nullptr, false, false, nullptr, nullptr},
    {Domain::StageFlags, "stage flags", layout::kSaveStageFlags, 0, layout::kStageFlagsBytes, nullptr, false, false, nullptr, nullptr},
    {Domain::MissionUi, "mission UI", layout::kSaveMissionUi, 0, layout::kMissionUiBytes, nullptr, false, false, nullptr, nullptr},
    {Domain::TrainerLevel, "trainer level", layout::kSaveTrainerLevel, 0, 1, nullptr, false, false, nullptr, nullptr},
    {Domain::StoryFlags, "story flags", layout::kSaveStoryFlags, 0, layout::kStoryFlagBytes, &story_flag_bits, true, false, nullptr,
     nullptr},
    {Domain::Abilities, "abilities", layout::kSaveAbilities, 0, layout::kAbilityBytes, &ability_bits, true, false, &abilities::on_applied,
     nullptr},
    {Domain::StoryLines, "story lines", layout::kSaveStoryLines, 0, layout::kStoryLinesBytes, &line_bits, false, false, nullptr, nullptr},
    {Domain::SaveFlag, "save flag", layout::kSaveFlags, 0, 1, &save_flag_bits, false, false, nullptr, nullptr},
    {Domain::AreaLevels, "area levels", layout::kSaveAreaLevel, layout::kSaveAreaLevelMirror, layout::kAreaStages, &level_bits, true,
     true, &levels::on_applied, nullptr},
    {Domain::StoryStage, "stage states", layout::kSaveStoryStageState, 0, layout::kStoryStageStateBytes, &stage_state_bits, false,
     false, nullptr, &stage_state_diff},
    {Domain::HomeAreas, "home areas", layout::kSaveStageHistory, 0, layout::kStageHistoryStages * layout::kStageHistoryStride,
     &home_area_bits, false, false, nullptr, &home_area_diff},
};
constexpr size_t kCount = std::size(kFields);
static_assert(kCount == kDomainCount, "a row per domain");
constexpr bool ids_in_order() {
    for (size_t i = 0; i < kCount; ++i)
        if (static_cast<size_t>(kFields[i].id) != i + 1) return false;
    return true;
}
static_assert(ids_in_order(), "domain d is row d - 1");
// The fields the generated table maps (pkp_coop_schema.h) have their place, size and visitor copy checked against it at build time
// (census A-244 / A-255: no second hand copy of a save offset that can drift). The mission UI, the story lines and the save flag are
// not rows of the table, nor are the stage states (m_storyStageState is not in the field audit) and the home areas (the table maps
// m_stageHistoryVer2 by its visited bit, a run of the unlock lists' domain, not a block); the per-byte masks of the group's bits (the
// *_bits functions) are this part's own, the table has none for them.
constexpr bool schema_ok() {
    for (const Field& f : kFields) {
        if (f.id == Domain::MissionUi || f.id == Domain::StoryLines || f.id == Domain::SaveFlag || f.id == Domain::StoryStage ||
            f.id == Domain::HomeAreas)
            continue;
        if (!schema::has_block(f.own, f.size, f.mirror)) return false;
    }
    return true;
}
static_assert(schema_ok(), "a group field's offset, size or visitor copy is not the generated table's (pkp_coop_schema.inc)");

constexpr double kLookEvery = 1.0;   // the authority's look for changes
constexpr double kAllEvery = 30.0;   // every field to the members again
constexpr double kHoldFor = 20.0;    // a member's asked bytes kept over the copy at most this long (the authority may have refused)
constexpr double kLogGap = 30.0;     // a member's "put back" line, at most once per this many seconds per field

struct Copy {
    bool have = false;
    uint64_t seq = 0;            // the record's sequence when this field last changed
    std::vector<uint8_t> bytes;  // the field's size; masked: the bits outside the field's mask are 0
};

// A member: bits it asked the authority for, kept at `value` over the copy until the copy has them or `until` passes.
struct Hold {
    std::vector<uint8_t> mask, value;
    std::vector<double> until;
};

Copy blank_copy(size_t i) {
    Copy c;
    c.bytes.assign(kFields[i].size, 0);
    return c;
}
Hold blank_hold(size_t i) {
    Hold h;
    h.mask.assign(kFields[i].size, 0);
    h.value.assign(kFields[i].size, 0);
    h.until.assign(kFields[i].size, 0.0);
    return h;
}

struct State {
    std::array<Copy, kCount> rec;   // the authority: the record; a member: the authority's copy
    uint64_t seq = 0;               // the record's sequence (the highest field sequence)
    bool seeded = false;            // the authority: the record exists
    bool authority = false;         // the side the record is kept for
    // The authority's sends.
    uint64_t sent[kCount] = {};     // per field: the sequence the members were last sent
    bool send_all = true;
    double look_at = -1e9, all_at = -1e9;
    // A member.
    std::array<Hold, kCount> holds;
    bool pull_due[kCount] = {};     // the digests' pull: the copy goes over the save at the next safe moment, no rise rule
    const char* pull_why[kCount] = {};
    double logged_at[kCount] = {};
    unsigned unlogged[kCount] = {};
    double diff_logged_at[kCount] = {};   // a field with a diff: its "written here" line, at most every kLogGap
    unsigned diff_unlogged[kCount] = {};
    State() {
        for (size_t i = 0; i < kCount; ++i) {
            rec[i] = blank_copy(i);
            holds[i] = blank_hold(i);
            logged_at[i] = -1e9;
            diff_logged_at[i] = -1e9;
        }
    }
};
State& st() {
    static State s;
    return s;
}

uint8_t mask_of(const Field& f, size_t j) { return f.bits ? f.bits(j) : 0xff; }

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }

bool field_ok(uint64_t root, const Field& f) {
    return root && guest::ok(root + f.own, f.size) && (!f.mirror || guest::ok(root + f.mirror, f.size));
}

// The field's group bits as this process's own save holds them.
void read_field(uint64_t root, const Field& f, uint8_t* out) {
    std::memcpy(out, reinterpret_cast<const void*>(root + f.own), f.size);
    for (size_t j = 0; j < f.size; ++j) out[j] &= mask_of(f, j);
}

bool member_here() { return link::standing() == link::Standing::Member; }

bool safe_now(bool in_game) { return session::can_walk(in_game) && !talk::talking(); }

size_t index_of(Domain d) { return static_cast<size_t>(d) - 1; }

// One byte of the record over one byte of a copy: the group's bits from the record, the held ones at their value, the rest as is;
// rise: a value byte (mask 0xff) is never lowered.
uint8_t merged(uint8_t here, uint8_t m, uint8_t rec, uint8_t keep, uint8_t value, bool rise) {
    const uint8_t take = m & static_cast<uint8_t>(~keep);
    const uint8_t want = static_cast<uint8_t>((here & ~m) | (rec & take) | (value & keep));
    return rise && want < here ? here : want;
}

// Field i of the record into the save (and its mirror on a visitor), a member's held bits kept; how many bytes of the own save
// changed. tell: the field's part hears what its readers' copy held before and after (live: a live write, not an area load's).
size_t apply_field(uint64_t root, size_t i, double now, bool tell, bool live) {
    const Field& f = kFields[i];
    const Copy& r = st().rec[i];
    Hold& h = st().holds[i];
    const bool mirror = f.mirror && (session_bits() & layout::kSessionVisitor);
    const uint64_t seen = root + (mirror ? f.mirror : f.own);   // the copy this process's readers read
    const bool rise = live && f.rises;
    std::vector<uint8_t> before;
    if (tell && f.applied) before.assign(reinterpret_cast<const uint8_t*>(seen), reinterpret_cast<const uint8_t*>(seen) + f.size);
    std::vector<uint8_t> was;   // a field with a diff: as this save held it, for its line
    if (f.diff) was.assign(reinterpret_cast<const uint8_t*>(root + f.own), reinterpret_cast<const uint8_t*>(root + f.own) + f.size);
    size_t written = 0, seen_changed = 0;
    for (size_t j = 0; j < f.size; ++j) {
        const uint8_t m = mask_of(f, j);
        if (!m) continue;
        uint8_t keep = 0;
        if (h.mask[j]) {
            if (now >= h.until[j] || (r.bytes[j] & h.mask[j]) == (h.value[j] & h.mask[j])) h.mask[j] = 0;   // the copy has them, or given up
            else keep = h.mask[j];
        }
        const uint64_t at = root + f.own + j;
        const uint8_t here = guest::rd<uint8_t>(at);
        const uint8_t want = merged(here, m, r.bytes[j], keep, h.value[j], rise);
        if (want != here) {
            guest::wr<uint8_t>(at, want);
            ++written;
            seen_changed += !mirror;
        }
        if (mirror) {
            const uint64_t mat = root + f.mirror + j;
            const uint8_t was = guest::rd<uint8_t>(mat);
            const uint8_t now_m = merged(was, m, r.bytes[j], keep, h.value[j], rise);
            if (now_m != was) {
                guest::wr<uint8_t>(mat, now_m);
                ++seen_changed;
            }
        }
    }
    if (seen_changed && !before.empty()) f.applied(before.data(), reinterpret_cast<const uint8_t*>(seen), f.size, live);
    if (written && !was.empty()) {
        State& s = st();
        ++s.diff_unlogged[i];
        if (now - s.diff_logged_at[i] >= kLogGap) {
            const std::string diff = f.diff(was.data(), reinterpret_cast<const uint8_t*>(root + f.own));
            NXLOG_I(kTag, "Co-op group: %s here (%s) differed from the group's record (sequence %llu, %s) and were set to it:%s "
                    "(%u writes since the last line)", f.name, s.authority ? "authority" : "member", static_cast<unsigned long long>(r.seq),
                    live ? "live take" : "load or pull", diff.c_str(), s.diff_unlogged[i]);
            journal::Rec(journal::Area::Sync, "group bits written")
                .in("field=%s role=%s sequence=%llu %s", f.name, s.authority ? "host" : "member", static_cast<unsigned long long>(r.seq),
                    live ? "live" : "load/pull")
                .out("%zu bytes written:%s", written, diff.c_str());
            s.diff_logged_at[i] = now;
            s.diff_unlogged[i] = 0;
        }
    }
    return written;
}

// Every field the record has, into the save; how many bytes changed (fields: how many fields had one).
size_t apply_all(uint64_t root, size_t* fields, bool tell) {
    const double now = qpc::seconds();
    size_t bytes = 0;
    *fields = 0;
    for (size_t i = 0; i < kCount; ++i) {
        if (!st().rec[i].have || !field_ok(root, kFields[i])) continue;
        const size_t n = apply_field(root, i, now, tell, false);
        bytes += n;
        *fields += n != 0;
    }
    return bytes;
}

// ---- the record's image: the GroupState body and the group-state file's (u64 record sequence, u8 count n, then n times: u8
// field, u64 its sequence, u16 its size, its masked bytes) ----

void put_image(wire::Writer& w, const bool* which) {
    State& s = st();
    uint8_t n = 0;
    for (size_t i = 0; i < kCount; ++i) n += which[i] && s.rec[i].have;
    w.u64(s.seq).u8(n);
    for (size_t i = 0; i < kCount; ++i) {
        if (!which[i] || !s.rec[i].have) continue;
        w.u8(static_cast<uint8_t>(kFields[i].id)).u64(s.rec[i].seq).u16(static_cast<uint16_t>(kFields[i].size));
        w.bytes(s.rec[i].bytes.data(), kFields[i].size);
    }
}

// False when the image is cut short or names a field or a size this build does not have (no older layout is read).
bool get_image(wire::Reader& r, Copy* out, uint64_t* seq) {
    *seq = r.u64();
    const uint8_t n = r.u8();
    for (uint8_t k = 0; k < n && r.ok(); ++k) {
        const uint8_t id = r.u8();
        const uint64_t fseq = r.u64();
        const uint16_t size = r.u16();
        if (id < 1 || id > kCount || size != kFields[id - 1].size) return false;
        Copy& c = out[id - 1];
        c.bytes.assign(size, 0);
        r.bytes(c.bytes.data(), size);
        for (size_t j = 0; j < size; ++j) c.bytes[j] &= mask_of(kFields[id - 1], j);
        c.have = true;
        c.seq = fseq;
    }
    return r.ok();
}

void forget(State& s) {
    for (size_t i = 0; i < kCount; ++i) {
        s.rec[i] = blank_copy(i);
        s.holds[i] = blank_hold(i);
    }
    s.seq = 0;
    s.seeded = false;
}

// The authority's record made: from the group-state file when the save has one (written into the save at once), else from the save.
void seed(uint64_t root, const char* at) {
    State& s = st();
    std::vector<uint8_t> image;
    std::array<Copy, kCount> file;
    uint64_t file_seq = 0;
    bool from_file = false;
    if (groupfile::read(&image)) {
        wire::Reader r(image.data(), image.size());
        from_file = get_image(r, file.data(), &file_seq);
        if (!from_file) NXLOG_W(kTag, "Co-op group: the group-state file does not hold this build's record; the record starts from this save");
    }
    size_t missing = 0;
    for (size_t i = 0; i < kCount; ++i) {
        if (from_file && file[i].have) {
            s.rec[i] = file[i];
            continue;
        }
        if (!field_ok(root, kFields[i])) continue;
        Copy& c = s.rec[i];
        read_field(root, kFields[i], c.bytes.data());
        c.have = true;
        c.seq = from_file ? file_seq : 1;
        missing += from_file;
    }
    s.seq = from_file ? file_seq : 1;
    s.seeded = true;
    s.authority = true;
    s.send_all = true;
    size_t fields = 0;
    const size_t bytes = from_file ? apply_all(root, &fields, false) : 0;
    journal::Rec rec(journal::Area::Sync, "group seed");
    rec.in("at=%s from=%s", at, from_file ? "the group-state file" : "this save")
        .out("%zu fields, sequence %llu; %zu bytes in %zu fields written into the save", kCount, static_cast<unsigned long long>(s.seq),
             bytes, fields);
    if (missing) rec.note("%zu fields were not in the file: taken from this save", missing);
}

// The authority: every field its save changed since the last look takes the next sequence.
void look(uint64_t root) {
    State& s = st();
    std::vector<uint8_t> now;
    for (size_t i = 0; i < kCount; ++i) {
        const Field& f = kFields[i];
        if (!field_ok(root, f)) continue;
        now.assign(f.size, 0);
        read_field(root, f, now.data());
        Copy& c = s.rec[i];
        if (c.have && !std::memcmp(c.bytes.data(), now.data(), f.size)) continue;
        size_t differ = 0;
        for (size_t j = 0; j < f.size; ++j) differ += now[j] != c.bytes[j];
        // The abilities are bits (id & 7 of byte id >> 3): which ids went on and off, for the log.
        std::string ids;
        if (f.id == Domain::Abilities && c.have)
            for (size_t j = 0; j < f.size && ids.size() < 200; ++j)
                for (unsigned b = 0; b < 8; ++b)
                    if (((now[j] ^ c.bytes[j]) >> b & 1) && (ability_bits(j) >> b & 1))
                        ids += journal::fmt(" %c%zu", (now[j] >> b & 1) ? '+' : '-', j * 8 + b);
        const std::string bits = f.diff && c.have ? f.diff(c.bytes.data(), now.data()) : std::string();
        c.bytes = now;
        c.have = true;
        c.seq = ++s.seq;
        journal::Rec rec(journal::Area::Sync, "group change");
        rec.in("%s: %zu bytes", f.name, differ).out("sequence %llu", static_cast<unsigned long long>(c.seq));
        if (!ids.empty()) {
            rec.note("ability ids:%s", ids.c_str());
            NXLOG_I(kTag, "Co-op group: the abilities changed here (the group's record, sequence %llu):%s",
                    static_cast<unsigned long long>(c.seq), ids.c_str());
        }
        if (!bits.empty()) {
            rec.note("%s:%s", f.name, bits.c_str());
            NXLOG_I(kTag, "Co-op group: the %s changed here (the group's record, sequence %llu; stage %u now):%s", f.name,
                    static_cast<unsigned long long>(c.seq), static_cast<unsigned>(session::area_stage()), bits.c_str());
        }
    }
}

// The authority: the fields the members were not sent yet (all of them when due).
void send(double now) {
    State& s = st();
    if (!link::is_authority() || !link::member_count()) return;
    const bool whole = s.send_all;
    const bool all = whole || now - s.all_at >= kAllEvery;
    bool which[kCount] = {};
    size_t n = 0;
    for (size_t i = 0; i < kCount; ++i) {
        which[i] = s.rec[i].have && (all || s.rec[i].seq > s.sent[i]);
        n += which[i];
    }
    if (!n) return;
    for (size_t i = 0; i < kCount; ++i)
        if (kFields[i].diff && which[i] && s.rec[i].seq > s.sent[i])
            NXLOG_I(kTag, "Co-op group: the %s (sequence %llu) go to %zu members", kFields[i].name, static_cast<unsigned long long>(s.rec[i].seq),
                    link::member_count());
    wire::Writer w(link::self());
    put_image(w, which);
    w.u32(epoch::world());
    link::to_members(wire::Type::GroupState, w.take());
    for (size_t i = 0; i < kCount; ++i)
        if (which[i]) s.sent[i] = s.rec[i].seq;
    if (all) {
        s.send_all = false;
        s.all_at = now;
    }
    journal::Rec(journal::Area::Sync, "group send")
        .in("%zu fields, sequence %llu", n, static_cast<unsigned long long>(s.seq))
        .out("to %zu members (%s)", link::member_count(),
             whole ? "the whole record" : all ? "every field again" : "a change");
}

// A member: field i of the copy into its save wherever it differs (a line per field at most every kLogGap); how many bytes changed.
size_t take_field(uint64_t root, size_t i, double now) {
    State& s = st();
    const size_t n = apply_field(root, i, now, true, true);
    if (!n) return 0;
    ++s.unlogged[i];
    if (now - s.logged_at[i] >= kLogGap) {
        NXLOG_I(kTag, "Co-op group: %s: %zu bytes here differed from the group's record (sequence %llu) and are put back (%u writes since "
                "the last line)", kFields[i].name, n, static_cast<unsigned long long>(s.rec[i].seq), s.unlogged[i]);
        s.logged_at[i] = now;
        s.unlogged[i] = 0;
    }
    return n;
}

// A member: field i's pulled copy over its save (no rise rule), with its line.
void pull_now(uint64_t root, size_t i, double now) {
    State& s = st();
    s.pull_due[i] = false;
    const size_t n = apply_field(root, i, now, true, false);
    NXLOG_I(kTag, "Co-op group: %s pulled (%s): %zu bytes here written to the group's record (sequence %llu)", kFields[i].name,
            s.pull_why[i] ? s.pull_why[i] : "?", n, static_cast<unsigned long long>(s.rec[i].seq));
    journal::Rec(journal::Area::Sync, "group pull")
        .in("field=%s by=%s sequence=%llu", kFields[i].name, s.pull_why[i] ? s.pull_why[i] : "?", static_cast<unsigned long long>(s.rec[i].seq))
        .out("%zu bytes written", n)
        .note(n ? "the save differed from the record" : "the save held the record: the difference is outside this field");
    s.pull_why[i] = nullptr;
}

// A member: the copy into its save; outside a safe moment only the live fields.
void take(uint64_t root, bool safe) {
    State& s = st();
    const double now = qpc::seconds();
    for (size_t i = 0; i < kCount; ++i) {
        if (!s.rec[i].have || !(safe || kFields[i].live) || !field_ok(root, kFields[i])) continue;
        if (s.pull_due[i]) pull_now(root, i, now);
        else take_field(root, i, now);
    }
}

// The record into the save at a load (the journal line names where, the area entry it belongs to, and whose). The authority's
// apply at loader state 0xc comes before that entry's 0xb4240 counts it: it prints the coming epoch.
void apply_at(uint64_t root, const char* at, bool authority) {
    State& s = st();
    size_t fields = 0;
    const size_t bytes = apply_all(root, &fields, !authority);
    size_t have = 0;
    for (const Copy& c : s.rec) have += c.have;
    journal::Rec(journal::Area::Sync, "group apply")
        .in("at=%s epoch=%u role=%s record=%llu fields=%zu", at, entry::epoch() + (authority ? 1 : 0), authority ? "host" : "member",
            static_cast<unsigned long long>(s.seq), have)
        .out("%zu bytes in %zu fields written into the save", bytes, fields)
        .note(bytes ? "the load gave older values than the record" : "the save held the record");
}

}  // namespace

void on_stage_data() {
    State& s = st();
    const uint64_t root = save_root();   // no character or world yet at this state: the save alone
    if (!root || !link::acting_authority()) return;
    if (!s.seeded) seed(root, "stage data");
    else apply_at(root, "stage data", true);
    repairs::on_stage_data();   // on top of the record: the next look takes what a repair wrote
    s.look_at = -1e9;   // the first look after the window takes what the load and the held messages wrote
}

void on_area_entry() {
    const uint64_t root = save_root();
    if (root && !link::acting_authority() && member_here()) apply_at(root, "area entry", false);
}

void on_trip_filed() {
    // The last changes before the move: the pre-trip save may write them to disk, and the entry's apply must not take them back.
    const uint64_t root = save_root();
    if (root && local_player() && link::acting_authority() && st().seeded) look(root);
}

void tick(bool in_game) {
    State& s = st();
    const uint64_t root = save_root();
    if (!root || !local_player()) return;   // no save, or no player in a world (the title)
    if (link::acting_authority()) {
        if (!s.seeded) {
            if (session::area_settled(in_game) && safe_now(in_game)) seed(root, "first look");
            return;
        }
        const double now = qpc::seconds();
        if (now - s.look_at >= kLookEvery) {
            s.look_at = now;
            look(root);
        }
        send(now);
        return;
    }
    if (member_here()) take(root, safe_now(in_game));
}

void on_state_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    if (link::is_authority()) return;
    std::array<Copy, kCount> got;
    uint64_t seq = 0;
    if (!get_image(r, got.data(), &seq)) {
        journal::Rec(journal::Area::Sync, "group state").refused("this build cannot read it; not taken");
        return;
    }
    const uint32_t world = r.u32();
    if (r.ok()) epoch::learn(world, "GroupState");
    else NXLOG_W(kTag, "Co-op epoch: a GroupState without the world epoch (short body): not learned");
    size_t taken = 0, fields = 0;
    for (size_t i = 0; i < kCount; ++i) {
        fields += got[i].have;
        if (!got[i].have || (s.rec[i].have && got[i].seq <= s.rec[i].seq)) continue;
        if (kFields[i].diff) {
            // A first copy is told against the blank copy (every bit 0): the bits it has set.
            const std::string diff = kFields[i].diff(s.rec[i].bytes.data(), got[i].bytes.data());
            NXLOG_I(kTag, "Co-op group: the authority's %s arrived (sequence %llu, was %llu%s):%s", kFields[i].name,
                    static_cast<unsigned long long>(got[i].seq), static_cast<unsigned long long>(s.rec[i].seq),
                    s.rec[i].have ? "" : ", the first copy: the bits set", diff.empty() ? " no bit changed" : diff.c_str());
        }
        s.rec[i] = std::move(got[i]);
        ++taken;
    }
    s.seq = std::max(s.seq, seq);
    journal::Rec(journal::Area::Sync, "group state")   // the end line of every "group send"
        .in("sequence %llu, %zu fields", static_cast<unsigned long long>(seq), fields)
        .out(taken ? "%zu newer fields kept; written at the next safe moment" : "the copy here was up to date (%zu newer)", taken);
}

bool have(Domain d) { return st().rec[index_of(d)].have; }

uint8_t byte(Domain d, size_t at) {
    const size_t i = index_of(d);
    return at < kFields[i].size ? st().rec[i].bytes[at] : 0;
}

bool bytes(Domain d, size_t at, uint8_t* out, size_t n) {
    const size_t i = index_of(d);
    const Copy& c = st().rec[i];
    if (!c.have || at + n > kFields[i].size) return false;
    std::memcpy(out, c.bytes.data() + at, n);
    return true;
}

void hold(Domain d, size_t at, uint8_t mask, uint8_t value) {
    const size_t i = index_of(d);
    if (at >= kFields[i].size) return;
    Hold& h = st().holds[i];
    const uint8_t m = mask & mask_of(kFields[i], at);
    h.mask[at] |= m;
    h.value[at] = static_cast<uint8_t>((h.value[at] & ~m) | (value & m));
    h.until[at] = qpc::seconds() + kHoldFor;
}

void hold_bytes(Domain d, size_t at, const uint8_t* values, size_t n) {
    for (size_t k = 0; k < n; ++k) hold(d, at + k, 0xff, values[k]);
}

void let_go(Domain d, size_t at, size_t n) {
    const size_t i = index_of(d);
    Hold& h = st().holds[i];
    for (size_t k = at; k < at + n && k < kFields[i].size; ++k) h.mask[k] = 0;
}

bool held(Domain d, size_t at, uint8_t mask) {
    const size_t i = index_of(d);
    if (at >= kFields[i].size) return false;
    const Hold& h = st().holds[i];
    return (h.mask[at] & mask) && qpc::seconds() < h.until[at];
}

bool pull_field(Domain d, const char* why) {
    State& s = st();
    const size_t i = index_of(d);
    if (link::acting_authority() || !s.rec[i].have) {
        journal::Rec(journal::Area::Sync, "group pull").in("field=%s by=%s", kFields[i].name, why)
            .out("not pulled: %s", link::acting_authority() ? "this process keeps the record" : "no copy of the field yet");
        return false;
    }
    s.holds[i] = blank_hold(i);   // the authority's value wins over what this member asked for
    s.pull_due[i] = true;
    s.pull_why[i] = why;
    return true;
}

bool image(std::vector<uint8_t>* out) {
    if (!st().seeded) return false;
    bool all[kCount];
    std::fill(std::begin(all), std::end(all), true);
    wire::Writer w(0);
    put_image(w, all);
    *out = w.take();
    out->erase(out->begin(), out->begin() + wire::kHeader);   // the file holds the body alone
    return true;
}

void on_session_change(bool joined, bool authority) {
    State& s = st();
    const bool side = joined ? authority : link::acting_authority();
    if (!(side && s.authority && s.seeded)) forget(s);   // a member's copy is the authority's; a new authority seeds its own
    s.authority = side;
    for (size_t i = 0; i < kCount; ++i) s.holds[i] = blank_hold(i);
    std::fill(std::begin(s.pull_due), std::end(s.pull_due), false);
    std::fill(std::begin(s.sent), std::end(s.sent), 0);
    std::fill(std::begin(s.unlogged), std::end(s.unlogged), 0);
    s.send_all = true;
}

void send_whole() { st().send_all = true; }

bool whole_due() { return st().send_all && st().seeded && link::member_count(); }

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::group

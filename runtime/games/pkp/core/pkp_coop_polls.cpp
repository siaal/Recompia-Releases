// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op and the game's own polls of kinds 2..5 (pkp_coop_polls.h). The facts: modding-docs coop-v2/POLL-BUSY-RE.md.
#include "core/pkp_coop_polls.h"

#include <cstring>
#include <string>

#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::polls {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint8_t kMaxMembers = layout::kMemberCount;
constexpr uint8_t kKindArea = 1;                 // the area poll: the group's own vote (pkp_coop_vote.h), not logged here

// The poll (game state GM + kPoll): +0 kind, +1 state (1 ask, 2 vote, 3 result, 4 end), +2 requester, +3 target, +4 u8[4] participants.
constexpr uint64_t kPoll = 0x4d25b4;
constexpr uint64_t kParticipants = 4;
constexpr uint8_t kStateEnd = 4;
constexpr uint64_t kStateLeave = 0x11;           // GM + : u8, bit 0 the leave window
constexpr uint64_t kStateReady = 0x12;           // GM + : u8, 0x5815bc needs it non-zero (meaning open)
constexpr uint64_t kStartPollFail = 0x444fc0;    // the return address of StartPoll's 0x46a788 (its 0x539408 opened nothing)

// 0x580a98's and 0x5815bc's tests (POLL-BUSY-RE 1 and 2).
constexpr uint64_t kSlotPresent = 0x5342d4;      // (NM, i) -> bool: member index i is in the session (likely)
constexpr uint64_t kCharIndex = 0x4a8;           // a player character's vt+: () -> its member index
constexpr uint64_t kSlotState = 0x533924;        // (NM, i) -> u32: kinds 4/5 mark i only when it is 1
constexpr uint64_t kIslandRef = 0x3483bc8;       // **(main+this): the island state; +kIslandPhase u32, +kIslandSlots u8[4] (kind 3)
constexpr uint64_t kIslandPhase = 0x327d44;      // 0x5815bc refuses 3..14
constexpr uint64_t kIslandSlots = 0x327f1d;
constexpr uint64_t kNetBusy = 0x4073f8;          // () -> bool, kinds 1 / 2 / 4 / 5 need it
constexpr uint64_t kIsReady = 0x5815bc;          // (poll) -> bool: every participant poll[4..7] known and ready (reads only those)
constexpr uint64_t kUidReady = 0x581da0;         // (&uid16) -> bool: one participant's identity (the record's id, name, lang word)
constexpr uint64_t kFindMember = 0x538abc;       // (&uid16) -> the member's name block (record + 0x28) or 0
constexpr uint64_t kStatusManager = 0x3483bd0;   // *(main+this): the player manager 0x581da0's caller hands 0x281360
constexpr uint64_t kStatusOf = 0x281360;         // (PM, &u16 actor id) -> the player's status object
constexpr uint64_t kActorId = 0x27fe;            // character + : u16 its actor id
constexpr uint64_t kStatusBlock = 0x23b0;        // status + : the block 0x5815bc reads (else the dummy main+kStatusDummy)
constexpr uint64_t kStatusDummy = 0x35678c8;
constexpr uint64_t kStatusReady = 0x10;          // block + : u8, 0x5815bc needs > 1
constexpr uint64_t kOwnName = 0x74187c;          // R + lang*0x20: this player's name per language (0x20 each), +0x1c its lang word
constexpr uint64_t kNameStride = 0x20;
constexpr uint64_t kNameLang = 0x1c;
constexpr uint32_t kLanguages = 9;
constexpr uint64_t kOwnNameReady = 0xf71250;     // () -> ? (asked for at session start, POLL-BUSY-RE 3)

// A member record (R + layout::kMemberTable + i * layout::kMemberSize).
constexpr uint64_t kRecordName = 0x28;           // the 0x20-byte name block (UTF-16 name, +0x1c lang = record +0x44)
constexpr uint64_t kRecordLang = 0x44;           // u32 (default -1)
constexpr uint64_t kRecordValid = 0xb4;          // u8

struct Record {
    uint8_t uid[16] = {};
    bool name_empty = true;
    uint32_t name_len = 0;
    uint32_t lang = 0;
    uint8_t valid = 0;
    bool operator==(const Record& o) const {
        return !std::memcmp(uid, o.uid, 16) && name_empty == o.name_empty && name_len == o.name_len && lang == o.lang && valid == o.valid;
    }
};

struct State {
    bool seen_records = false;
    Record records[kMaxMembers];
    bool started = false;   // this session's own-name line was written
};
State& st() {
    static State s;
    return s;
}

uint64_t game_state() {
    const uint64_t gm = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(gm, kPoll + 8) ? gm : 0;
}
uint64_t save_root() {
    const uint64_t r = guest::rd<uint64_t>(base() + layout::kSaveRoot);
    return guest::ok(r + layout::kMemberTable, kMaxMembers * layout::kMemberSize) && guest::ok(r + kOwnName, kLanguages * kNameStride) ? r : 0;
}
uint64_t net_manager() {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    return guest::ok(nm, layout::kOwnMemberIndex + 1) ? nm : 0;
}
uint8_t own_slot(uint64_t nm) { return nm ? guest::rd<uint8_t>(nm + layout::kOwnMemberIndex) : 0; }
bool is_host() { return session_bits() & layout::kSessionHost; }
bool poll_open(uint64_t gm) { return guest::rd<uint8_t>(gm + kPoll) - 1u < 5u; }

using guest::scratch;

// The name length in UTF-16 units up to the lang word (a name block holds at most 0xe).
uint32_t name_length(uint64_t name) {
    uint32_t n = 0;
    while (n < kNameLang / 2 && guest::rd<uint16_t>(name + n * 2)) ++n;
    return n;
}

Record read_record(uint64_t r, uint8_t i) {
    const uint64_t rec = r + layout::kMemberTable + i * layout::kMemberSize;
    Record out;
    for (int b = 0; b < 16; ++b) out.uid[b] = guest::rd<uint8_t>(rec + layout::kMemberUserId + b);
    out.name_len = name_length(rec + kRecordName);
    out.name_empty = out.name_len == 0;
    out.lang = guest::rd<uint32_t>(rec + kRecordLang);
    out.valid = guest::rd<uint8_t>(rec + kRecordValid);
    return out;
}

std::string uid_text(const uint8_t (&uid)[16]) {
    bool zero = true;
    std::string t;
    for (uint8_t b : uid) {
        zero = zero && !b;
        t += journal::fmt("%02x", b);
    }
    return zero ? "zero" : t;
}

std::string record_text(uint8_t i, const Record& rec) {
    return journal::fmt("record %u: user id %s, name %s (%u), lang word %d, valid %u", i, uid_text(rec.uid).c_str(),
                        rec.name_empty ? "empty" : "set", rec.name_len, static_cast<int32_t>(rec.lang), rec.valid);
}

void log_records(const char* why) {
    const uint64_t r = save_root();
    if (!r) return;
    State& s = st();
    std::string text;
    for (uint8_t i = 0; i < kMaxMembers; ++i) {
        s.records[i] = read_record(r, i);
        text += "; " + record_text(i, s.records[i]);
    }
    s.seen_records = true;
    NXLOG_I(kTag, "Co-op polls: the member records (%s)%s", why, text.c_str());
}

// The character in the player manager's slots whose vt+0x4a8() is member index i (0x580a98's test 6), or 0.
uint64_t character_of(::Ctx* c, uint8_t i) {
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!guest::ok(pm, layout::kManagerPlayer + layout::kManagerPlayers * 8)) return 0;
    for (uint64_t k = 0; k < layout::kManagerPlayers; ++k) {
        const uint64_t ch = guest::rd<uint64_t>(pm + layout::kManagerPlayer + k * 8);
        if (!guest::ok(ch, 8) || !guest::ok(guest::rd<uint64_t>(ch) + kCharIndex, 8)) continue;
        const uint64_t fn = guest::rd<uint64_t>(guest::rd<uint64_t>(ch) + kCharIndex);
        if ((guest::call(c, fn, ch, 0, 0, 0, 0, scratch(c)) & 0xff) == i) return ch;
    }
    return 0;
}

// Why the game opened no poll of this kind, with every field POLL-BUSY-RE 3 lists. Read-only calls only.
std::string refusal_text(::Ctx* c, uint8_t kind, uint8_t requester) {
    const uint64_t gm = game_state();
    const uint64_t r = save_root();
    const uint64_t nm = net_manager();
    if (!gm || !r || !nm) return journal::fmt("no game state (%d), save root (%d) or network manager (%d)", gm ? 1 : 0, r ? 1 : 0, nm ? 1 : 0);
    const uint64_t sp = scratch(c);
    const uint8_t bits = session_bits();
    const uint8_t own = own_slot(nm);
    const uint32_t here = players_present();
    const uint64_t island_ref = guest::rd<uint64_t>(base() + kIslandRef);
    const uint64_t island = guest::ok(island_ref, 8) ? guest::rd<uint64_t>(island_ref) : 0;
    const bool island_ok = guest::ok(island + kIslandSlots, kMaxMembers) && guest::ok(island + kIslandPhase, 4);
    std::string text = journal::fmt("kind %u, requester %u, own index (NM+0xb3381) %u; online %d, host %d, leave window %d, a poll open %d "
                                    "(kind %u state %u requester %u), GM+0x12 %u, island phase %d, network busy (0x4073f8) %d",
                                    kind, requester, own, bits & layout::kSessionOnline ? 1 : 0, bits & layout::kSessionHost ? 1 : 0,
                                    guest::rd<uint8_t>(gm + kStateLeave) & 1, poll_open(gm) ? 1 : 0, guest::rd<uint8_t>(gm + kPoll),
                                    guest::rd<uint8_t>(gm + kPoll + 1), guest::rd<uint8_t>(gm + kPoll + 2),
                                    guest::rd<uint8_t>(gm + kStateReady),
                                    island_ok ? static_cast<int32_t>(guest::rd<uint32_t>(island + kIslandPhase)) : -1,
                                    guest::call(c, base() + kNetBusy, 0, 0, 0, 0, 0, sp) & 1 ? 1 : 0);
    // Test 6 and the marks of test 7, per member index.
    int step = 0;
    uint8_t marks[kMaxMembers] = {};
    for (uint8_t i = 0; i < kMaxMembers; ++i) {
        const bool present = guest::call(c, base() + kSlotPresent, nm, i, 0, 0, 0, sp) & 1;
        const uint64_t ch = character_of(c, i);
        const Record rec = read_record(r, i);
        const uint64_t uid = r + layout::kMemberTable + i * layout::kMemberSize + layout::kMemberUserId;
        const uint64_t block = guest::call(c, base() + kFindMember, uid, 0, 0, 0, 0, sp);
        int block_slot = -1;
        for (uint8_t k = 0; k < kMaxMembers && block; ++k)
            if (block == r + layout::kMemberTable + k * layout::kMemberSize + kRecordName) block_slot = k;
        const bool ready = guest::call(c, base() + kUidReady, uid, 0, 0, 0, 0, sp) & 1;
        bool mark = present && ch;
        if (mark && kind == 3) mark = island_ok && guest::rd<uint8_t>(island + kIslandSlots + i);
        if (mark && (kind == 4 || kind == 5))
            mark = island_ok && !guest::rd<uint8_t>(island + kIslandSlots + i) &&
                   static_cast<uint32_t>(guest::call(c, base() + kSlotState, nm, i, 0, 0, 0, sp)) == 1;
        marks[i] = mark ? 1 : 0;
        if (present && !ch && !step) step = 6;
        text += journal::fmt("; slot %u: present (0x5342d4) %d, character (vt+0x4a8) %s, players_present %d, %s, 0x538abc %s, "
                             "0x581da0 %d, marked %d",
                             i, present ? 1 : 0, ch ? "yes" : "none", (here >> i) & 1, record_text(i, rec).c_str(),
                             !block ? "0" : block_slot >= 0 ? journal::fmt("record %d's block", block_slot).c_str() : "another block",
                             ready ? 1 : 0, marks[i]);
    }
    // This player's own identity (0x581da0's own case).
    const uint64_t lang_ref = guest::rd<uint64_t>(base() + layout::kLanguage);
    const uint32_t lang = guest::ok(lang_ref, 4) ? guest::rd<uint32_t>(lang_ref) : 0xffffffffu;
    const uint64_t own_name = r + kOwnName + (lang < kLanguages ? lang : 0) * kNameStride;
    const bool own_ready = guest::call(c, base() + kUidReady, r + layout::kOwnUserId, 0, 0, 0, 0, sp) & 1;
    // The status block byte (0x5815bc's third precondition).
    const uint64_t spm = guest::rd<uint64_t>(base() + kStatusManager);
    const uint64_t own_ch = guest::ok(spm, layout::kManagerPlayer + 8) ? guest::rd<uint64_t>(spm + layout::kManagerPlayer) : 0;
    int status_byte = -1;
    const char* status_from = "no own character";
    if (guest::ok(own_ch + kActorId, 2)) {
        guest::wr<uint16_t>(sp + 0x10, guest::rd<uint16_t>(own_ch + kActorId));
        const uint64_t status = guest::call(c, base() + kStatusOf, spm, sp + 0x10, 0, 0, 0, sp);
        const uint64_t blk = guest::ok(status + kStatusBlock, 8) ? guest::rd<uint64_t>(status + kStatusBlock) : 0;
        const uint64_t use = guest::ok(blk + kStatusReady, 1) ? blk : base() + kStatusDummy;
        status_from = use == blk ? "its +0x23b0 block" : "the dummy block";
        status_byte = guest::rd<uint8_t>(use + kStatusReady);
    }
    // 0x5815bc on a scratch poll with the marks of test 7 (it reads only poll[4..7]).
    for (uint8_t i = 0; i < 8; ++i) guest::wr<uint8_t>(sp + 0x20 + i, i >= 4 ? marks[i - 4] : 0);
    const bool verdict = guest::call(c, base() + kIsReady, sp + 0x20, 0, 0, 0, 0, sp) & 1;
    if (!step && requester < kMaxMembers && !marks[requester]) step = 11;
    if (!step && own < kMaxMembers && marks[own] && !verdict) step = 12;
    text += journal::fmt("; own: lang %d, name %s, lang word %d, 0x581da0 %d, status byte +0x10 %d (%s); 0x5815bc on the marked "
                         "slots %d; the step that refused: %s",
                         static_cast<int32_t>(lang), lang < kLanguages && guest::rd<uint16_t>(own_name) ? "set" : "empty",
                         lang < kLanguages ? static_cast<int32_t>(guest::rd<uint32_t>(own_name + kNameLang)) : -1, own_ready ? 1 : 0,
                         status_byte, status_from, verdict ? 1 : 0,
                         step == 6 ? "6 (a present slot with no character)"
                         : step == 11 ? "11 (the requester is not a participant)"
                         : step == 12 ? "12 (0x5815bc false)"
                         : bits & layout::kSessionHost ? "none of 6 / 11 / 12 (one of 1..5, 8 or 10: see the values above)"
                                                       : "a member's StartPoll test (online, leave window, a poll open)");
    return text;
}

// The host takes a participant out of an open poll of any kind (its mark cleared), in any of its states: every step of the tally
// (0x5824a0, which has no kind test) waits on 0x582900 (states 1..4 with N = 1 / 3 / 5 / 6), which needs a character for each
// participant, and the end's arrays (0x582cc0) would give it no yes. Then the players present decide. Not this process's own player.
void drop_participant(uint64_t gm, uint8_t index, const char* why) {
    if (!is_host() || index >= kMaxMembers || index == own_slot(net_manager())) return;
    const uint8_t state = guest::rd<uint8_t>(gm + kPoll + 1);
    if (!poll_open(gm) || state < 1 || state > kStateEnd) return;
    const uint64_t at = gm + kPoll + kParticipants + index;
    if (!guest::rd<uint8_t>(at)) return;
    guest::wr<uint8_t>(at, 0);
    NXLOG_I(kTag, "Co-op polls: player %u %s; it is out of the poll (kind %u) player %u asked for (target %u), the players here decide",
            index, why, guest::rd<uint8_t>(gm + kPoll), guest::rd<uint8_t>(gm + kPoll + 2), guest::rd<uint8_t>(gm + kPoll + 3));
}

// Every participant with no player character here (it left, or its character is gone) is out of the poll. Not while the group
// departs: the stage change rebuilds the characters (0xbcde0 .. 0xb4240), and one missing then has not left.
void drop_absent(uint64_t gm) {
    if (travel::moving()) return;
    const uint32_t here = players_present();
    if (!here) return;   // no character read: the world is not up
    for (uint8_t i = 0; i < kMaxMembers; ++i)
        if (!(here & (1u << i))) drop_participant(gm, i, "has no character here (it left)");
}

bool in_session() { return (session_bits() & layout::kSessionOnline) && link::in_session(); }

}  // namespace

void on_poll_end(::Ctx* c) {
    const uint8_t kind = static_cast<uint8_t>(c->x[2]);
    if (kind == kKindArea || !in_session() || !guest::ok(c->x[3], kMaxMembers) || !guest::ok(c->x[4], kMaxMembers)) return;
    uint8_t yes = 0, part = 0;
    for (uint8_t i = 0; i < kMaxMembers; ++i) {
        if (guest::rd<uint8_t>(c->x[3] + i)) yes |= static_cast<uint8_t>(1u << i);
        if (guest::rd<uint8_t>(c->x[4] + i)) part |= static_cast<uint8_t>(1u << i);
    }
    const uint64_t gm = game_state();
    NXLOG_I(kTag, "Co-op polls: the game's poll of kind %u asked by player %u (target %u) ended: participants 0x%02x, yes 0x%02x (%s)",
            kind, static_cast<uint8_t>(c->x[1]), gm ? guest::rd<uint8_t>(gm + kPoll + 3) : 0, part, yes,
            (part & ~yes) == 0 ? "everyone said yes" : "not everyone said yes");
}

void on_solo_result(::Ctx* c) {
    // The link alone: the game's online bit clear is one of the refusals this line is for (StartPoll's first test). Kind 1 in a session
    // is the group's vote: travel answers StartPoll "not opened" on purpose and says so.
    const uint8_t kind = static_cast<uint8_t>(c->x[1]);
    if (kind == kKindArea || !link::in_session()) return;
    const uint64_t from = c->x[30] - base();
    const uint8_t requester = static_cast<uint8_t>(c->x[0]);
    NXLOG_W(kTag, "Co-op polls: the game opened no poll of kind %u for player %u (%s, from 0x%llx): %s", kind, requester,
            from == kStartPollFail ? "a script's StartPoll" : "a SurveyCommand step (0x55aaa4)", static_cast<unsigned long long>(from),
            refusal_text(c, kind, requester).c_str());
}

void on_member(int node, bool joined) {
    log_records(joined ? journal::fmt("n%d joined", node).c_str() : journal::fmt("n%d left", node).c_str());
    if (joined) return;
    const uint64_t gm = in_session() ? game_state() : 0;
    if (!gm || !is_host()) return;
    // By the character, not the node number (node == member index is only likely): the game's MemberDelete removes the leaver's
    // character, and until then the tally waits for it; tick sweeps again every frame.
    if (poll_open(gm))
        NXLOG_I(kTag, "Co-op polls: node %d left during a poll (kind %u); the poll goes on without its player", node,
                guest::rd<uint8_t>(gm + kPoll));
    // The leaver's Link Play index as its asks stated it (pkp_coop_charown.h): out at once, also while the group departs (drop_absent
    // waits then) and before the game's MemberDelete takes its character. Unlearned: the character sweep below and in tick.
    for (uint8_t i = 0; i < kMaxMembers; ++i)
        if (charown::node_of(i) == node) drop_participant(gm, i, journal::fmt("left the session (node %d)", node).c_str());
    drop_absent(gm);
}

void tick(::Ctx* c) {
    State& s = st();
    const uint64_t gm = in_session() ? game_state() : 0;
    if (!gm) {
        s = State{};
        return;
    }
    if (!s.started) {
        // This player's own name per language (0x581da0's own case reads the one of the game's language) and 0xf71250().
        s.started = true;
        if (const uint64_t r = save_root()) {
            std::string names;
            for (uint32_t l = 0; l < kLanguages; ++l) names += guest::rd<uint16_t>(r + kOwnName + l * kNameStride) ? "1" : "0";
            const uint64_t ready = guest::call(c, base() + kOwnNameReady, 0, 0, 0, 0, 0, scratch(c));
            NXLOG_I(kTag, "Co-op polls: session start: own name set per language 0..8 = %s, 0xf71250() = %llu, own user id %s", names.c_str(),
                    static_cast<unsigned long long>(ready), [&] {
                        uint8_t uid[16];
                        for (int b = 0; b < 16; ++b) uid[b] = guest::rd<uint8_t>(r + layout::kOwnUserId + b);
                        return uid_text(uid);
                    }().c_str());
        }
        log_records("session start");
    }
    // A record that changed (a member's SessionMemberNetworkData arrived, MemberAdd reset it): the table again.
    if (const uint64_t r = save_root()) {
        for (uint8_t i = 0; i < kMaxMembers; ++i) {
            if (read_record(r, i) == s.records[i]) continue;
            NXLOG_I(kTag, "Co-op polls: member %s changed (was: %s)", record_text(i, read_record(r, i)).c_str(),
                    record_text(i, s.records[i]).c_str());
            s.records[i] = read_record(r, i);
        }
    }
    if (poll_open(gm) && guest::rd<uint8_t>(gm + kPoll + 1) >= 1) drop_absent(gm);   // the host: a participant that left holds no poll open
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::polls

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's followers (pkp_coop_internal.h): a story follower is an escort, a creature that follows the player
// who asked for it while the story step that asked owns it; a member's party leave takes no other player's follower; the group's
// invited followers leave when the group moves. RE: modding-docs coop-v2/PARTY-CHECKS-RE.md section 13,
// coop-v2/quests/QUEST-SCRIPT-RE.md, coop-v2/TANGROWTH-FOLLOW-RE.md, coop-v2/robustness/RE-Q7-Q9.md Q7.
// This file is the record; the asks and the leader's word are pkp_coop_follow_asks.cpp, the game's leave paths
// pkp_coop_follow_leave.cpp, the owners pkp_coop_follow_owner.cpp, the shared
// state pkp_coop_follow_internal.h.
//
// The game has two follows. An invited one (0x657a20) is kept by the party manager per session slot: the authority attaches it for
// any slot's player (it does so for every visitor's join request, 0x5519bc) and the game sends each slot's list to every member
// with the leader written on the creature. The story's own (contents command 0xdac mode 3 -> 0x117b18 -> 0x2a1ed4 -> 0x659280 ->
// 0x6599c0) attaches only to the process's own player, in a list no other process sees: with it a member's story follow could only
// be made for the host's player (the creature would not come to the member's work spot), no other process could answer "is it
// following" for it, and the game's own refusals read it for the host alone.
// So in a session the story's follow rides the invited one, and what makes it the story's is co-op's own:
//   The escort record, on the authority: creature data id -> the leading player's session slot and node, and its owner (below).
//   Sent whole to every member when it changes (PartyEscorts). The record is the truth: every kRetry seconds, at a safe moment, the
//   authority attaches an escort whose creature is in this stage and does not follow its leader (after an ask, a group move, a
//   rejoin, a hand-over, an attach that failed). The attach is the game's 0x657a20(party manager, &leader id, &creature id, 1, 0),
//   after the game's own leave when another player leads the creature, and after one invited follower of the leader that is no
//   escort has left when the leader's five places are taken (the game's story attach makes room the same way). The attach is then
//   accepted as the authority's party tick accepts an invite (accept()): the story's follow does not ask the creature, as the
//   story's own attach does not, and the tick's ask (0x16570) says no to a creature the story holds. Every escort is matched at
//   every look. Not while the group is on its way to another area (travel::moving): an escort released for the move is attached
//   where it arrives, not before the stage changes.
//   The owner: the story step whose start made it (the running record's content and that content's quest, owner::running(); a
//   member's ask carries its record's content). A newer start of the same creature owns it from then. Each escort is a claim (kind
//   escort, local on the authority, owner the authority's node so a leader that leaves does not end it): every kEscortTtl the
//   owner's quest is read: 3 renews, up to kQuestMax; 4 gives it up, the escort is released ("its story step is over, no release
//   came": the close cancelled the content, so no release record of it can still run, TANGROWTH-FOLLOW-RE G1..G3 after the fact);
//   anything else (no quest, no owner, a quest at 1 / 2) renews kUnknownMax looks, then it is given up too: a scripted release, the
//   leader's word or the session's end ends it sooner.
//   The record in the save (pkp_coop_escort_marks.cpp): the game's own story mark of a creature, in the row the running game
//   reads: the authority's own save, and on a member the copy of the host's rows it reads while visiting (a member's own save is
//   never written). The game's own "is it the story's follower" answers then hold for an escort on every process, and the record
//   is in the save the story is in. A row is named by the creature's save index, read from the live creature (and sent with the
//   record). The owners go in the group-state file by that index (owner::put). The authority finds the saved record at its looks:
//   a creature of this stage whose row is marked and that is in no record is an escort of its own player, by default (a mark names
//   no leader, and at a session's opening no other player is there), owned as the file says, or by nobody (a legacy mark: the game
//   itself writes the mark in solo play, so this stays). Nothing is sent before the first look, so no member clears a mark the
//   authority has not read yet.
//   A leader by default (from the save, after its leader left, after the kGone rule, a start the authority ran for a member) is
//   replaced by the next player whose own story asks for the creature; a leader that asked, or that led the creature by
//   invitation, keeps it.
//   Outside a session the game puts a marked creature in its story list when the creature spawns (0x296474), which is before a
//   session opens: on every process a creature found in that list is taken out by the story's own leave (the invite refuses a
//   creature in it, and no other process sees it). On the authority it is an escort first; the leave clears its mark and the
//   record's next write sets it again.
//   "Follows its leader" is: the creature names the leader and is in the leader's invited list (the lists are emptied at a stage
//   change with no leave, so a creature can name a leader no list knows; the invite asks the lists alone, 0x659f40).
//   0x2a1ed4 (entry hook): the story's attach never runs in a session. On the authority the creature becomes an escort of its own
//   player (of nobody's choice when the record runs for a member: that member's own ask leads it); on a member the ask goes to the
//   authority (StoryFollow, with the member's slot and its record's content), which makes it an escort of the asker. A creature that
//   follows a session player already becomes that player's escort, whoever asks: a content whose only test is "the creature follows
//   a player" runs on every process (pkp_coop_party_table.inc), and none of them may take it from its leader. That leader's node is
//   learnt from its own ask; until then only the authority's content can release it.
//   A member's asks (a follow, the story's release, its leader's dismiss) are claims too (kind escort.ask, local on the member):
//   re-sent every kAskTtl until the record answers them, given up after kAskTries (census A-214). A release or a dismiss ends a
//   follow ask of the same creature that is still out.
//   The authority's scheduler also runs records a member's relayed notice queued (pkp_coop_feed.cpp). The first time a record
//   releases a creature that counts, whoever's notice it was: the group's story got there. The same record releasing the same
//   creature again for the notice of a player who does not lead it does not: a teammate that sees an old scene again does not
//   end a later escort.
//   A leader that leaves the session: its escorts become the authority's player's (owner call 25 of the robustness plan).
//   The group's move to another area (pkp_coop_travel.cpp): every invited follower leaves through the game's own 0x2a1dc0 first, an
//   escort too (the game clears the lists at the stage change, which is no leave: the follow mark in the save would stay), but an
//   escort stays in the record and is attached again where its creature is next seen. The other followers who can come are
//   recorded right before (pkp_coop_carry.cpp) and follow their leaders again in the next area.
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_follow_internal.h"
#include "core/pkp_coop_mut.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstdio>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::follow {

namespace {

constexpr uint64_t kInvite = 0x657a20;      // (party manager, &u16 leader id, &u16 npc id, w3 1, w4 0): the invited follow
constexpr uint64_t kLeave = 0x2a1dc0;       // (w0 0, &u16 npc actor id, w2 0, w3 1) -> the creature leaves whoever leads it (0x659588,
                                            // w3: the "busy" refusal 0x16d40 is not asked), as the game's map move calls it (0xbd784)
constexpr uint64_t kFirstOf = 0x28cc60;     // (player manager, data id) -> the first live resident of that data id, or 0
constexpr uint64_t kActorById = 0x281360;   // (player manager, &u16 actor id) -> the actor, or 0
constexpr uint64_t kActorId = 0x27fe;       // resident actor + : u16 its actor id
constexpr uint64_t kInParty = 0x1d8;        // actor vt + : bool, it is in a party
constexpr uint64_t kLeaderOf = 0x410;       // actor vt + : its leader's object, or 0
constexpr uint64_t kPartyBlock = 0x35e0;    // leader object + : its party block; +0xc u32 its save index, +0x10 u16 the leader's actor id
constexpr uint64_t kPartyIndex = 0xc, kPartyLeaderId = 0x10;
constexpr uint64_t kPartOf = 0x408;         // actor vt + : the object whose + kPartyBlock the invite and the party tick write (0x657a20)
constexpr uint64_t kPartFollowing = 0x1e;   // party block + : u8, the invite turned the creature's follow on (0x3f0ef0 w1)
constexpr uint64_t kRaise = 0x4b1d54;       // (game state + kRaiseQueue, kind, slot, 0): the host's game event raise
constexpr uint64_t kRaiseQueue = 0x3bb620;
constexpr uint32_t kRaiseParty = 4;         // kind 4: the slot's invited list is sent to the members
constexpr uint64_t kStateLeaving = 0x11;    // game state + : u8, bit 0 set: the party tick raises nothing (0x6564e0)
constexpr uint64_t kResidentLists = 0x4550;   // player manager + this + 8 * data id: the live residents of that data id (0x28cc60)
constexpr size_t kEnded = 64;                 // the releases remembered
constexpr uint64_t kStoryLeave = 0x659bf8;  // (party manager, &u16 leader id, &u16 npc id): out of the story's list, its mark cleared
constexpr uint64_t kNetIndex = 0x5a38;      // player character + : u8 its member index (its session slot)
constexpr uint64_t kListIds = 0, kListCount = 8;   // a party list: the u16 actor ids, their count
constexpr uint64_t kLeaderPlaces = 5;       // a slot's invited followers at most (0x657a20 refuses above 4 before its attach)
constexpr double kListLineEvery = 60.0;     // every process's line of the record (and on every change of it)
constexpr double kRetry = 2.0;              // the record is compared with the world this often
constexpr double kSendEvery = 1.0;          // the record is sent at most this often
constexpr double kGone = 30.0;              // a leader of unknown node absent this long has left
constexpr double kEscortTtl = 30.0;         // an escort's owner is looked at this often
constexpr double kQuestMax = 600.0;         // an escort whose owner's quest stays at 3 this long is given up (the scene never played)
constexpr uint8_t kUnknownMax = 4;          // looks of an Unknown owner in a row (4 * kEscortTtl = 120 s) before the escort is given up
constexpr size_t kEscorts = 16;

constexpr refuse::Reason kNoSlot{"follow.no_slot", journal::Area::Quest, 30.0};
constexpr refuse::Reason kReleaseKept{"follow.release_kept", journal::Area::Quest, 10.0};


// The game's own leave for the creature, from this module (the guard lets it run).
void leave(::Ctx* c, uint16_t actor) {
    State& s = st();
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint16_t>(sp + 0x10, actor);
    s.own_call = true;
    guest::call(c, base() + kLeave, 0, sp + 0x10, 0, 1, 0, sp);
    s.own_call = false;
}

// The valid ids of one of this process's party lists (at most kLeaderPlaces).
size_t list_ids(uint64_t which, uint16_t* out) {
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    const uint64_t list = pg + layout::kPartyLists + which * layout::kPartyListSize;
    if (!pg || !guest::ok(list, layout::kPartyListSize)) return 0;
    const uint64_t ids = guest::rd<uint64_t>(list + kListIds), count = guest::rd<uint64_t>(list + kListCount);
    if (count > kLeaderPlaces || !guest::ok(ids, count * 2)) return 0;
    size_t n = 0;
    for (uint64_t i = 0; i < count; ++i)
        if (const uint16_t id = guest::rd<uint16_t>(ids + i * 2); valid_id(id)) out[n++] = id;
    return n;
}

bool in_list(uint64_t which, uint16_t actor) {
    uint16_t ids[kLeaderPlaces];
    const size_t n = list_ids(which, ids);
    for (size_t i = 0; i < n; ++i)
        if (ids[i] == actor) return true;
    return false;
}

// The record's creatures whose row is known are marked. False while the save is not there.
bool save_marks(State& s) {
    bool done = true;
    for (const Escort& e : s.escorts)
        if (e.index) done = marks::put(e.index, true, s.member) && done;
    if (done) s.unmarked = false;
    return done;
}

// ---- the claims ----

// An escort's claim (the authority): its owner's story step, by its quest's state (owner::live).
lease::Live check_escort(uint64_t key, int) {
    Escort* e = escort_of(static_cast<uint16_t>(key));
    if (!e) return lease::Live::No;
    const lease::Live live = owner::live(e->owner);
    if (live != lease::Live::Yes) {
        e->yes_since = 0.0;
        if (live == lease::Live::Unknown && COOP_MUT_IF("escort_caps")) return lease::Live::Yes;
        return live;
    }
    const double now = qpc::seconds();
    if (!e->yes_since) e->yes_since = now;
    if (now - e->yes_since < kQuestMax || COOP_MUT_IF("escort_caps")) return lease::Live::Yes;
    NXLOG_W(kTag, "Co-op follow: escort %u given up: owner %s unchanged for %.0f s", e->data, owner::text(e->owner).c_str(),
            now - e->yes_since);
    return lease::Live::No;
}
// Given up (the owner's quest is closed): released at the next look, which has a Ctx and a safe moment.
void give_up_escort(uint64_t key, int, const char* why) {
    State& s = st();
    const uint16_t data = static_cast<uint16_t>(key);
    if (escort_of(data) && std::find(s.over.begin(), s.over.end(), data) == s.over.end()) s.over.push_back(data);
    const Escort* e = escort_of(data);
    NXLOG_W(kTag, "Co-op follow: escort %u given up (%s), owner %s: no release came; it is released at the next look", data, why,
            e ? owner::text(e->owner).c_str() : "gone");
}
constexpr lease::Kind kEscortKind{lease::KindId::Escort, "escort", kEscortTtl, false, &check_escort, &give_up_escort, kUnknownMax, true};

// ---- the authority: the record ----

void take_claim(Escort& e) {
    if (e.claim && lease::find(kEscortKind, e.data) == e.claim) return;
    e.claim = lease::take(kEscortKind, e.data, link::self());
}

// An escort nobody's story asked for here: this process's own player leads it until a player's story asks. Its owner is the
// group-state file's for its save index (none: a legacy mark).
void default_escort(State& s, uint16_t data, uint32_t index, const char* why) {
    const uint8_t slot = own_slot();
    if (slot >= kPlayerSlots || escort_of(data) || s.escorts.size() >= kEscorts) return;
    Escort e{data, slot, link::self()};
    e.index = static_cast<uint16_t>(index);
    e.by_default = e.from_save = true;
    owner::Saved v;
    const bool known = owner::saved(e.index, &v) && v.data == data;
    if (known) e.owner = v.owner;
    s.escorts.push_back(e);
    s.dirty = s.unmarked = true;
    NXLOG_I(kTag, "Co-op follow: character %u (save index %u) %s; it is the escort of this process's player (%u) until a player's "
            "story asks for it or the story releases it; owner %s%s", data, index, why, slot, owner::text(e.owner).c_str(),
            known ? journal::fmt(" (the group-state file, led by player %u when saved)", v.slot).c_str()
                  : " (no entry in the group-state file: its leader's Part Ways or talk ends it)");
}

// The story's own list is not used in a session: a creature the game's restore put in it before the session is taken out with
// the story's own leave (which clears its mark: the record's creatures are marked again by the next write).
void empty_story_list(::Ctx* c, State& s) {
    uint16_t ids[kLeaderPlaces];
    const size_t n = list_ids(layout::kPartyStoryList, ids);
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    const uint16_t own = n ? players(own_slot(), 0).of_index : 0;
    if (!own || !pg) return;
    const uint64_t sp = guest::scratch(c);
    for (size_t i = 0; i < n; ++i) {
        guest::wr<uint16_t>(sp + 0x10, own);
        guest::wr<uint16_t>(sp + 0x14, ids[i]);
        const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, sp + 0x14, 0, 0, 0, 0, sp));
        if (!s.member && static_cast<uint16_t>(data - 1) < kDataIdMax)
            default_escort(s, data, save_index(c, sp + 0x14), "was the story's follower before the session");
        guest::wr<uint16_t>(sp + 0x10, own);
        guest::wr<uint16_t>(sp + 0x14, ids[i]);
        s.own_call = true;
        guest::call(c, base() + kStoryLeave, pg, sp + 0x10, sp + 0x14, 0, 0, sp);
        s.own_call = false;
        NXLOG_I(kTag, "Co-op follow: character %u (actor 0x%x) was in this process's story list, restored by the game before the "
                "session; it is taken out%s", data, ids[i], escort_of(data) ? " and follows as an escort" : "");
    }
    s.unmarked = true;
}

// The saved record, as far as its creatures are in this stage: a live creature whose row in the save carries the story mark.
void discover(::Ctx* c, State& s) {
    const uint64_t pm = player_manager();
    if (!guest::ok(pm + kResidentLists, (uint64_t{kDataIdMax} + 1) * 8)) return;
    for (uint16_t data = 1; data <= kDataIdMax; ++data) {
        if (!guest::rd<uint64_t>(pm + kResidentLists + uint64_t{data} * 8) || escort_of(data)) continue;
        const uint64_t actor = guest::call(c, base() + kFirstOf, pm, data);
        const uint32_t index = actor && guest::ok(actor + kActorId, 2) ? save_index(c, actor + kActorId) : 0;
        if (marks::marked(index)) default_escort(s, data, index, "is marked in the save as the story's follower");
    }
    s.loaded = true;
}

// One invited follower of the slot that is no escort leaves, so that the slot has a free place. False when it has none to give.
bool make_room(::Ctx* c, uint8_t slot) {
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    const uint64_t list = pg + layout::kPartyLists + slot * layout::kPartyListSize;
    if (!pg || slot >= layout::kPartySlotLists || !guest::ok(list, layout::kPartyListSize)) return false;
    const uint64_t ids = guest::rd<uint64_t>(list + kListIds), count = guest::rd<uint64_t>(list + kListCount);
    if (count > kLeaderPlaces || !guest::ok(ids, count * 2)) return false;
    uint64_t used = 0;
    uint16_t free_one = 0;
    for (uint64_t i = 0; i < count; ++i) {
        const uint16_t id = guest::rd<uint16_t>(ids + i * 2);
        if (!valid_id(id)) continue;
        ++used;
        if (!free_one && !escort_of(static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, ids + i * 2)))) free_one = id;
    }
    if (used < kLeaderPlaces) return true;
    if (!free_one) return false;
    leave(c, free_one);
    return true;
}

// The escort follows its leader here, or is attached now. False when it should and does not.
bool match(::Ctx* c, Escort& e) {
    const uint64_t pm = player_manager();
    const uint64_t actor = pm ? guest::call(c, base() + kFirstOf, pm, e.data) : 0;
    if (!actor || !guest::ok(actor + kActorId, 2)) return true;   // the creature is not in this stage: nothing to match
    const uint16_t leader = players(e.slot, 0).of_index;
    if (!leader) {   // its leader's player is not here (yet)
        if (e.node != wire::kNobody || own_slot() >= kPlayerSlots) return true;   // a known node's leave is told (on_member_change)
        const double now = qpc::seconds();
        if (e.gone_at == 0.0) e.gone_at = now;
        if (now - e.gone_at < kGone) return true;
        NXLOG_I(kTag, "Co-op follow: character %u's leader, player %u, has not been here for %.0f s; it is this process's player's "
                "escort now", e.data, e.slot, now - e.gone_at);
        e.slot = own_slot();
        e.node = link::self();
        e.by_default = true;
        e.gone_at = 0.0;
        st().dirty = true;
        return false;
    }
    e.gone_at = 0.0;
    const uint64_t npc = actor + kActorId;
    const uint64_t pg = guest::deref(base() + layout::kPartyManager);
    const uint64_t sp = guest::scratch(c);
    if (!e.index) {
        e.index = static_cast<uint16_t>(save_index(c, npc));
        if (e.index) st().dirty = st().unmarked = true;   // its row is known now: marked, and told to the members
    }
    const uint16_t id = guest::rd<uint16_t>(npc);
    const uint16_t now = leader_here(c, npc);
    if (now == leader && in_list(e.slot, id)) return true;
    bool room = true;
    if (!in_list(e.slot, id)) {   // in the list already: the invite would return at once (0x659f40), only the accept is missing
        if (now && now != leader) leave(c, id);
        room = make_room(c, e.slot);
        guest::wr<uint16_t>(sp + 0x10, leader);
        guest::wr<uint16_t>(sp + 0x14, guest::rd<uint16_t>(npc));
        if (pg) guest::call(c, base() + kInvite, pg, sp + 0x10, sp + 0x14, 1, 0, sp);
    }
    if (in_list(e.slot, id)) accept(c, npc, leader, e.slot);
    const bool led = leader_here(c, npc) == leader && in_list(e.slot, id);
    if (led || !e.told)
        NXLOG_I(kTag, "Co-op follow: character %u (actor 0x%x), the escort of player %u: %s", e.data, guest::rd<uint16_t>(npc), e.slot,
                led ? "follows that player now" : room ? "the attach did not take; it is made again" : "that player has no free place");
    e.told = !led;
    return led;
}

void send_record(State& s) {
    wire::Writer w(link::self());
    w.u8(static_cast<uint8_t>(s.escorts.size()));
    for (const Escort& e : s.escorts)
        w.u16(e.data).u8(e.slot).u8(e.node).u16(e.index).u16(e.owner.content).u16(e.owner.quest)
            .u8(static_cast<uint8_t>(e.live));
    link::to_members(wire::Type::PartyEscorts, w.take());
    s.dirty = false;
    s.sent_at = qpc::seconds();
}

// The owners the group-state file keeps for the next session: every escort whose row is known.
void keep_owners(const State& s) {
    for (const Escort& e : s.escorts)
        if (e.index) owner::put(e.index, owner::Saved{e.data, e.slot, e.owner});
}

// The escorts whose claim was given up: released now (a look: a safe moment).
void release_over(::Ctx* c, State& s) {
    std::vector<uint16_t> over;
    over.swap(s.over);
    for (uint16_t data : over) {
        const Escort* e = escort_of(data);
        if (!e) continue;
        const std::string why = journal::fmt("its story step is over, no release came (owner %s)", owner::text(e->owner).c_str());
        release(c, data, why.c_str());
    }
}

}  // namespace

void adopt(::Ctx* c, uint16_t data, uint8_t slot, uint8_t node, const Owner& o, bool by_default, const std::string& who) {
    State& s = st();
    const uint64_t pm = player_manager();
    const uint64_t actor = c && pm ? guest::call(c, base() + kFirstOf, pm, data) : 0;
    Escort* had = escort_of(data);
    NXLOG_I(kTag, "Co-op follow: the story's follow of character %u, asked by %s for player %u (node %u%s): owner %s; %s", data,
            who.c_str(), slot, node, by_default ? ", by default" : "", owner::text(o).c_str(),
            had ? journal::fmt("an escort of player %u already (owner %s)", had->slot, owner::text(had->owner).c_str()).c_str()
                : "not an escort yet");
    if (had) {
        had->from_save = false;   // a story asks for it in this session
        if (o.content && (had->owner.content != o.content || had->owner.quest != o.quest)) {
            had->owner = o;   // the newest start owns it
            s.dirty = true;
        }
    }
    if (had && had->by_default && !by_default) {   // nobody's story chose that leader: the asker's does
        if (had->slot != slot)
            NXLOG_I(kTag, "Co-op follow: character %u followed player %u by default; player %u's story asks for it and leads it now",
                    data, had->slot, slot);
        had->slot = slot;
        had->node = node;
        had->by_default = had->told = false;
        had->gone_at = 0.0;
        s.dirty = true;
        return;
    }
    if (actor && guest::ok(actor + kActorId, 2)) {
        const uint16_t leader = leader_here(c, actor + kActorId);
        const int led_by = leader ? players(kIndexMax + 1, leader).index_of : -1;
        if (led_by >= 0 && led_by != slot) {
            NXLOG_I(kTag, "Co-op follow: character %u follows player %d here already; that player leads it", data, led_by);
            slot = static_cast<uint8_t>(led_by);
            node = led_by == own_slot() ? link::self() : wire::kNobody;
            by_default = false;
        }
    }
    if (Escort* e = had) {
        if (e->slot == slot && e->node == wire::kNobody && node != wire::kNobody) {
            e->node = node;   // its leader's own ask: the node is known now
            s.dirty = true;
            return;
        }
        if (e->slot == slot) return;
        NXLOG_I(kTag, "Co-op follow: character %u, the escort of player %u, is asked for by player %u; it stays with player %u", data,
                e->slot, slot, e->slot);
        return;   // the story asked again on another process: the first asker leads until the story releases it
    }
    if (s.escorts.size() >= kEscorts) {
        NXLOG_W(kTag, "Co-op follow: character %u is not made an escort: %zu are in the record already", data, s.escorts.size());
        return;
    }
    Escort e{data, slot, node};
    e.owner = o;
    e.by_default = by_default;
    s.escorts.push_back(e);
    take_claim(s.escorts.back());
    s.dirty = s.unmarked = true;
    NXLOG_I(kTag, "Co-op follow: character %u is the escort of player %u (node %u) while its story step is on (owner %s)", data, slot,
            node, owner::text(o).c_str());
}

bool led_here(const Escort& e) {
    if (link::is_authority()) return e.slot == own_slot();
    return e.node == link::self() || (e.node == wire::kNobody && e.slot == own_slot());
}

// ---- the shared helpers (pkp_coop_follow_internal.h) ----

const char* live_name(lease::Live l) { return l == lease::Live::Yes ? "on" : l == lease::Live::No ? "over" : "unknown"; }

State& st() {
    static State s;
    return s;
}

uint64_t player_manager() { return guest::rd<uint64_t>(base() + layout::kPlayerManager); }

uint16_t leader_here(::Ctx* c, uint64_t npc) {
    const uint64_t pm = player_manager();
    if (!pm) return 0;
    const uint64_t actor = guest::call(c, base() + kActorById, pm, npc);
    if (!guest::ok(actor, 8)) return 0;
    const uint64_t vt = guest::rd<uint64_t>(actor);
    if (!guest::ok(vt + kLeaderOf, 8) || !(guest::call(c, guest::rd<uint64_t>(vt + kInParty), actor) & 1)) return 0;
    const uint64_t leader = guest::call(c, guest::rd<uint64_t>(vt + kLeaderOf), actor);
    if (!guest::ok(leader + kPartyBlock + kPartyLeaderId, 2)) return 0;
    const uint16_t id = guest::rd<uint16_t>(leader + kPartyBlock + kPartyLeaderId);
    return valid_id(id) ? id : 0;
}

Players players(uint32_t index, uint16_t actor) {
    Players p;
    uint64_t chars[kPlayerCharacters];
    const size_t n = player_characters(chars);
    for (size_t i = 0; i < n; ++i) {
        const uint64_t ch = chars[i];
        if (!guest::ok(ch + kActorId, 2) || !guest::ok(ch + kNetIndex, 1)) continue;
        const uint16_t id = guest::rd<uint16_t>(ch + kActorId);
        const uint8_t net = guest::rd<uint8_t>(ch + kNetIndex);
        if (net == index && valid_id(id)) p.of_index = id;
        if (id == actor) p.index_of = net;
    }
    return p;
}

uint8_t own_slot() {
    const uint64_t own = guest::deref(player_manager() + layout::kManagerPlayer);
    return guest::ok(own + kNetIndex, 1) ? guest::rd<uint8_t>(own + kNetIndex) : static_cast<uint8_t>(kIndexMax);
}

Escort* escort_of(uint16_t data) {
    for (Escort& e : st().escorts)
        if (e.data == data) return &e;
    return nullptr;
}

uint32_t save_index(::Ctx* c, uint64_t npc) {
    const uint64_t pm = player_manager();
    const uint64_t actor = pm ? guest::call(c, base() + kActorById, pm, npc) : 0;
    if (!guest::ok(actor, 8)) return 0;
    const uint64_t vt = guest::rd<uint64_t>(actor);
    if (!guest::ok(vt + kLeaderOf, 8) || !(guest::call(c, guest::rd<uint64_t>(vt + kInParty), actor) & 1)) return 0;
    const uint64_t part = guest::call(c, guest::rd<uint64_t>(vt + kLeaderOf), actor);
    return guest::ok(part + kPartyBlock + kPartyIndex, 4) ? guest::rd<uint32_t>(part + kPartyBlock + kPartyIndex) : 0;
}

uint16_t data_of(::Ctx* c, uint64_t npc) {
    if (!guest::ok(npc, 2) || !valid_id(guest::rd<uint16_t>(npc))) return 0;
    const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, npc));
    return static_cast<uint16_t>(data - 1) < kDataIdMax ? data : 0;
}

void release(::Ctx* c, uint16_t data, const char* who) {
    State& s = st();
    for (size_t i = 0; i < s.escorts.size(); ++i) {
        if (s.escorts[i].data != data) continue;
        const Escort e = s.escorts[i];
        uint32_t index = e.index;
        lease::end(e.claim, who);
        s.escorts.erase(s.escorts.begin() + static_cast<std::ptrdiff_t>(i));
        s.dirty = true;
        const uint64_t pm = player_manager();
        const uint64_t actor = pm ? guest::call(c, base() + kFirstOf, pm, data) : 0;
        if (!index && actor && guest::ok(actor + kActorId, 2)) index = save_index(c, actor + kActorId);
        marks::put(index, false, false);
        owner::forget(static_cast<uint16_t>(index));
        if (actor && guest::ok(actor + kActorId, 2) && leader_here(c, actor + kActorId)) leave(c, guest::rd<uint16_t>(actor + kActorId));
        NXLOG_I(kTag, "Co-op follow: the story released character %u (%s); it is no escort any more (it was player %u's, owner %s)", data,
                who, e.slot, owner::text(e.owner).c_str());
        return;
    }
}

bool story_released(::Ctx* c, uint16_t data) {
    State& s = st();
    const Escort* e = escort_of(data);
    if (!e) return true;
    if (link::is_authority()) {
        actor::Record run;
        const bool in_record = actor::running(&run);
        actor::Cause cause;   // the record's cause (its notice, a chain or a credit), not only a notice's (census A-217)
        const int origin = actor::now(&cause) ? cause.node : -1;
        const uint64_t key = (uint64_t{run.entry} << 40) ^ (uint64_t{run.id} << 16) ^ data;
        bool again = false;
        for (uint64_t k : s.ended) again = again || k == key;
        if (in_record && again && origin >= 0 && e->node != wire::kNobody && origin != e->node) {
            refuse::say(kReleaseKept, origin, "content entry %u record %u releases character %u again, for %s; node %u leads it, it stays "
                        "an escort", run.entry, run.id, data, actor::name(cause).c_str(), e->node);
            return false;
        }
        if (in_record && !again && s.ended.size() < kEnded) s.ended.push_back(key);
        release(c, data, in_record ? journal::fmt("this process's content, entry %u record %u (content %u)", run.entry, run.id,
                                                  run.content).c_str()
                                   : "this process's content");
        return true;
    }
    if (led_here(*e)) ask(data, Op::Release, own_slot(), 0);   // a leader whose node the authority did not know is told by its slot
    return false;
}

// The story's follow is not the creature's choice: the invited follower (u16 actor id at npc) is taken as the party tick's accept
// takes it. The online authority's party tick 0x656200 asks 0x16570(&player, &creature, 0, &message, 1) of every invited follower
// whose follow is on and whose leader id is not set yet; on a yes it writes the leader id and raises kind 4 for the slot, on a no it
// turns the follow off and takes the creature out of the list (0x658560, not the leave 0x659588). The story's own attach
// (0x659280) asks nothing, and 0x16570 says no to a creature the story holds: an escort was dropped after every attach and followed
// nobody. Here the yes is written before the tick asks. False when the creature's follow is not on (the invite did not attach it).
bool accept(::Ctx* c, uint64_t npc, uint16_t leader, uint8_t slot) {
    const uint64_t pm = player_manager();
    const uint64_t actor = pm ? guest::call(c, base() + kActorById, pm, npc) : 0;
    if (!guest::ok(actor, 8)) return false;
    const uint64_t vt = guest::rd<uint64_t>(actor);
    if (!guest::ok(vt + kPartOf, 8) || !(guest::call(c, guest::rd<uint64_t>(vt + kInParty), actor) & 1)) return false;
    const uint64_t obj = guest::call(c, guest::rd<uint64_t>(vt + kPartOf), actor);
    const uint64_t part = obj ? obj + kPartyBlock : 0;
    if (!part || !guest::ok(part + kPartFollowing, 1) || !guest::rd<uint8_t>(part + kPartFollowing)) return false;
    guest::wr<uint16_t>(part + kPartyLeaderId, leader);
    const uint64_t gm = guest::deref(base() + layout::kGameState);
    if (gm && guest::ok(gm + kStateLeaving, 1) && !(guest::rd<uint8_t>(gm + kStateLeaving) & 1))
        guest::call(c, base() + kRaise, gm + kRaiseQueue, kRaiseParty, slot, 0);
    return true;
}

uint16_t player_actor(uint8_t slot) { return players(slot, 0).of_index; }

bool is_escort(uint16_t data) { return escort_of(data) != nullptr; }

bool escort_leader(uint16_t data, uint8_t* slot) {
    if (static_cast<uint16_t>(data - 1) >= kDataIdMax) {   // any creature
        if (st().escorts.empty()) return false;
        *slot = st().escorts.front().slot;
        return true;
    }
    const Escort* e = escort_of(data);
    if (!e) return false;
    *slot = e->slot;
    return true;
}

int on_story_follow(::Ctx* c) {
    if (!link::in_session()) return 0;
    const uint64_t npc = c->x[0];
    if (!guest::ok(npc, 2) || !valid_id(guest::rd<uint16_t>(npc))) return 0;   // 0x659280 returns at once on these: as the game does
    const uint16_t data = static_cast<uint16_t>(guest::call(c, base() + kDataIdOf, npc));
    if (static_cast<uint16_t>(data - 1) >= kDataIdMax) return 0;
    const uint8_t slot = own_slot();
    if (slot >= kPlayerSlots) {   // census A-218: the story's own attach runs (this process's player is not in the world)
        refuse::say(kNoSlot, link::self(), "the story's follow of character %u: this process's player has no session slot (%u); the "
                    "game's own attach runs", data, slot);
        return 0;
    }
    owner::learn(c);
    const Owner o = owner::running();
    if (link::is_authority()) {
        actor::Cause cause;
        const bool for_member = actor::member_now(&cause);   // census A-216: a member's record: that member's own ask leads it
        adopt(c, data, slot, link::self(), o, for_member, for_member ? actor::name(cause) : std::string("this process's story"));
        return 1;   // the story's own attach does not run: the record's tick attaches the escort
    }
    ask(data, Op::Follow, slot, o.content);
    return 1;
}

void release_for_move(::Ctx* c) {
    if (!link::in_session() || !link::is_authority()) return;
    carry::before_move(c);
    uint16_t ids[party::kInvitedMost];
    const size_t n = party::invited(ids, party::kInvitedMost);
    if (!n) return;
    for (size_t i = 0; i < n; ++i) leave(c, ids[i]);
    NXLOG_I(kTag, "Co-op follow: the group moves to another area; its %zu invited followers were released first (%zu escorts stay in "
            "the record and are attached again on arrival, the others who can come follow again there)", n, st().escorts.size());
}

void on_record_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    if (link::is_authority()) return;
    std::vector<Escort> got;
    const uint8_t n = r.u8();
    for (uint8_t i = 0; i < n && r.ok() && i < kEscorts; ++i) {
        const uint16_t data = r.u16();
        const uint8_t slot = r.u8(), node = r.u8();
        Escort e{data, slot, node, r.u16()};
        e.owner.content = r.u16();
        e.owner.quest = r.u16();
        e.live = static_cast<lease::Live>(r.u8());
        got.push_back(e);
    }
    if (!r.ok()) return;
    State& s = st();
    for (const Escort& old : s.escorts) {   // out of the record: its mark in the visiting copy goes
        bool kept = false;
        for (const Escort& e : got) kept = kept || e.index == old.index;
        if (!kept) marks::put(old.index, false, true);
    }
    s.escorts = std::move(got);
    s.unmarked = true;
    settle_asks();
}

size_t led_by(int node) {
    if (!link::is_authority()) return 0;
    size_t n = 0;
    for (const Escort& e : st().escorts) n += e.node == node;
    return n;
}

void on_member_change(int node, bool joined) {
    State& s = st();
    if (!link::is_authority()) return;
    s.dirty = true;   // a newcomer needs the record
    if (joined) return;
    for (Escort& e : s.escorts) {
        if (e.node != node) continue;
        NXLOG_I(kTag, "Co-op follow: player %u (n%d) left; its escort, character %u, is this process's player's now (owner %s)", e.slot,
                node, e.data, owner::text(e.owner).c_str());
        e.slot = own_slot();
        e.node = link::self();
        e.by_default = true;
        e.told = false;
    }
}

namespace {

// Every process: the record as it stands, at every change and every kListLineEvery, so a tester log shows who follows whom and why.
void log_record(State& s, double now) {
    std::string line;
    for (const Escort& e : s.escorts) {
        const lease::Live live = e.live;
        char one[320];
        std::snprintf(one, sizeof one, " [character %u: player %u, node %u, save index %u, %s%s, owner %s (%s), marked in this save %u]",
                      e.data, e.slot, e.node, e.index, e.from_save ? "from the save's mark" : s.member ? "the authority's record" : "asked for by a story",
                      e.by_default ? ", by default" : "", owner::text(e.owner).c_str(), live_name(live),
                      e.index ? static_cast<unsigned>(marks::marked(e.index)) : 0u);
        line += one;
    }
    if (line == s.listed && now - s.listed_at < kListLineEvery) return;
    if (line.empty() && s.listed.empty()) return;
    s.listed = line;
    s.listed_at = now;
    NXLOG_I(kTag, "Co-op follow: escorts %s (%zu):%s", s.member ? "here (the authority's copy)" : "on the authority", s.escorts.size(),
            line.empty() ? " none" : line.c_str());
}

}  // namespace

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c) return;
    if (!link::in_session()) {
        if (s.member)   // the session is over: the visiting copy keeps no mark of ours
            for (const Escort& e : s.escorts) marks::put(e.index, false, true);
        else if (!s.escorts.empty())
            NXLOG_I(kTag, "Co-op follow: the session closed; the record's %zu escort(s) stay marked in this save and their owners are "
                    "kept for the next session (the group-state file)", s.escorts.size());
        s = State{};
        return;
    }
    s.member = !link::is_authority();
    const double now = qpc::seconds();
    log_record(s, now);
    const bool look = now - s.looked_at >= kRetry && session::can_walk(in_game) && !talk::talking() && !travel::moving();
    if (!link::is_authority()) {
        send_asks();
        if (look) {
            s.looked_at = now;
            empty_story_list(c, s);
        }
        if (s.unmarked) save_marks(s);
        return;
    }
    if (look) {
        s.looked_at = now;
        owner::learn(c);
        release_over(c, s);
        discover(c, s);   // before the take-out below, whose leave clears the mark
        empty_story_list(c, s);
        for (Escort& e : s.escorts)   // every escort at every look: one that cannot be attached does not hold up the others
            if (e.slot < kPlayerSlots) match(c, e);
    }
    for (Escort& e : s.escorts) {
        if (std::find(s.over.begin(), s.over.end(), e.data) == s.over.end()) take_claim(e);   // a session's start ends every claim
        const lease::Live live = owner::live(e.owner);
        if (live != e.live) {   // the members' copy says whether its leader's dismiss is refused
            e.live = live;
            s.dirty = true;
        }
    }
    keep_owners(s);
    if (s.unmarked) save_marks(s);
    if (s.loaded && s.dirty && link::member_count() && now - s.sent_at >= kSendEvery) send_record(s);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::follow

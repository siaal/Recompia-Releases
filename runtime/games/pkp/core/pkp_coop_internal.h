// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: what the parts of seamless co-op share (pkp_coop.h). One feature, one file per job:
//   pkp_coop.cpp          the feature: the switch, the hook sites, their arming, the dispatch of each site to its part, the frame order
//   pkp_coop_session.cpp  the session: opened (host role) or searched and joined (visit role) by call once the player is in the world;
//                         a joining member is then put next to the host
//   pkp_coop_link.cpp     the co-op channel: opened with the session, drained once a frame; every rule change goes through the authority
//   pkp_coop_parts.cpp    the registry of parts (pkp_coop_parts.h): each part's session clear, member hook, whole send and tick
//   pkp_coop_wire.h       the messages: type ids and payload layouts
//   pkp_coop_story.cpp    the shared story: full permissions on every process, quest states shared
//   pkp_coop_story_steps.cpp a member's quest steps: the authority's shared states taken, with the effects a member needs
//   pkp_coop_memberhold.cpp what a member's game does not run of the story: its quest pump and flagged walk
//   pkp_coop_claims.cpp   the record claims: each content record runs on one process, a member's own records on that member
//   pkp_coop_quests.cpp   the quest authority: in a session only the authority moves quests on; a member asks it for its player's steps
//   pkp_coop_talk.cpp     the talk lock: one player at a time talks to a character
//   pkp_coop_gimmicks.cpp a gimmick a member was using when it left: freed, so the others can use it again
//   pkp_coop_owner.cpp    a gimmick whose press a story content took instead of its use: given back, so the others can use it
//   pkp_coop_catchup.cpp  what the talker's talk gives the talker alone (a name, items) given to every other member too
//   pkp_coop_lock.cpp     the input lock the catch-up's name prompt holds
//   pkp_coop_trace.cpp    the trace for testers: quest words, players and characters that move, a wall clock, in the log
//   pkp_coop_notice.cpp   lines in the game's own message log: what another member's event unlocked or moved on here, by name
//   pkp_coop_curtain.cpp  the cover over the picture while a member joins or leaves (the PC, transfer, landing and warp)
//   pkp_coop_requests.cpp the creature requests a member took on or finished, listed in every member's requests app
//   pkp_coop_mud.cpp      the cleaning request of a save that cleaned all the sludge before co-op counted it: the count raised by
//                         what is no longer in the stage
//   pkp_coop_outcomes.cpp what a finished request adds to the world (town goal, friendship), applied once for the group
//   pkp_coop_recipes.cpp  the crafting recipes any member knows, learned by every member
//   pkp_coop_unlocks.cpp  the moves and emotes any member learned, the areas visited, buildings built and area gates opened, unlocked
//                         for every member
//   pkp_coop_purchases.cpp what any member buys in a shop, given to every member (and to later joiners) too
//   pkp_coop_purchase_world.cpp the world side of a purchase the game places in the world (the rebuilding kits): which entries, their
//                         stage, and whether the object is there
//   pkp_coop_money.cpp    the Life Coins of the challenges: each member claims its own at the PC, once, into its own coins
//   pkp_coop_events.cpp   what an ended talk or scene leaves in the save (scenes played, conversations seen) kept by every member; a
//                         member's own story line steps made on the authority (the lines are a group record field)
//   pkp_coop_held.cpp     the story events a member's game holds for Link Play's request counters: let through once they are stuck
//   pkp_coop_linkqueue.cpp Link Play's request queue on a member: a talk-end record the busy queue would drop is kept and sent once it
//                         is idle; a strict request left out by an earlier session is cleared at the next session start
//   pkp_coop_travel.cpp   the group's trips: a move to another area runs only after the game's poll passed, and the host makes it for all
//   pkp_coop_discovery.cpp the Pokédex entries and habitats any member found, found by every member, with the game's own scenes
//   pkp_coop_placement.cpp a member's "object placed" notice to the contents, raised once the host has put the object in its world
//   pkp_coop_contents.cpp  a scene a content queued that the event queue refused: asked for again until it plays
//   pkp_coop_fadeout.cpp  an event chain that ended with the picture faded out and nothing to bring it back: faded in (pkp_coop_fadeout.h)
//   pkp_coop_bag.cpp      a member's bag stays its own at a join: the host's stored copy of it is never sent
//   pkp_coop_wirelog.cpp  every message sent, received, passed on or dropped, in the journal (pkp_journal.h area Sync)
//   pkp_coop_digest.cpp   the shared state's digests: the authority's, compared by every member; the entries that differ, logged on both
//   pkp_coop_bag.cpp      the game's own bag writers that fight the records (the join hand-back, stage-load clears and moves, host
//                         saves into its per-user table, a refusal's bag reset), switched off
//   pkp_coop_bags.cpp     every member's bag kept as a record of ours (a file per member key in the co-op save), written into the bag
//                         the game selects and given back at every join; the host's copy of each visitor's bag fed from it
//                         (pkp_coop_bags_store.cpp: the records' files; pkp_coop_bags_credit.cpp: a gain credited at its source)
//   pkp_coop_records.cpp  the authority's story records (effect-command record, hint groups, the materials drop, campaign history,
//                         cleaning count, open areas) written into every member's own save
//   pkp_coop_group.cpp    the group record: the shared save fields whose truth is the authority's (town flags and targets, stage
//                         flags, mission UI, trainer level, story flags, abilities, story lines, the story's save flag, area
//                         levels), held with sequence numbers outside save memory and applied into every process's save at each
//                         area load and on change
//   pkp_coop_groupfile.cpp the group-state file: the group record between sessions, written at each save point and carried with
//                         the save copy
//   pkp_coop_levels.cpp   the Environment Levels, a group record field: the level-up cue of a rise the record writes on a member
//   pkp_coop_abilities.cpp the abilities, a group record field: a member's talk sets and clears asked of the authority, its own line
//                         steps' writes held, the map refresh and the "unlocked" line of what the record wrote
//   pkp_coop_role.cpp     the role answers: at the listed permission and display checks (pkp_coop_role_table.inc) a member gets the
//                         host's answer from the game's role getters
//   pkp_coop_party.cpp    the party facts: what the party as a whole has (the creatures following any player)
//   pkp_coop_party_bags.cpp the party facts, the bags: how many of an item each player holds (the authority's sums of the bag
//                         records, sent to every member)
//   pkp_coop_party_answers.cpp the party answers: at the listed checks of one player (pkp_coop_party_table.inc) every process
//                         answers for the party, and a refusal a session has no reason for does not refuse
//   pkp_coop_story_flags.cpp the story flags (contents condition 0x32): set by any player's record (a member's set asked of the
//                         authority), cleared by the authority's; the group record carries them
//   pkp_coop_friendship.cpp a member's friendship gains with a creature made on the authority (the group's), its records shown to all
//   pkp_coop_feed.cpp     what a member's player did to a creature (talked to it), posted to the authority's contents scheduler
//   pkp_coop_actor.cpp    who caused what the authority runs (pkp_coop_actor.h): the scopes, each queued record's cause, the
//                         warps and push of a member's record left out on the host's player; pkp_coop_actor_ledger.cpp the credits
//   pkp_coop_newcomer.cpp a member's first talk with a new creature (it moves in) made on the authority, as the host's own talk
//   pkp_coop_doors.cpp    the session's doors in the menus: the PC's Link Play screen makes no session call, the pause menu never
//                         sends a teammate home or rejects one; Save and Quit stays
//   pkp_coop_title.cpp    a co-op start goes past the title screen on its own, with no "did not disconnect correctly" message
//   pkp_coop_follow.cpp   a story follower is an escort: it follows the player who asked until the story releases it (the escort
//                         record); a member's party leave takes no other player's follower; the release at a group move
//   pkp_coop_escort_marks.cpp the escort record in the save: the game's own story mark of a character, on every process
//   pkp_coop_savecopy.cpp the one shared save: the authority's save points copied to every member's co-op folder, stamped
//                         (pkp_coop_saveset.cpp: the folder's files on disk)
//   pkp_coop_drop.cpp     a player's leave or drop told apart, the host's close, a lost session's rejoin window and a member's close
//   pkp_coop_join.cpp     drop-in / drop-out: a joiner's steps as one sequence, a leaver's ends in one summary (pkp_coop_join.h)
//   pkp_coop_cutoff.cpp   when a process is cut off is ours: the game's own self-disconnects are held in a session (logged), the
//                         channel's watchdog and the drop path decide
//   pkp_coop_stage.cpp    co-op stage mode: the game's Cloud Island test answers yes at the rows of pkp_coop_stage_table.inc, so
//                         every process uses Cloud Island's record set for those families, kept the group's (seeded, saved, carried)
//   pkp_coop_builddone.cpp a member's building completion made the host's "building completed" notice on the authority
//   pkp_coop_worldaction.cpp a member's world actions (one table: a script command or contents action whose world write only the
//                         authority makes): captured on the member as an intent, run on the authority through the game's own code
//   pkp_coop_caps.cpp     what each node's build can do (its Caps bits, heard at the join): new paths only between nodes that have them
//   pkp_coop_confirmtalk.cpp the build confirm talk (a state-9 worker's balloon) offered to every player: the authority sends the
//                         balloon again at a member's entry and talk ask, a member that still lacks it adds it locally
//   pkp_coop_reconcile.cpp records that wait on a state that is already true: a spent record's scene never played, a notice
//                         that already happened, a walk that never arrived (one generic check, no per-content rows)
//   pkp_coop_repairs.cpp  old saves' stuck story states repaired on the authority: the stage flags at each area load, the area-1
//                         kit offer and the missing walking character after the stage start
//   pkp_coop_entry.cpp    the area entry: the trip window (nothing applied while an area loads) and a member's pull of the group's
//                         state after each of its own area entries
//   pkp_coop_intents.cpp  a member's actions only the authority may make happen (talks, scene ends, presses, feeds, first talks,
//                         quest asks, request outcomes): one acknowledged queue, applied on the authority and retired by rule
// The parts run on the game thread (the game's own code at a hook site, or the game-frame tick) unless a comment says otherwise. Each
// part keeps its own state; pkp_coop.cpp resets them all when the feature is removed.
#pragma once
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nxrt/abi.h"
#include "nxrt/overlay_canvas.h"
#include "core/pkp_coop.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop {

// The launch's facts, fixed at install: main's base and this process's role. Who is in the group is whoever is in the session
// (drop-in / drop-out: no launch roster is waited for, census A-240 / A-241).
uint64_t base();
CoopRole role();
// This player's member key (the launch's 32 lower-case hex digits; the same on every launch of this player in the group).
const std::string& member_key();
// The same key as its 16 bytes (the hex pairs in order), as the messages carry it; all 0 before install.
constexpr size_t kMemberKeyBytes = 16;
const uint8_t* member_key_bytes();

// The game state's Link Play session bits (layout::kSession*); 0 with no game state or no session.
uint8_t session_bits();
// The game state's stage byte (GM + layout::kStateStage); 0 with no game state.
uint8_t stage_here();
// The local player's character (the player manager's first slot); 0 while there is none.
uint64_t local_player();
// Bit i: a player character with member index i (its session slot, character +0x5a38) is in this world (player manager +0x30..+0x48).
uint32_t players_present();
// The player characters in this world: the player manager's four slots +0x30..+0x48 in order (this process's own first), the empty
// ones left out; how many were written to out. The one walk every "each session player" answer uses.
constexpr size_t kPlayerCharacters = 4;
size_t player_characters(uint64_t (&out)[kPlayerCharacters]);

namespace session {
// Opens or joins the session by role once the player is in the world (play mode's in_game); retries with a backoff; logs each step.
void tick(::Ctx* c, bool in_game);
void reset();
// The player walks: in the world, no event running, no autosave in progress.
bool can_walk(bool in_game);
// Why can_walk is false (its first failing test, for a log line), or nullptr when it is true.
const char* walk_block(bool in_game);
// Why the world is not safe to change now (not in play, no player, an autosave running), or nullptr: can_walk without the event
// bus. For what the authority applies for a member that touches neither its own player's talk nor its scene queue.
const char* world_block(bool in_game);
// The stage the player is in (GM+0x18; 0 while the game state is not there).
uint8_t area_stage();
// The area's data is loaded and still: play ran in it (play mode's in_game), or its stage has held for a while and the stage-change
// record is not active. Holds under a game menu or a talk too, where in_game is false.
bool area_settled(bool in_game);
}  // namespace session

namespace link {
// Opens the channel once the session is up, then runs the handlers of what arrived (once a frame). reset() closes it.
void tick(::Ctx* c);
void reset();
// The channel is open and this process is in its session (the authority known); this process's node (wire::kNobody outside it),
// whether it is the authority, and the authority's node.
bool in_session();
// How many other members the channel has (not this process), and their nodes.
size_t member_count();
std::vector<int> members();
uint8_t self();
bool is_authority();
// This process's side holds the group's world: in a session the authority, outside one the launch's host.
bool acting_authority();
// How many messages from the authority were delivered to this process's routes so far (flight recorder: what the sync applied).
uint32_t from_authority_count();
int authority();
// A rule change of this process's player (a shared route): to the authority, which applies it and passes it on to every other member.
bool share(wire::Type type, std::vector<uint8_t>&& payload);
// One message to the authority, to one node, or (the authority) to every member.
bool to_authority(wire::Type type, std::vector<uint8_t>&& payload);
bool to_node(int node, wire::Type type, std::vector<uint8_t>&& payload);
void to_members(wire::Type type, const std::vector<uint8_t>& payload);
// The messages held while this process was in its trip window (entry::in_trip()), run through the routes again in arrival order,
// with c as their context (pkp_coop_entry.cpp, once the window has closed); how many there were. held_count(): how many are kept.
size_t replay_held(::Ctx* c);
size_t held_count();
}  // namespace link

namespace entry {
// The hook sites (pkp_coop.cpp), both return 0 (the game's code runs on). Entry 0xbcde0, the trip act step (x0 = the record): the
// trip window opens. Entry 0xb4240, the stage play start (x0 = GM): the entry is counted, the window closes, the held messages run,
// and a member pulls the group's state.
int on_trip_filed(::Ctx* c);
int on_play_start(::Ctx* c);
// Inside the trip window: from this process's trip filing (or its join of a session as a member) to its next stage play start.
// The held routes' messages wait and the held ticks (pkp_coop.cpp game_frame) do not run inside it.
bool in_trip();
// The area entries this launch has seen.
uint32_t epoch();
// Not in the trip window and, on a member, the authority answered the pull of the last entry (it answers after its parts sent their
// whole state, or after a time limit with a warning).
bool synced();
// The window's time limits and a member's pull until it is answered (once a frame, first).
void tick(::Ctx* c, bool in_game);
// This process joined (as a member opens the window) or left (closes it) a session's channel (pkp_coop_link.cpp on_member).
void on_session_change(bool joined, bool authority);
// Another member left (its node): its deferred or pending pull is dropped (pkp_coop_link.cpp on_member).
void on_member_left(int node);
// The messages (pkp_coop_link.cpp).
void on_pull_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // the authority: a member's pull after its entry
void on_done_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority answered its pull
void reset();
}  // namespace entry

namespace intents {
// A member's action that only the authority's world and story may make happen (pkp_coop_intents.cpp). The kinds, and what a and b
// carry (wire::Type::Intent):
// 1 was "talked to", 2 a contents notice, 3 "object used": a member's own scheduler takes those since slice R14 (pkp_coop_claims.h).
enum class Kind : uint8_t {
    Fed = 4,        // a field feed (0x333be0, then the notice 0x136548): a = the data id, b = the item | 0x8000 the feed's flag
    Newcomer = 5,   // a first talk's befriend 0x3b9674: a = the creature's actor handle | its chara << 16
    QuestAsk = 6,   // a quest flag set 0x5d8774 the member's player made: a = the quest id, b = the member's state of it (1..3)
    Outcome = 7,    // a unique request's world part (0x618304): a = the request id (1..200)
    FriendGain = 8,   // a friendship gain 0x3a89fc (pkp_coop_friendship.cpp): a = the creature's actor handle | its chara << 16, b = the
                      // amount (bits 0..15) | the once-gate mask << 16
    FriendFlag = 9,   // script callback slot 175's friend record flag: a = the chara, b = the byte (0x17a)
    TalkArmed = 10,   // script callback slot 195's talk record flag +0x10 (pkp_coop_talkrec.cpp): a = the chara
    StorySkit = 11,   // a story talk a record of the member's claims set (pkp_coop_skits.cpp): a = the data id | the scene << 16,
                      // b = the content | the member's scene before it << 16 (the authority sets it only over that one)
    StoryOrder = 12,  // a character order (walk, place, pose, join) a record of the member's claims gave (pkp_coop_orders.cpp): a =
                      // the action id | the character's data id << 16, b = the content | the record id << 16; words = the action's
                      // own words (id first), which the authority runs through the same action
    WorldAction = 13, // a world action a member's game would have made itself (pkp_coop_worldaction.cpp, its table): a = the action's
                      // op | its source << 16 (worldaction::Source), b = the action's own target fact (per row); words = the row's
                      // payload (op first). Sent only to an authority that advertises caps::kWorldAction
};
constexpr size_t kIntentWordsMax = 9;   // an intent's own words (StoryOrder: the longest order action is 9 words)
struct Intent {
    uint32_t seq = 0;       // the origin's own count (from 1)
    uint8_t origin = 0;     // the member's node
    Kind kind = Kind::Fed;
    uint8_t stage = 0;      // the origin's stage when it happened
    uint32_t a = 0, b = 0;
    uint8_t nwords = 0;     // words in use (0 for every kind but StoryOrder and WorldAction)
    uint32_t words[kIntentWordsMax] = {};
};
// What an owner's apply made of an intent on the authority.
enum class Verdict : uint8_t {
    Wait,       // not now (no scheduler, not listed yet, the request's close not written here yet): tried again
    Applied,    // done here (rule 1: retired)
    NoTarget,   // a feed's or first talk's creature is not here (rule 3: retired 30 s after the authority's area entry)
    Done,       // nothing to do here (made before, or another way): retired
    Refused,    // not one this authority makes (the quest is past that state here): retired
};
struct Result {
    Verdict verdict = Verdict::Wait;
    uint32_t records = 0;
    const char* why = "";
};
// A member (standing Member; Joining: kept until Member), from a hook site: one intent queued for the authority, sent in order by
// tick(). Its sequence (0: neither, refused with a line). An equal one not sent yet is that one (QuestAsk: one not retired yet).
uint32_t add(Kind kind, uint8_t stage, uint32_t a, uint32_t b = 0);
// As add(), with the intent's own words (at most kIntentWordsMax). Two with the same words are two (each order counts).
uint32_t add_words(Kind kind, uint8_t stage, uint32_t a, uint32_t b, const uint32_t* words, size_t n);
// A member: the intent of this sequence is not retired yet (0: false).
bool open(uint32_t seq);
// The authority: a waiting intent of this kind for a is made another way (its own player's run): retired as done.
void retire_matching(Kind kind, uint32_t a, const char* why);
// The authority (pkp_coop.cpp's dispatch): the stage play start 0xb4240 (a creature's intent waits kNoTarget from here).
void on_area_entry();
// Why this process's contents scheduler cannot take a notice now, or nullptr when it can (its gate GM+0x8c bit 0, 0x538750(),
// 0xb530c(GM); no stage-change request; no autosave step 1..5). The authority posts members' feed notices and the building completions
// (pkp_coop_builddone.cpp) at that moment, whatever its own player does.
const char* post_block(::Ctx* c);
// The messages (pkp_coop_link.cpp).
void on_intent_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // the authority: a member's intent
void on_ack_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);      // a member: the authority queued or retired one
// This process joined or left a session (both queues start over, but for what was made while Joining); another member joined or left.
void on_session_change(bool joined);
void on_member_change(int node, bool joined);
// A member sends its intents; the authority applies and retires its queue (once a frame, a held tick: never in the trip window).
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace intents

namespace story {
// The hook sites (pkp_coop.cpp): each returns what the site's hook returns.
int on_mask_start(::Ctx* c);     // midhook 0xb0f74: the mask builder's arguments
int on_mask_pattern(::Ctx* c);   // midhook 0xb1030: the story-area online pattern
int on_quest_state(::Ctx* c);    // entry 0x5d865c
int on_quest_flag(::Ctx* c);     // entry 0x5d8774: logged (a member's set is pkp_coop_quests.cpp's first)
int on_quest_effect(::Ctx* c);   // entry 0x11b214: world effects run on the authority only
int on_wild_pop(::Ctx* c);       // entry 0x1240dc: a member's wild-creature appearance is sent to the authority
int on_town_action(::Ctx* c);    // entry 0x10c270: story-line step action 6 (town register) runs on the authority only
// The messages (pkp_coop_link.cpp).
void on_states_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_digest_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_wild_pop_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_music_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The authority: moves the quests behind another member's state one step on; shares the quest states that rose here (once a
// frame, after the channel's handlers).
void tick(::Ctx* c);
// For a member's steps (pkp_coop_story_steps.cpp). target: the authority's state of quest id (1..1000) as its last StoryDigest (or a
// later StoryStates) had it (0: none).
// quest_state: quest id's state in this save (-1: not readable). pump_open: the pump could run now (0x1186ec(0) not busy, and
// 0x119640's own gate). run_set: the quest's effect commands of its close (set A) or its complete (set B), through the game's own
// 0x11c0a4 and its dispatcher 0x11b214 (on_quest_effect). write_state: the state through the game's setter 0x5d865c, as a step's
// own write; true when the save holds it then. relist: the stage start's list rebuild behind its gate (true when it listed).
// digest_taken: a StoryDigest (every quest's state) was taken this session, so target() holds the authority's whole story.
uint8_t target(uint32_t id);
// lower_due: the digests' pull (story::pull) found this member ahead of the authority on quest id: its steps write the target, a
// lower state, through the setter alone (no sets), then lower_done.
bool lower_due(uint32_t id);
void lower_done(uint32_t id);
bool digest_taken();
int quest_state(uint32_t id);
bool pump_open(::Ctx* c);
void run_set(::Ctx* c, uint32_t id, bool close);
// A member's step (pkp_coop_story_steps.cpp), as the pump's: the complete's content post (r = 0x11a920(id); r in 1..1200 and no
// live entry here holds content r -> 0x11c4a0(SC, r, 0)), and the close's content cancel 0x11c3a0(QL, id). The post's content id
// (0: none posted, and why in *why).
uint32_t post_content(::Ctx* c, uint32_t id, const char** why);
void cancel_content(::Ctx* c, uint32_t id);
bool write_state(::Ctx* c, uint32_t id, uint8_t state);
bool relist(::Ctx* c);
// This process joined or left a session: the other members' states are learnt again, and all of this process's are sent.
void on_session_change();
// A member pulled the group's state (parts::full_send): all of this process's quest states and its cleared set are sent again, so
// the member catches up; whole_due(): not all of it has gone out yet.
void send_whole();
bool whole_due();
void reset();
// The group's world is past its opening: the first talk's quest is closed in this save or on another member (saved, so it holds
// across boots, and a newcomer learns it from the authority's states).
bool world_started();
// The contents re-arm at the area entry (pkp_coop_entry.cpp, entry 0xb4240; RE-Q2d-Q4-Q11.md fix design 1). The stage start 0xb2920
// armed this area's contents from the quest states it loaded, before 0xb4240. entry_mark() remembers the quest states when the
// entry hook starts; entry_rearm(), after what the entry applied (the held messages, the group's state), compares. On the authority,
// when a state changed: the lists are rebuilt as at a stage start (behind its gate), 0x11a2c0(QL) arms the contents of the quests
// now at state 3 (it skips one already armed or saved), and each quest that left state 3 has its content cancelled
// (0x11c3a0(QL, id)). A member counts only (contents are armed and cancelled by the authority). Never 0xb2d20 or 0x132758 again
// (they would free the resource of a live content).
// Today nothing the entry applies writes a quest state inside the hook (a held StoryStates / StoryDigest only raises the targets;
// the authority's pump steps them on later frames, through the game's own step, which arms its content itself, and a member's steps
// run outside the hook and arm nothing), so changed is 0 and nothing is armed here.
struct Rearm {
    uint32_t changed = 0;     // quests whose state changed since entry_mark
    uint32_t armed = 0;       // new active entries: the scheduler's count (SC +0) right after 0x11a2c0, minus the count before it
    uint32_t left = 0;        // quests that left state 3: 0x11c3a0 called for each (it does nothing for a content with no entry)
    uint32_t active = 0;      // the scheduler's active entries afterwards (SC +0)
    bool rebuilt = false;     // the lists were rebuilt
};
void entry_mark();
Rearm entry_rearm(::Ctx* c);
}  // namespace story

namespace steps {
// Once a frame outside the trip window, on a member in the session: the quests behind the authority's shared states taken (the
// crossed effect sets, then the state), the lists rebuilt.
void tick(::Ctx* c);
// For on_quest_effect: a set of a member's step runs now, and whether that step is live (else a replay: no popups, no music).
bool running();
bool live();
void on_session_change();
void reset();
}  // namespace steps

namespace memberhold {
// The hook sites (pkp_coop.cpp), on a member in the host's world (the game's session bits): entry 0x11b600 the quest pump, entry
// 0x119f60 the flagged quests' walk of list C; each returns 1 there (the function does not run), 0 everywhere else. The stage
// start's walk runs on the GmSetupSub thread. (A member's content records run under the record claims, pkp_coop_claims.h.)
int on_pump(::Ctx* c);
int on_flag_steps(::Ctx* c);
void tick();                            // the game thread: the first hold of each kind in a session, in the journal
void on_session_change(bool joined);    // on a leave: the session's counts in the journal
void reset();
}  // namespace memberhold

namespace quests {
// The hook site (pkp_coop.cpp): entry 0x5d8774, a quest's flag set. On a member in the session the set does not run (returns 1);
// a step its own player made is asked of the authority. 0 everywhere else (the game's own set runs).
int on_quest_flag(::Ctx* c);
// Sets quest id's flag in S as co-op's own step, on the authority (its catch-up, its answer to an ask).
void set_flag(::Ctx* c, uint64_t s, uint32_t id);
// Clears it again (the same setter, value 0): the authority's catch-up, a flag of its own it gave up or the session ended on.
void clear_flag(::Ctx* c, uint64_t s, uint32_t id);
// This process is a member in the session (the visit role, the game's visitor bits, the channel up and not the authority): it
// moves no quest by itself (its pump is held, pkp_coop_memberhold.cpp) and shares no quest state.
bool member_rules();
// The authority, a member's ask (intents::Kind::QuestAsk; pkp_coop_intents.cpp): valid, and its apply (the flag set once the quest
// is in its state's list here; it waits while the authority is behind that state, and is refused once it is past it).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
void on_session_change();
void reset();
}  // namespace quests

namespace requests {
// The hook site (pkp_coop.cpp): entry 0x11435c, the bind gate; a member answers as the game does at home.
int on_giver_check(::Ctx* c);
// Midhook 0x621be8 in a general request's completion 0x6218e0: a replay of the step (w21 bit 0) skips its town goal (x0 = 0) in a
// session, so each hand-in counts once, on the talker's process; the talker's own step (w21 0, w20 1) shares its reward.
int on_general_goal(::Ctx* c);
// Midhooks 0x6522ec / 0x652940, the cleaning count's online gate (`tbz w0, #0` after IsOnline in 0x6520e0 / 0x652880): in a session
// the authority counts (w0 = 0), a member keeps the game's skip and takes the authority's count (story record 8).
int on_clean_count(::Ctx* c);
// The message (pkp_coop_link.cpp): kept until this player can take it.
void on_unique_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Applies what other members shared when this player can walk and talks to no one, reads this player's request records and shares
// what changed (once a frame, after the channel's handlers).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the records are read again, the whole list sent
void send_whole();   // a member pulled (parts::full_send): the whole list is sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
// For the outcomes: the id's slot in the unique request manager (0: no manager), the request component of the creature bound to a
// slot and loaded here (0: none), and the request lists.
uint64_t request_manager();   // MU: the manager the completion step takes (slot = MU + id * 16)
uint64_t request_slot(uint32_t id);
uint64_t request_component(::Ctx* c, uint64_t slot);
// The state byte of request id in this save (1..5; 0: no save), and its row (#1557) as the checker and the completion read it (0: no
// table or row).
uint8_t request_state(uint32_t id);
uint64_t request_row(::Ctx* c, uint32_t id);
bool story_request(uint32_t id);   // also a story step: one completion closes it for the group
// The authority: node origin handed request id in; it is closed here at the next safe moment, and the close is shared.
void close(uint32_t id, uint8_t origin);
// The authority: the world part of node origin's finished request id waits for its creature; outcomes::world_part runs it at this
// module's safe moment once the creature is bound and loaded here (memory only, for the session). world_waits: one waits for id.
void await_creature(uint32_t id, uint8_t origin);
bool world_waits(uint32_t id);
}  // namespace requests

namespace mud {
// The authority, in the cleaning request's stage while that request is taken: scans the stage for the sludge left over a few seconds
// of frames, twice, and raises the cleaning count by what was removed before it counted (once a frame, after the requests).
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace mud

namespace outcomes {
// The hook sites (pkp_coop.cpp), in the completion step 0x618304.
int on_goal_count(::Ctx* c);   // midhook 0x61858c: decides the run's town goal (+1) and friendship; x0 = 0 skips the goal
int on_friendship(::Ctx* c);   // entry 0x619410: the step's friendship, skipped as decided
int on_completion_ui(::Ctx* c);      // midhook 0x618884 `cbz w8`: while the authority runs a member's step, w8 = 0 (no UI trigger, #14)
int on_completion_offer(::Ctx* c);   // midhook 0x619590 `cmp w9, #1`: the same run, w9 = 2 (no follow-up offer, #15)
// The authority, a member's finished request (intents::Kind::Outcome; pkp_coop_intents.cpp): valid; its receipt (the request is
// closed for the group, and whether a world part is still to run: Wait, or Done; waiting: one for the id waited already); its apply
// once the close has run here (the world part now when the creature is bound and loaded here, else handed to
// requests::await_creature, and the intent is retired either way).
bool valid_intent(const intents::Intent& it);
intents::Result receive_intent(const intents::Intent& it, bool waiting);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
// The authority, requests::await_creature's creature is loaded: the world part of node origin's request id, unless the group's
// ledger has it already (the host's own hand-in meanwhile). What it made of it, for the log; nullptr: the creature is not loaded
// after all, it still waits.
const char* world_part(::Ctx* c, uint32_t id, uint8_t origin);
void reset();
}  // namespace outcomes

namespace recipes {
// The message (pkp_coop_link.cpp): kept until this player can learn it.
void on_known_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Teaches what other members know when this player can walk and talks to no one, reads this player's recipes and shares the new
// ones (once a frame, after the channel's handlers).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the recipes are read again, the whole list sent
void send_whole();   // a member pulled (parts::full_send): the whole list is sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace recipes

namespace events {
// The messages (pkp_coop_link.cpp): kept until this player can take them.
void on_history_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_lines_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Takes what other members' events left when this player can walk and talks to no one, reads this player's and shares what grew
// (once a frame, after the channel's handlers).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: everything is read and sent again
void send_whole();   // a member pulled (parts::full_send): everything is sent at the next look
bool whole_due();   // that whole send has not gone out yet
// A member: a story line of its own is asked of the authority and the group record does not show it yet (the holds of what that
// line's step wrote stay on meanwhile, pkp_coop_abilities.cpp).
bool asking_lines();
void reset();
}  // namespace events
namespace unlocks {
// The hook site (pkp_coop.cpp): midhook 0x5c05c0, the area gate record's session guard (`tbnz w0, #0` after 0x207b0 in the setter
// 0x5c059c): in a session the write goes through, and on a visitor the copy its getter reads is set too.
int on_area_gate_record(::Ctx* c);
// The message (pkp_coop_link.cpp): kept until this player can take it.
void on_known_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Sets what other members have when this player can walk and talks to no one, reads this player's unlock lists and shares what grew
// (once a frame, after the channel's handlers).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the lists are read again, all of them sent
void send_whole();   // a member pulled (parts::full_send): all lists are sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
// The building's history bit (m_buildingHistory bit 0, built once) in the copy the game reads here; false for an id outside 0..0x7f.
bool building_built(uint32_t id);
}  // namespace unlocks

namespace tutorials {
// The messages (pkp_coop_link.cpp): tips another member has shown, and the waiting tip another process closed.
void on_known_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_closed_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// Closes the waiting tip when it left the stage record here or elsewhere, shares the shown tips and sets the others' (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();
void send_whole();   // a member pulled (parts::full_send): the whole history is sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace tutorials

namespace hints {
void on_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // another member's habitat hints
// Shares the habitat hints that became known here and sets the others' (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();
void send_whole();   // a member pulled (parts::full_send): the whole set is sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace hints

namespace purchases {
// The hook site (pkp_coop.cpp): entry 0xe889f8, a purchase's give on the buyer's process; it is logged for the group.
int on_grant(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0xe87260, "this shop row is for offline play only"; in a session no row is.
int on_offline_only(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0xe8d428, the PC menu's "a visitor may open the shop" test; a member in a session may.
int on_shop_tile(::Ctx* c);
// True while a teammate's purchase is given here, and shortly after a received upgrade (its scripted event may still give items):
// those gives are not shared again (pkp_coop_catchup.cpp).
bool replaying();
// The messages (pkp_coop_link.cpp).
void on_purchase_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // the authority: a member bought something
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);        // the authority: a member asks for what it lacks
void on_log_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);        // a member: purchases of the group's log
// Sends this player's purchases, asks for missing ones and gives another's purchase here at a safe moment (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: what it lacks is asked again
// The authority: its log, once taken as this world's (at its first tick in a session), holds a purchase of this shop entry.
bool logged(uint16_t entry);
void reset();

// The place class: purchases the game puts in the world next to the buyer, not in the bag (pkp_coop_purchase_world.cpp).
namespace world {
// The item (of a shop entry, with its item category) is placed in the world: the game's own test.
bool is_place_class(::Ctx* c, uint32_t item, uint8_t category);
// The stage the shop row belongs to (the stage its kit is placed in); 0 when the row cannot be read.
uint8_t shop_area(::Ctx* c, uint16_t entry);
// This process's player stands in that stage (and exists).
bool in_stage(uint8_t area);
// The buyer's place: this process's own player's cell as the game's 0x84f64 gives it (u32 x | y << 16, u16 z); false without a player.
bool buyer_cell(::Ctx* c, uint32_t* cell, uint16_t* z);
// The replay of a kit: while armed, the game's placement 0x78b740 puts it next to that cell instead of next to the local player.
void arm(uint32_t cell, uint16_t z);
void disarm();
int on_place_cell(::Ctx* c);   // midhook 0x78b808 in 0x78b740, right after its read of the player's cell
// The occupied cabinet records of the world; added_since() says whether a record was occupied after the snapshot that was free before.
struct Snapshot {
    bool valid = false;
    std::bitset<0x610> occupied;
};
Snapshot snapshot();
bool added_since(const Snapshot& before);
// A shop row (LINKDATA #70) as the purchases read it; valid false when the row cannot be read.
struct ShopRow {
    bool valid = false;
    uint16_t item = 0, price = 0, stock = 0;   // stock: what a record starts with (0: unlimited)
    uint8_t area = 0;
    bool daily = false;                        // a daily lineup row (the restock refills it)
};
ShopRow shop_row(::Ctx* c, uint16_t entry);
// The item record's u32 +0xc: the object id of a category 2 item, the recipe id of a 0x0f one, the bundle id of a 0x15 one (0: none).
uint32_t item_payload(::Ctx* c, uint32_t item);
// A rebuilding kit: its object id and building row (LINKDATA #51), and the object id and row of the building it becomes.
struct Kit {
    uint16_t object = 0;
    uint8_t building = 0;
    uint16_t done_object = 0;
    uint8_t done_building = 0;
    uint8_t area = 0;   // its home area (the shop row that first sells it)
};
// The item is one of the five kits.
bool kit_of(::Ctx* c, uint32_t item, Kit* out);
// One walk of the loaded stage's placed objects: how many nodes and building objects it saw, how many building objects carry the kit's
// object id (kits) and the finished building's (done), and the first building objects as "id@state(key)" for a log line.
struct KitScan {
    bool valid = false;
    uint32_t nodes = 0, buildings = 0, kits = 0, done = 0;
    std::string seen;
};
KitScan kit_scan(const Kit& k);
}  // namespace world

// The one-time rows' repair (pkp_coop_purchase_repair.cpp): on the authority, once per area entry, a one-time shop row whose stock is
// spent while what it sold is nowhere (a kit not in the world and its building not built, a recipe not known) is put back on sale.
// Ticked from repairs::tick (once a frame), cleared with it.
namespace repair {
void tick(::Ctx* c, bool in_game);
void recheck();   // the session opened or closed: the next settled area is an entry again
void reset();
}  // namespace repair
// The authority: its log is read and taken as this world's (undelivered() can answer).
bool log_taken();
// The authority: a purchase of this shop entry is in its log and not given here yet (waiting for its area, retried, or parked), or
// this player's own buy of it is still being checked.
bool undelivered(uint16_t entry);
}  // namespace purchases

namespace stock {
// The hook sites (pkp_coop.cpp), on a member in a session off Cloud Island: the group's stock is the authority's.
int on_get(::Ctx* c);       // entry 0x646864 (M, entry): the stock left, from the own record (the authority's numbers)
int on_set(::Ctx* c);       // entry 0x646ae8 (M, entry, n): the own record, and the count taken goes to the authority
int on_restock(::Ctx* c);   // entry 0x632380 (CM): the daily restock does not run (the authority's reaches the member)
// The messages (pkp_coop_link.cpp).
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);     // the authority: counts a member took, an ask
void on_state_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's shop records
// The authority sends its records when they change; a member asks until they arrive and sends what it took (once a frame).
void tick(::Ctx* c);
void on_session_change();   // this process joined or left: asked and sent again
void send_whole();   // a member pulled (parts::full_send): the records are sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace stock

namespace shoprows {
// The message (pkp_coop_link.cpp): a member, the authority's answer for every shop row.
void on_rows_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The authority computes its rows over several frames and sends them when they change; a member writes them into its copy of the
// host's shop (once a frame; the authority only in the world).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: sent again, a member's set is dropped
void send_whole();   // a member pulled (parts::full_send): the rows are sent at the next look
bool whole_due();   // that whole send has not gone out yet
// A member: the authority's rows are written into its copy of the shop, so a bent game answer may read it.
bool applied();
void reset();
}  // namespace shoprows

namespace pclock {
// The hook site (pkp_coop.cpp): entry 0x1364f4 (SC, u8), the kind-28 notice of the PC's Shop pane (1) and challenges pane (0).
int on_pane_notice(::Ctx* c);
// The player's press on an object (midhook 0x313eb4, shared with the owner's: x0 the object, w1 the kind): a member keeps the PC's.
void on_press(::Ctx* c);
// Ends a PC menu lock the game's own way cannot end here (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the lock times and a waiting press are forgotten
void reset();
}  // namespace pclock

namespace money {
// The hook sites (pkp_coop.cpp).
int on_pay(::Ctx* c);            // entry 0x637480, the coins of a claimed challenge: on a member only once per challenge, marked paid
int on_claim_visitor(::Ctx* c);  // midhook 0x645d18, the PC's claim after its visitor test: a member's own claim pays here
// The challenges claimed in the authority's save (pkp_coop_link.cpp): a member reads it only as "the host has done it".
void on_claimed_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The authority sends what it claimed; a member's view of the done challenges follows its own claims (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the set is sent and learnt again
void send_whole();   // a member pulled (parts::full_send): the whole set is sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace money

namespace discovery {
// The hook sites (pkp_coop.cpp): the scenes the game queues on the finder's process, sent to the group.
int on_dex_scene(::Ctx* c);       // entry 0x3b9060: the "registered in the Pokédex" scene (slot, &actor id)
int on_habitat_scene(::Ctx* c);   // entry 0x45f2a0: the "new habitat" scene (slot, habitat, placed habitat, flag)
// The messages (pkp_coop_link.cpp).
void on_dex_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_dex_scene_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_habitat_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_habitat_scene_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's pass-on
void on_habitat_find_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);    // the authority: a member's own scene
// Plays another member's scene or sets its finds at a safe moment, reads this player's lists and shares what grew (once a frame).
// The authority plays no member's scene: a member's find plays on that member, the authority takes its bits only.
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the lists are read again, the whole lists sent
void send_whole();   // a member pulled (parts::full_send): the whole lists are sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace discovery
namespace held {
// The hook site (pkp_coop.cpp): entry 0x313418, the visitor's "requests answered" test: true for every caller once the counters stood
// unequal for 5 s.
int on_visitor_sync(::Ctx* c);
void on_session_change();   // this process joined or left: a stall of the counters is the old session's
void reset();
}  // namespace held
namespace linkqueue {
// The hook sites (pkp_coop.cpp).
int on_send_record(::Ctx* c);     // entry 0x2159c0: the talk-end record's send, from the talk-end walk 0x480b60
int on_session_reset(::Ctx* c);   // entry 0x214954: the visitor's request queue reset at session start
int on_receive_check(::Ctx* c);   // entry 0x2148a0: a strict request's (host) or answer's (member) seq check: a seq ahead is caught up to
// Sends a kept record once the queue is idle and the player walks (once a frame).
void tick(::Ctx* c, bool in_game);
void reset();
// A member: a request went to the host and its answer is not taken yet (q[0] != q[1]); false with no world.
bool unanswered();
// A member: a record is kept here, not sent yet (a release, a talk-end); its request is still to come.
bool kept();
// A member: a talk-end record with an entry of this actor id is kept here, not sent yet.
bool kept_talk_end(uint16_t actor);
// ---- a gimmick's release record (pkp_coop_linkqueue.cpp) ----
// The hook sites (pkp_coop.cpp): midhooks at the `tbz w0` after a close's `bl 0x313418` (site: its main offset), turned true on a
// member in a session; entry 0x214974, the generic request send, whose release records (by return address) are kept when the queue
// would refuse them. Each returns what the site's hook returns.
int on_release_gate(::Ctx* c, uint64_t site);
int on_send_request(::Ctx* c);
// This member took the object (kind, packed cell) again: a release still kept for it is dropped.
void on_take(::Ctx* c, uint16_t kind, uint32_t cell);
}  // namespace linkqueue

namespace bag {
// The hook sites (pkp_coop.cpp); each returns what the site's hook returns.
int on_join_bag_send(::Ctx* c);    // midhook 0x5728b4, the host's side of a join's bag sync: no stored bag is sent
int on_stage_bag_clear(::Ctx* c);  // entry 0x5afee0: the stage load's clear of the online bag, skipped
int on_bag_to_storage(::Ctx* c);   // entry 0x5affe0 / 0x5b0d60 (holder): the move of the bag into the PC, skipped; the share bit cleared
int on_host_bag_store(::Ctx* c);   // entry 0x5b0a60 / 0x5af6a0: the host's moves between its per-user table and a bag, skipped
int on_refusal_reset(::Ctx* c, bool releases_wait);
// Once, when the sites are armed: finds every refusal reset in the reply handlers (a `bl 0x2ecc04` then `cbz x0` in 0x226280..0x22b4a0)
// and logs whether one of the `count` hooked sites sits on it; a reset with no hook is a warning (RE-Q14-Q16-Q23.md Q16).
void verify_refusal_sites(const uint64_t* hooked, size_t count);   // midhooks in 0x226280: a member's bag reset to the host's copy, skipped
                                                      // (the record is written back instead, pkp_coop_bags.cpp; not in kind 0xb;
                                                      // kind 0x1e keeps the game's reset, bags::on_stand_trade)
}  // namespace bag

namespace bags {
// Applies this player's record to the bag the game selects, takes the bag's changes into it (or refuses a wipe), sends a member's to
// the authority and writes the records' files (once a frame, after the channel's handlers). reset() writes what changed first.
void tick(::Ctx* c);
void reset();
// Another member joined (its node): the authority answers its first record of the session again.
void on_member_joined(int node);
// A member: the host refused a request that took items out of the bag (pkp_coop_bag.cpp): the record, still the bag from before
// that request, is written back into the bag once the bag / container screen is closed.
void on_request_refused();
// A module that adds to this player's bag (a give of co-op's own) brackets the add: gain_begin right before, gain_end right after, on
// the game thread. The bag's gain in between is credited to the record at once, so no write-back (an apply, a refused request's
// restore) can take it away; a loss in between is not credited (the header of pkp_coop_bags.cpp has the rule).
void gain_begin(::Ctx* c);
void gain_end(::Ctx* c);
// How many of the item the bag the game selects now holds; -1 while it cannot be read (no player, an item held, the bag not made).
int count(::Ctx* c, uint32_t item);
// The authority: the records it holds for the players now in the session, its own first (node, the record's sequence number, its
// wire::kBagRecordSlots slot payloads; the pointers hold until the next tick). At most `most`; the count. 0 anywhere else.
struct View {
    int node;
    uint64_t seq;
    const uint64_t* slots;
};
size_t records(View* out, size_t most);
// The hook sites (pkp_coop.cpp).
int on_mirror_fill(::Ctx* c);   // entry 0x575644 (member index), the host at a join: the mirror fed from that member's record
int on_bag_screen(::Ctx* c);    // entry 0xfeee78 (screen), the bag / container screen's frame: an apply waits while it is open
int on_stand_trade(::Ctx* c);   // entry 0x223760 (sender, request), the host's stand trade: the mirror is the bag before the trade
// The messages (pkp_coop_link.cpp).
void on_record_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);    // the authority: a member's record
void on_restore_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's copy of its record
}  // namespace bags

namespace placement {
// The hook site (pkp_coop.cpp): entry 0x13596c, the "object placed" notice, from the placement 0x593120 only. On a member it waits
// until the object is in this process's world grid.
int on_placed_notice(::Ctx* c);
// Raises a waiting notice once its object is in the world and the player can walk, or after a while as the game would (once a frame).
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace placement

namespace scenes {
// Shares the talk-lock keys of the characters this process's running events hold (SceneHolds, on a change; once a frame) and keeps
// the other members' sets: holder_elsewhere(key) is the node whose scene holds that character, -1 for none.
void tick(::Ctx* c);
void on_holds_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_member(int node, bool joined, bool self);
int holder_elsewhere(uint32_t key);
void reset();
}  // namespace scenes

namespace contents {
// The hook site (pkp_coop.cpp): entry 0x12b544, a content's "play scene" command. A scene not played yet is remembered; an area
// gate's refusal or hint scene is told to travel (on_gate_refused), played or not.
int on_play_scene(::Ctx* c);
// The event slot 0's runner plays now (1..0x18ff), 0 when none (0x2946d0).
uint16_t current_event(::Ctx* c);
// A stage-change request refuses an event now (0x92210 on GM+0x3bb600: phase below 5, kind not 0xf); its phase and kind.
bool stage_request(uint32_t* phase, uint32_t* kind);
// The hook site (pkp_coop.cpp): midhook 0x4774e8 (the event setup's "every character ready" test). A remembered scene refused for a
// long time by a character another player holds takes its characters.
int on_scene_take(::Ctx* c);
// Asks the game again for a remembered scene at a safe moment until it plays (once a frame).
void tick(::Ctx* c, bool in_game);
// A scene a lost record would have queued (pkp_coop_reconcile.cpp's spent records): asked for with the same retry as a refused one.
// Polled (the reconcile's lost scenes): the same retry, given up after a few starts (a start that waited for a busy holder does not
// count), with a journal line. Other asks let go of are only logged.
enum class Ask : uint8_t { Retry, Polled };
void ask_scene(::Ctx* c, uint32_t scene, const char* why, Ask how = Ask::Retry);
// The scene's played bit in this save (0x117650's bit; an unreadable save counts as played), its event (scene table row +0x1a, 0:
// none), and whether it is remembered for a retry here (asked for by a content, ask_scene or the reconcile, not played or
// started yet), and whether slot 0's runner is past the start of this event (states 1..5: the start did not abort).
bool scene_played(uint32_t scene);
// The save's played bit of the scene is readable (scene 1..2999, the save root there): false is "unknown", where scene_played says
// played. The scene row's byte +0x20 (-1 when the row is not readable), shown in the reconcile's lines: whether it tells a repeatable
// scene from a one-time one is not known.
bool scene_known(uint32_t scene);
int scene_flag(::Ctx* c, uint32_t scene);
uint16_t event_of(::Ctx* c, uint32_t scene);
bool asking(uint32_t scene);
bool playing(uint16_t event);
void reset();
}  // namespace contents

namespace travel {
// The hook sites (pkp_coop.cpp). Entry 0xbda20, the area move by destination index: in a session a member's never runs (the host's
// move brings it; its press asks the group's vote, pkp_coop_vote.h), the host's always does (its three callers are past their fade),
// logged with its source and the vote that covers it. Midhooks 0x49bad8 / 0x49bb54, the tail calls of event callbacks 0x52 / 0x53
// into it: they mark the source for the next entry (site: the main offset). Entry 0x7b0d80, an area gate's entry (its passage): in
// a session it runs only after the group's vote for the gate's area passed, so the vote comes before anything fades. Entry 0x539408,
// a poll's start (x0 poll, w1 kind, x2 &target; StartPoll's thread): kind 1 in a group opens no game poll, the script is held for
// the vote. Entry 0xbe5f0 on a member, StageMove's receiver: a move that would self-disconnect is held and made again from tick.
int on_area_move(::Ctx* c);
int on_move_source(::Ctx* c, uint64_t site);
int on_gate_entry(::Ctx* c);
int on_poll_start(::Ctx* c);
int on_stage_move(::Ctx* c);
// The gate refused by a content (modding-docs coop-v2/sync-overhaul/RE-NS-moretodo.md). Entry 0x7b0420 (pkp_coop.cpp), a door's
// interact: an area gate's press (w1 4) is remembered. A content's refusal or hint scene for that press (contents::on_play_scene,
// right after the press) marks the gate refused; once the scene's event chain ends (entry 0x47bd00, pkp_coop.cpp), the group is asked about
// the gate as at its entry, whoever pressed. Each returns 0 / nothing: the game's code runs on.
int on_gate_press(::Ctx* c);
// Midhook 0x7b06fc, the `tbz w0, #0` after the content notice 0x7659c8 in the gate's press: w0 bit 0 clear is "a content record took
// the press" (the game's gate never goes on), so the press is a refusal or hint of the gate, and the scene it plays within
// kTakenWindow is the one gate_press_taken() tells on_play_scene about (journal "gate press taken"). No scene list.
int on_gate_taken(::Ctx* c);
bool gate_press_taken();
void on_gate_refused(::Ctx* c, uint32_t scene, uint16_t event);
void on_chain_end(::Ctx* c);
// The held presses and StageMoves, the host's departure after a pass (once a frame, after vote::tick).
void tick(::Ctx* c);
void reset();
// The group is on its way to another area: from the moment its followers were released for an agreed move until the stage change
// has run or the move was called off, and whenever the game's own stage change runs.
bool moving();
}  // namespace travel

namespace talk {
// The hook sites (pkp_coop.cpp).
int on_talk_start(::Ctx* c);   // entry 0x3180e0: the lock is asked; refused, the busy line and no talk
int on_no_talk(::Ctx* c);      // midhook 0x3181cc: no talk started after all
int on_talk_end(::Ctx* c);     // entry 0x47bd00: a slot's event chain ended
int on_talk_own(::Ctx* c);     // midhook 0x4c0574: a member is the own player of a creature living in the group's town
int on_cond_parent(::Ctx* c);   // midhook 0x4d35f8: talk condition 0x52 answers a member as the host
int on_cond_visitor(::Ctx* c);  // entry 0x4d0620: talk condition 0x25 (IsVisitor) is false for a member
int on_cond_online(::Ctx* c);   // entry 0x4d04fc: talk condition 0x22 (IsOnline) is false in the session for a character with no parents
// This process's player holds a character's talk and the talk runs.
bool talking();
// The lock key of the character whose u16 actor id is at id (guest; sp: the calls' stack for an id below the caller's, else 0), 0 for
// none; the node holding that character's talk (a grant or a talk, until its event chain ends) if not this one, else -1.
uint32_t character_key(::Ctx* c, uint64_t id, uint64_t sp = 0);
int holder_elsewhere(uint32_t key);
// The messages and member events (pkp_coop_link.cpp).
void on_ask(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_done(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_holder(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_member(::Ctx* c, int node, bool joined, bool authority, bool self);
// The held character's beat (its claim on the authority, pkp_coop_lease.h), the lease of an unused grant and the watchdog of a talk with
// nothing running (once a frame).
void tick();
void reset();
}  // namespace talk

namespace gimmicks {
// A member left (pkp_coop_link.cpp): the next while, gimmicks still held by a member index with no character are freed.
void on_member(int node, bool joined, bool self);
// The sweep after a leave (once a frame; once a second while due).
void tick(::Ctx* c, bool in_game);
void reset();
// The hook sites (pkp_coop.cpp): entry of a multi-user object class's "member left" step vt+0x228 (site: its main offset;
// x0 the object, w1 the member index). On the authority, for a member that was using the object, the rest of the game's own
// end-of-use sequence runs first (the character the member had there is let go); returns 0, the game's step runs on.
int on_shared_leave(::Ctx* c, uint64_t site);
}  // namespace gimmicks

namespace catchup {
// The hook sites (pkp_coop.cpp).
int on_name_entry(::Ctx* c);     // entry 0x43d3e0: script command 0x44, the name entry
int on_script_items(::Ctx* c);   // entry 0x12c734: script command 0xbea, items given
int on_reward_item(::Ctx* c);    // entry 0x3bcbc0: the item of a character's reward list
// A give that ran on this process for its own player: every other member gets it too (Items; nothing outside a session).
void share_give(uint16_t item, uint32_t count);
// The messages (pkp_coop_link.cpp).
void on_name_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_items_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The talker's name watch, this player's name prompt and the received items (once a frame).
void tick(::Ctx* c, bool in_game);
void reset();
// This player's name as the save keeps it for the game's language; empty before the name entry.
std::string player_name();
}  // namespace catchup

namespace notice {
// A line in the game's message log now, on the player's event slot.
void line(::Ctx* c, uint8_t slot, const char* text);
// A line for this player, shown when the player can walk (queued; once a frame in tick).
void post(const std::string& text);
// The name another member's player goes by (MemberName), or "Your teammate".
std::string name_of(uint8_t node);
void set_slot(uint8_t slot);   // this player's event slot, from a talk start
void on_name_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: names are learnt again, ours is sent
void on_member_joined();    // another member joined: ours is sent again
void reset();
}  // namespace notice

namespace curtain {
// Covers the picture (fading in) with a line of text, until lift; lift(after) keeps it up that much longer first. Game thread.
void cover(const char* text);
void lift(double after = 0.0);
void hint(const char* text);   // a second line under the text, until the next cover
bool covered();   // up and fully opaque: what it hides is not seen
// The overlay's presenting thread (the feature's overlay layer).
bool overlay_active();
void overlay_draw(gfx::OverlayCanvas& c);
void reset();
}  // namespace curtain

namespace lock {
// The local character's input lock, claimed by one part each: the bit stays set while any claim is on the character.
enum class Holder : uint8_t { Name };
void hold(Holder who, uint64_t chara);   // idempotent; a claim on another character is let go first
void release(Holder who);                // no claim left on the character: the lock is cleared
}  // namespace lock

namespace trace {
// Logs what changed since the last look (once a frame in a session): quest words, the players' and the characters' places.
void tick(bool in_game);
// The characters whose position is set (placed in this area): how many, and a hash of their record indexes and data ids; false when the
// records are not readable. What the health lines compare between processes (pkp_coop_linkhealth.cpp).
bool chara_census(uint32_t* placed, uint32_t* hash);
void reset();
}  // namespace trace

namespace wirelog {
// The link's calls (pkp_coop_link.cpp): one journal line per message, equal periodic payloads counted instead of written.
const char* type_name(uint32_t type);
struct Pending {   // a send, taken before the payload moves into the channel
    uint32_t type = 0;
    int node = 0;
    bool write = false;
    uint32_t same = 0;
    std::string payload;
};
Pending sending(uint32_t type, int node, const uint8_t* p, size_t n);
void sent(const Pending& d, bool queued);
void sent_all(uint32_t type, const uint8_t* p, size_t n, int count);
void received(uint32_t type, int from, uint8_t origin, const uint8_t* p, size_t n, const char* outcome);
void forwarded(uint32_t type, uint8_t origin, const uint8_t* p, size_t n, const char* to);   // to: " n1 n3", or ""
void dropped(uint32_t type, int from, const uint8_t* p, size_t n, const char* why);
void install();   // the journal's "who" (node and role)
void reset();
}  // namespace wirelog

namespace digest {
// One shared domain's entries as this process has them: (id, value) of every entry set, ids ascending.
struct Entry {
    uint32_t id, value;
};
using Entries = std::vector<Entry>;
// The domains' readers (each in its part's file); 0 / false when the save is not there yet.
bool quest_states(Entries& out);   // pkp_coop_story.cpp: quest id -> state word (low byte) past 0
bool abilities(Entries& out);      // pkp_coop_story.cpp: ability id -> 1
bool dex(Entries& out);            // pkp_coop_discovery.cpp: dex number -> entry bits
bool habitats(Entries& out);       // pkp_coop_discovery.cpp: habitat id -> bits
bool recipes(Entries& out);        // pkp_coop_recipes.cpp: recipe id -> 1
bool unlocks(Entries& out);        // pkp_coop_unlocks.cpp: (list << 16) | entry id -> 1, the lists any member shares
bool areas(Entries& out);          // pkp_coop_unlocks.cpp: (list << 16) | stage -> 1, the visited areas (the authority's alone)
bool scenes(Entries& out);         // pkp_coop_events.cpp: played scene id -> 1
bool area_levels(Entries& out);    // pkp_coop_digest.cpp: stage -> the level the game reads here
bool gates(Entries& out);          // pkp_coop_digest.cpp: gate id -> the byte the gate getter reads here (non-zero)
bool trainer_level(Entries& out);  // pkp_coop_digest.cpp: 0 -> m_trainerLevel
bool open_areas(Entries& out);     // pkp_coop_records.cpp: area 1..31 -> the open byte the area gate reads here (non-zero)
bool story_flags(Entries& out);    // pkp_coop_digest.cpp: flag 1..20 -> 1 (m_storyCtrlFlag)
bool homes(Entries& out);          // pkp_coop_digest.cpp: character index -> (kind << 8) | stage of its home, as read here
bool tutorials(Entries& out);      // pkp_coop_tutorials.cpp: tip id -> 1 (m_tutorialHistory bit 0)
// The authority sends its digest every few seconds; a member compares, and a union domain that differs is repaired both ways
// through its part's own queue, a pull domain that differs in 3 digests in a row takes the authority's entries through its part
// (once a frame, in a session, outside the trip window). The asks are bounded (lease kind DigestAsk).
void tick(::Ctx* c, bool in_game);
void on_digest_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_full_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_report_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The area entry's two sites (pkp_coop.cpp, right after the entry part's handler of the same site): the trip filing 0xbcde0 takes
// the union domains' bits once more (the keep), the stage play start 0xb4240 queues again what the load lost of them.
void on_trip_filed();
void on_area_entry();
// A domain's name for another part's log line ("none" for 0 or an unknown id), and how it is kept equal: "union" (repaired both
// ways), "from host" (a member takes the authority's), "pull" (a member that differs for good takes the authority's value through
// the domain's part), "watch" (logged only).
const char* describe(uint8_t id);
const char* mode_of(uint8_t id);
// A member: the last digest of this host domain differed only by this member's own extra entries (not a difference to report).
bool own_extras(uint8_t id);
// A member: another audit (the field audit's row of this domain differs) asks for the domain's repair or pull now: the authority's
// entries are asked for, and its answer repairs (union, from host) or is pulled (pull). False: the domain has no repair path (watch,
// unknown), nothing is asked.
bool request_pull(uint8_t id, const char* why);

void on_session_change();
void reset();
// FNV-1a 32 over n bytes from h (kFnvBasis to start): the digests' and the field audit's one hash.
constexpr uint32_t kFnvBasis = 2166136261u;
uint32_t fnv(uint32_t h, const uint8_t* p, size_t n);
}  // namespace digest

// ---- the pull domains' parts (pkp_coop_digest.cpp hands them the authority's entries; the authority is the truth) ----
namespace story {
// A member: every quest's target becomes the authority's state in host (quest id -> state; an absent quest is 0), and a quest this
// member is ahead on is lowered to it by its steps (pkp_coop_story_steps.cpp, story::lower_due). How many quests it changed.
size_t pull(const digest::Entries& host);
}  // namespace story
// The group record's fields (abilities, area levels, trainer level, story flags): group::pull_field below.

// ---- the union domains' repairs (each next to its part's digest reader): another member's (or, after a load, this process's own
// kept) entries are fed to the part's own queue with their origin, exactly as its message handler does; the part sets them through
// its own apply path. Each returns how many entries it queued (one already set here or already queued counts nothing). An entry
// whose origin is this process (the keep) is set quietly, with no player line naming who shared it. ----
namespace discovery {
size_t repair_dex(const digest::Entries& theirs, int origin);        // dex number -> bits (0..0xf)
size_t repair_habitats(const digest::Entries& theirs, int origin);   // habitat id -> bits (0..3)
}  // namespace discovery
namespace recipes {
size_t repair(const digest::Entries& theirs, int origin);   // recipe id -> 1
}  // namespace recipes
namespace unlocks {
size_t repair(const digest::Entries& theirs, int origin);   // (list << 16) | entry id -> 1; a list taken from the authority alone stays so
}  // namespace unlocks
namespace events {
size_t repair_scenes(const digest::Entries& theirs, int origin);   // played scene id -> 1
}  // namespace events
namespace tutorials {
size_t repair(const digest::Entries& theirs, int origin);   // tip id -> 1
}  // namespace tutorials

// ---- the field audit (pkp_coop_fields.cpp): every shared save field of the field table, compared and logged; a row that differs
// for good asks its digest domain's repair or pull (digest::request_pull), it never writes itself ----
namespace fields {
// The authority hashes the fields' rows (a budget a frame) and sends them; a member compares (once a frame, outside the trip window).
void tick();
// The authority sent EntryDone to a member (pkp_coop_entry.cpp): a whole round goes out once the one under way is done.
void on_entry_done();
void on_digest_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's row hashes
void on_session_change();
void reset();
}  // namespace fields

// ---- the abilities (pkp_coop_abilities.cpp): the group record carries the bits; what a member's own talk and lines do to them ----
namespace abilities {
// The hook sites (pkp_coop.cpp), each returns 0 (the game's code runs on). Entry 0x12c35c, script command 0x12c35c (x0 = its
// words: u8 id at +4, u32 1 set / 2 clear at +8): on a member that has the record's bits the write is held over the record and asked
// of the authority. Entry 0x10c0d0, story-line step action 2 (record *(x1 + 8): +4 id, +6 0 clear), and entry 0x10c33c, step action
// 8 (the next id of a tier ladder): on a member the write is held while its line is asked (the line itself goes to the authority,
// pkp_coop_events.cpp). Midhook 0x1140e8 in the ability check 0x113f10, its "a visitor reads the host's record" branch: a member in
// the session takes the own-bits branch instead.
int on_script(::Ctx* c);
int on_line_step(::Ctx* c);
int on_tier_step(::Ctx* c);
int on_check(::Ctx* c);
// The message (pkp_coop_link.cpp): the authority runs a member's script command through the game's own 0x12c35c.
void on_set_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The group record's write into a member's bits (pkp_coop_group.cpp Field::applied): the fix-ups are made at the next tick.
void on_applied(const uint8_t* before, const uint8_t* after, size_t n, bool live);
// A member asks again for what the record does not show yet; the record's writes get their fix-ups: the map refresh of abilities
// 0x95 / 0x96, the "unlocked" line (once a frame).
void tick(::Ctx* c);
void on_session_change();   // this process joined or left: nothing is waited for
void reset();
}  // namespace abilities

// ---- the story records (pkp_coop_records.cpp): the authority's story records, written into every member's save ----
namespace records {
// The message (pkp_coop_link.cpp): a member keeps the authority's copy of one record.
void on_record_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The message (pkp_coop_link.cpp): the authority ORs the bits a member's own records set into its copy of a set-only bit record.
void on_bits_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The authority sends the records that changed; a member writes the authority's copies into its save at a safe moment (once a frame).
void tick(bool in_game);
void on_session_change();   // this process joined or left: copies forgotten, all records sent again
void send_whole();   // a member pulled (parts::full_send): all records are sent at the next look
bool whole_due();   // that whole send has not gone out yet
// A member: this record's copy of the authority is in the save (for this area, a per-area record), so a bent game answer may read it.
bool applied(uint8_t id);
void reset();
}  // namespace records
// ---- the Environment Levels (pkp_coop_levels.cpp): a field of the group record; the level-up cue of a rise it writes ----
namespace levels {
// The group record's write into a member's levels (pkp_coop_group.cpp Field::applied): a live rise gets the game's cue at the next tick.
void on_applied(const uint8_t* before, const uint8_t* after, size_t n, bool live);
void tick(::Ctx* c);   // once a frame: the cues that wait
void reset();
}  // namespace levels
// ---- the story flags (pkp_coop_story_flags.cpp): the 20 flags the content records set and test are the group's ----
namespace storyflags {
// The hook site (pkp_coop.cpp): entry 0x12c46c, contents action 0xbbd (x0 = its words). On a member that has the group record's
// flags a set runs, is held over the record and is asked of the authority (returns 0), a clear does not run (returns 1). 0
// everywhere else.
int on_flag_action(::Ctx* c);
// The message (pkp_coop_link.cpp): the authority sets the flag a member's record set.
void on_set_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// A member asks again for the sets the record does not show yet (once a frame).
void tick();
void on_session_change();   // this process joined or left: nothing is waited for
void reset();
}  // namespace storyflags
// ---- the story talks (pkp_coop_skits.cpp): each character's story talk, its bubble and the objective that follows it ----
namespace skits {
// The message (pkp_coop_link.cpp): a member keeps the authority's story talks.
void on_skits_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// The authority sends the story talks that changed; a member sets the authority's through the game's setter at a safe moment.
void tick(::Ctx* c, bool in_game);
// The authority, a member's story talk (intents::Kind::StorySkit; pkp_coop_intents.cpp): valid, and its apply (the game's setter,
// over the member's base scene only).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
// The authority, a member's run of its pool record rec (the claims' spend of this save's copy; game memory, outside the trip
// window): the record's story talks (action 0x7da) made here in its order through the setter, as its own run would have.
void member_ran(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from);
// This save's story talk of a character (the record the talk reads here; content 0 with no scene); false: none here, the professor's
// (stage data) or on Cloud Island (its own records). The set goes through the game's setter 0x3ad540; true when the scene is there.
// here_area: the caller's content belongs to the area this process is in (the reconcile's loaded contents): the professor's
// talk, kept in this area's stage data, is then read and set too.
bool story_talk(uint16_t id, uint16_t* scene, uint16_t* content, bool here_area = false);
bool set_story_talk(::Ctx* c, uint16_t id, uint16_t scene, uint16_t content, bool here_area = false);
void on_session_change();   // this process joined or left: copies forgotten, all sent again
void send_whole();   // a member pulled (parts::full_send): all are sent at the next look
bool whole_due();   // that whole send has not gone out yet
void reset();
}  // namespace skits
// ---- a member's run's content state: counters, flags, timers (pkp_coop_content_state.cpp) ----
namespace cstate {
// The authority, a member's run of its pool record rec (the claims' spend of this save's copy; game memory, outside the trip
// window): the record's content-state steps made here in its order through the game's handlers, as its own run would have.
void member_ran(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from);
// The authority, a left member's run of rec taken over here at pc: its content-state steps before pc made here.
void taken_over(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from, uint32_t pc);
// The record's flag leaves (0xa) against this process's flags, for a line; empty when its condition has none.
std::string leaves_line(uint64_t rec);
}  // namespace cstate
// ---- a member's story orders (pkp_coop_orders.cpp) ----
namespace orders {
// The entry hooks on the contents actions that order a character (walk, place, pose, join; site: the action handler's main offset):
// on a member, an action of a record of its own claims is not run here but made on the authority (1); 0 the game's own.
int on_action(::Ctx* c, uint64_t site);
// The authority, a member's order (intents::Kind::StoryOrder; pkp_coop_intents.cpp): valid, and its apply (the same action here).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
// One line per "character near a block point" leaf (0xd52) of the pool record rec's condition: the leaf's own answer on this process
// (0x168234 + 0x121690, as 0x12a418 makes it), the point's cell and box, and where this process has that character. when: the
// moment, for the line.
void log_near(::Ctx* c, uint64_t rec, const std::string& name, const char* when);
}  // namespace orders
// ---- what each node's build can do (pkp_coop_caps.cpp) ----
namespace caps {
// The bits a build advertises in its Caps message. A node that never sent one (an older build) has none.
constexpr uint32_t kWorldAction = 1u << 0;   // takes intents::Kind::WorldAction (pkp_coop_worldaction.cpp)
// This build's own bits.
uint32_t self_bits();
// The bits node advertised this session (0: none heard yet, or an older build), and the authority's.
uint32_t of(int node);
uint32_t authority();
// The message (pkp_coop_link.cpp, a shared route: every node learns every node's bits).
void on_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// This process joined or left a session (sends its own bits on a join); another node joined (the authority sends its bits again,
// so the joiner learns them) or left (forgotten).
void on_session_change(bool joined);
void on_member(int node, bool joined);
// Shares this process's own bits when due (once a frame; a send the channel did not take is tried again).
void tick();
void reset();
}  // namespace caps
// ---- a member's world actions made on the authority (pkp_coop_worldaction.cpp) ----
namespace worldaction {
// Where an action comes from: a contents action case (the 0x12f690 interpreter), an event-script command (table 0x34c1230) or a
// building's own virtual method (op = its vtable slot).
enum class Source : uint8_t { Contents = 1, Script = 2, Building = 3 };
// The hook sites (pkp_coop.cpp), one per row: each returns what its hook returns (1: the game's handler does not run here).
int on_build_confirm(::Ctx* c);    // entry 0x43e7d8, script command 0x4e (x0 = the script context)
int on_build_complete(::Ctx* c);   // entry 0x85ec8c, building vt+0x4b8 of class 0x327d8d8 (x0 = the building; after the census)
void on_session_change();          // this process joined or left: the captures in flight forgotten
void reset();
// The authority, a member's action (intents::Kind::WorldAction; pkp_coop_intents.cpp): valid, and its apply (the row's own).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
}  // namespace worldaction
// ---- the build confirm talk offered to every player (pkp_coop_confirmtalk.cpp) ----
namespace confirmtalk {
// This process's talk start (talk::on_talk_start, a press; id = &u16 actor id): on a worker whose building waits for its confirm,
// the lists and the busy test are logged, and a member with a capable authority that lacks the balloon adds it locally.
void on_talk_start(::Ctx* c, uint64_t id);
// The authority, a member's talk ask (talk::on_ask): on such a worker, the host's lists are logged and its talk list sent again.
void on_member_ask(::Ctx* c, int node, uint16_t actor);
// A member pulled the group's state at its area entry (a part's whole send): the state-9 workers' talk lists are sent again from
// the next tick (the authority).
void send_whole(int node);
bool whole_due();
// The authority: why a confirm talk may be under way for the worker (character id): this player in a talk, the balloon marks not sent,
// or a member holding the worker's talk lock. Empty when none.
std::string pending(::Ctx* c, uint16_t chara);
void tick(::Ctx* c, bool in_game);
void on_session_change();
void reset();
}  // namespace confirmtalk
// ---- the role answers (pkp_coop_role.cpp) ----
namespace answers {
// The hook sites (pkp_coop.cpp): one midhook per row of pkp_coop_role_table.inc, after a `bl` to a role getter or at a test of the
// session bits (site: its main offset). A member in a session gets the host's answer (x0, or the tested register); returns 0 (the
// game's code runs on).
int on_answer(::Ctx* c, uint64_t site);
// The row at site is listed and its check passed: a member in a session gets the host's answer there.
bool answers_host(uint64_t site);
// At arming (main is loaded, every row's word already checked): each row's instruction before it (and its kept callers' `bl`) is
// read once, a warn names each row left off, one summary line.
void verify_sites();
void tick();    // once a frame: the marks of the rows logged this session clear when the session closes
void reset();
}  // namespace answers
// ---- the party answers (pkp_coop_party.cpp the facts, pkp_coop_party_answers.cpp the hooks): what the party has, where the game
// checks one player ----
namespace party {
// The facts (game thread, inside a hook). A creature follows some player of the session, as far as this process knows (its own
// player's followers and every player's invited ones): a town creature whose data id is `data`, or any follower when `data` is
// no data id (the game's condition 0x87a); a town creature with `ability` in one of its two ability slots (condition 0x87c).
// *own: it is one of this process's own player's followers (written only when true is returned).
// *hit (when given; written only when true is returned): the follower that answered, for the log.
struct FollowerHit {
    static constexpr uint8_t kEscort = 0xff;   // list: no party list, the escort record answered (slot its leader's session slot)
    uint16_t actor = 0;      // its actor id (0 for the escort record)
    uint16_t data = 0;       // its data id (0: not a town creature, or not known)
    uint8_t list = kEscort;  // the party list that holds it: a slot's invited list 0..3, or layout::kPartyOwnList
    uint8_t slot = 0xff;     // the escort record: its leader's session slot
    bool resident = false;   // a town creature (0x286de4)
};
bool follows(::Ctx* c, uint32_t data, bool* own, FollowerHit* hit = nullptr);
bool follower_ability(::Ctx* c, uint32_t ability, bool* own, FollowerHit* hit = nullptr);
// Every follower this process knows (its own player's list, then each slot's invited list; a creature in two lists is there twice),
// at most `most`; the count. For the log.
size_t followers_seen(::Ctx* c, FollowerHit* out, size_t most);
// The creature whose component is `comp` (a resident's part + 0x2ca0) is the group's own, on a member: this process is a member in
// the session, outside Cloud Island, and the creature's record has parents. False on the authority and outside a session, where
// the game's own test already is the answer.
bool owns(::Ctx* c, uint64_t comp);
// Where the session players are (pkp_coop_party.cpp, header): each answer is the game's own test made for every session player
// here, this process's own first; *own: the own player met it (written only when true is returned). near_creature and placed_near
// are false while the game's own player-place test refuses (0x117838: no own player, or event slot 0 plays a refusing event).
//   box_holds: the cell is in the box (u16 min x, y, z, max x, y, z; an axis with a negative bound is not tested), as the game
//   tests.
//   anyone_in_box: some session player's cell is in the box (the place test alone: no event slot test).
//   teammate_in_box: another session player's cell is in the box; *cell (written while looking) is the cell that is.
//   near_creature: some session player is within `radius` of the first live creature of data id `data` (0x1106f0, conditions
//   0xc80 / 0xc81).
//   placed_near: a placed thing of the condition's kind lies in the condition's box around some session player (condition 0xb62;
//   cond = the condition's words).
//   in_owner_area: some session player stands in the "kind 5 owner" area (condition 0xa41).
bool box_holds(const int16_t (&box)[6], const int16_t (&cell)[3]);
bool anyone_in_box(const int16_t (&box)[6]);
bool teammate_in_box(const int16_t (&box)[6], int16_t (&cell)[3]);
//   box_witness: another session player's cell is in the box and this process's own player's is not: *index is that player's
//   session slot (its member index).
bool box_witness(const int16_t (&box)[6], uint8_t* index);
bool near_creature(::Ctx* c, uint32_t data, float radius, bool* own);
bool placed_near(::Ctx* c, uint64_t cond, bool* own);
bool in_owner_area(::Ctx* c, bool* own);
// The actor ids of the creatures the session's players invited to follow them (every slot's list), at most `most`; the count.
constexpr size_t kInvitedMost = 20;   // 4 lists of 5
size_t invited(uint16_t* ids, size_t most);
// The actor ids of the creatures the session player of `slot` invited to follow it (its list 0..3), at most `most`; the count.
size_t followers_of(uint8_t slot, uint16_t* ids, size_t most);
// The bags (pkp_coop_party_bags.cpp). The largest count of item `id` any other player of the session holds, as far as this
// process knows (0: none; *node: that player's, written when the count is above 0); and whether one of them holds exactly
// `exactly` of it (*node: that player's).
uint32_t teammates_most(uint32_t id, uint8_t* node);
bool teammate_holds(uint32_t id, uint32_t exactly, uint8_t* node);
// The largest count of items of one category (the game's own category test 0x616630 on each item id) any other player holds
// (*node: that player's, written when the count is above 0).
uint32_t teammates_most_of_category(::Ctx* c, uint32_t category, uint8_t* node);
// The player a record's condition waits on, for the authority's actor (pkp_coop_actor.cpp: the cause "check"): the record's condition
// words hold a leaf of a widened kind (pkp_coop_party_table.inc) that a teammate meets and this process's own player does not. Only the
// kinds whose argument layout is read are derived (0xbb8, the box); a widened kind of another layout is said once per kind (*what is
// the line's text, *kind the leaf's kind) and gives no cause. False: no teammate is the witness.
bool check_of(uint64_t cond, uint8_t* node, uint32_t* kind, std::string* what);
// The message (pkp_coop_link.cpp): the authority's sums of every player's bag. A member joined or left (the authority).
void on_bags_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_member_change(int node, bool joined);
void bags_tick();    // once a frame: the authority follows the bag records and sends the sums when they changed
void bags_send_whole();   // a member pulled (parts::full_send): the authority sends the sums at the next look
bool bags_whole_due();    // that send has not gone out yet
void bags_reset();
// The hook sites (pkp_coop.cpp), one per row of pkp_coop_party_table.inc (site: its main offset). A fact row's entry hook: in a
// session the party's answer is written and the handler does not run (returns 1); a contents trigger about where the players are
// answers for any session player on the authority (a member runs the game's handler, returns 0). An off row's midhook after a `bl`: in a session
// x0 becomes the answer that does not refuse (returns 0). A count row's midhook after the `bl` that counts an item in this
// player's bag: in a session x0 becomes the count the party's answer is made from (returns 0). All return 0 untouched outside a
// session.
// A predicate row's entry hook (x0 = the function's argument, x30 = its caller): on a member the party's answer 1 is returned and
// the function does not run (returns 1), except for the callers the row keeps the game's answer for.
// The near row's entry hook (0x1106f0, w0 the data id, s0 the radius, x30 the caller), for its listed contents callers only: as a
// contents trigger fact (returns 1 when it answered).
int on_fact(::Ctx* c, uint64_t site);
int on_off(::Ctx* c, uint64_t site);
int on_count(::Ctx* c, uint64_t site);
int on_category(::Ctx* c, uint64_t site);   // a count-by-category row's midhook on the `bl`: the category is kept for on_count
int on_pred(::Ctx* c, uint64_t site);
int on_near(::Ctx* c, uint64_t site);
// A leader row's midhook at a compare of a creature's leader with this player: in a session a leader that is any player of the
// session passes (returns 0).
int on_leader(::Ctx* c, uint64_t site);
// A where row's midhook after the `bl` that read this player's cell (0x117838; x0 its answer, the cell on the stack, the box's six
// bounds in registers): on the authority in a session, when the own cell is outside the box and a teammate's is inside, the
// teammate's cell is written over it, so the game's own compare passes; a member keeps the game's own answer (returns 0).
int on_where(::Ctx* c, uint64_t site);
void tick();    // once a frame: the marks of the rows logged this session clear when the session closes
void reset();
// The party identity (pkp_coop_party_self.cpp, rows in pkp_coop_party_self_table.inc). The one answer to "is this world stamp mine"
// in a session: the 16-byte user id (two u64 halves as the game loads them) is a session player's (this process's own, or an entry
// of the session's member table). False outside a session, where the game's own compare with the own id is the answer.
bool is_self(uint64_t lo, uint64_t hi);
// A SELF / SELF_GROUP row's midhook on the compare: when the stamp and the compared id are both session players' ids, the stamp is
// written into the id's registers so the game's compare reads equal (returns 0). The FN row's entry hook (x30 the caller): for a
// Party caller the function answers true when it does for any session player's id (returns 1 when it answered).
int on_self(::Ctx* c, uint64_t site);
int on_self_fn(::Ctx* c, uint64_t site);
void self_tick();    // once a frame: the party ids line when they change; the session's marks clear when it closes
void self_reset();
}  // namespace party
// ---- the creature jobs (pkp_coop_jobs.cpp) ----
namespace jobs {
// Midhook 0x3b39a8 in the item-making tick: on the authority, a job on a creature a member holds is ticked too.
int on_job_tick(::Ctx* c);
void reset();
}  // namespace jobs
// ---- friendship (pkp_coop_friendship.cpp): a member's friendship gains and flags made on the authority; its records shown to all ----
namespace friendship {
// The hook sites (pkp_coop.cpp).
int on_add_points(::Ctx* c);   // entry 0x3a89fc: a member's gain is an intent for the authority
int on_flag_17a(::Ctx* c);     // midhook 0x4ab358: a member's friend record flag +0x17a is an intent for the authority
int on_name_tag(::Ctx* c);     // midhook 0x3b7cd0: a member's name-tag friendship test reads its copy of the host's records
int on_gift_apply(::Ctx* c);   // midhook 0x21c46c: the authority's apply of a member's talk gift makes its friendship
// The authority, a member's gain or flag (intents::Kind FriendGain, FriendFlag; pkp_coop_intents.cpp): valid, and its apply.
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
// The message (pkp_coop_link.cpp).
void on_state_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's friend records
// A member pulled the group's state (its node; parts::full_send): the authority sends it every friend record it has, at once.
void send_whole(int node);
// A member sends what waits; the authority sends the friend records that changed (once a frame).
void tick(::Ctx* c);
void reset();
}  // namespace friendship
// ---- the give log (pkp_coop_gives.cpp) ----
namespace gives {
// The hook sites (pkp_coop.cpp; entry: the hooked function's main offset): the entry of the funnel 0x2e49c0 of an item entering a
// player's bag, and of its three wrappers 0x2e4970, 0x2e4ea4, 0x2e4ed8. In a session each give is one log line (the item, the way in,
// the caller's return address, the actor's cause); nothing is decided here. Returns 0.
int on_give(::Ctx* c, uint64_t entry);
}  // namespace gives
// ---- the ground items (pkp_coop_ground.cpp) ----
namespace ground {
// A member asks the host for every fallen world item its player reaches, through the game's own take 0x93f7c0 (every few frames;
// its state is dropped outside a member's session).
void tick(::Ctx* c, bool in_game);
// The hook sites (pkp_coop.cpp), all entries. 0x93f348, a world item's touch: on a member the walk-over kind (0x80) is off (returns
// 1), the tick asks instead. Log only (return 0): 0x218758 the host's apply of a take request, 0x227b08 a member's answer, 0x947a88
// a world item's update, 0x93e2f0 its fall, 0x7ab170 its create, 0x803698 the crop plant's drop, 0x74f7a0 the drop manager's spawn.
int on_touch(::Ctx* c);
int on_host_apply(::Ctx* c);
int on_answer(::Ctx* c);
int on_state(::Ctx* c);
int on_fall(::Ctx* c);
int on_create(::Ctx* c);
int on_crop_drop(::Ctx* c);
int on_drop_spawn(::Ctx* c);
void reset();
}  // namespace ground
namespace feed {
// The hook site (pkp_coop.cpp): entry 0x136548, the "fed" notice of a field feed (from 0x597820 only). On a member in the session the
// feed is queued for the authority, which makes the creature eat it there; the game's own code runs everywhere (returns 0).
int on_fed(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x1353a0, the contents notifier. The poster is found by its return address (a row of
// pkp_coop_posters.inc; one in no row, or a list that differs from the row's, is a refusal); the authority's object use goes to the
// contents scenes. The game's own code runs everywhere (returns 0).
int on_notice(::Ctx* c);
// The authority, a member's feed (intents::Kind::Fed; pkp_coop_intents.cpp): valid, and its apply (the eat for the authority's
// copy of the character, then the game's own kind-29 notice).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
void reset();
}  // namespace feed
// ---- a gimmick press a story content took instead of the use (pkp_coop_owner.cpp) ----
namespace owner {
// The hook sites (pkp_coop.cpp): midhooks at the `tbz w0` after a use posts its press to the contents (0x765b54) in five gimmick
// classes (site: its main offset). In a session, a press a content took gives the object back as the class's failed event start
// does; returns 0.
int on_use_refused(::Ctx* c, uint64_t site);
// The hook site (pkp_coop.cpp): midhook 0x539b44 in the member's grant reply 0x539620, the `tbz w0` after the grant's data apply
// (vt+0x2f8). In a session, on a member, a grant after which no use runs (the apply failed, or the class runs none from a grant)
// gives the object back; returns 0.
int on_grant_no_use(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x7e67c0, class 0x326dc98's close. On the authority in a session, the host's own use is
// given back (nothing in the class frees it); returns 0.
int on_host_use_end(::Ctx* c);
// The authority: the host's own use of the drop g (class 0x326dc98) is given back when the host owns it; false otherwise.
bool give_back_host_use(::Ctx* c, uint64_t g);
void reset();
// ---- the release a member's queue held too long, the tester log (pkp_coop_owner.cpp) ----
// A member: gives the object (kind, packed cell as the release record and SyncGimmickOwnership carry it) back with the forced Sync.
void give_back_cell(::Ctx* c, uint16_t kind, uint32_t cell);
// The hook sites (pkp_coop.cpp), logging only (each returns 0): entry 0x538f60, the ownership apply; midhook 0x313eb4, the player's
// press; entry 0xa8fba0, the message log's post (the busy line); entry 0x539620, a member's grant reply (a refused take).
int on_owner_apply(::Ctx* c);
int on_press(::Ctx* c);
int on_notice(::Ctx* c);
int on_grant_reply(::Ctx* c);
}  // namespace owner
// ---- a newly met creature moving in (pkp_coop_newcomer.cpp) ----
namespace newcomer {
// The hook site (pkp_coop.cpp): midhook 0x48235c, the talk end step's `bl 0x3b9674` (the befriend). On a member in the session, a
// creature with no parents yet is queued for the authority; the game's own call runs on (returns 0).
int on_befriend(::Ctx* c);
// The authority, a member's new creature (intents::Kind::Newcomer; pkp_coop_intents.cpp): valid, and its apply (the host's own
// befriend for it, once).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
void reset();
}  // namespace newcomer
// ---- the session's doors in the menus (pkp_coop_doors.cpp) ----
namespace doors {
// The hook site (pkp_coop.cpp): entry 0xf282a8, the PC's Link Play screen's state entry. In a session, a state that makes a session call
// is refused (the screen goes back to its first state) and the step does not run (returns 1); otherwise returns 0.
int on_link_menu(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0xfb9ea0, the pause menu's state entry. In a session, the host's "send this member home" and
// the rejection of a member are refused (the menu goes back to its first state; returns 1); otherwise returns 0.
int on_pause_menu(::Ctx* c);
void reset();
}  // namespace doors
// ---- a co-op start past the title (pkp_coop_title.cpp) ----
namespace title {
// The hook site (pkp_coop.cpp): entry 0xa88214, the title's result getter (only caller the save load sequence's state 7). Clears the
// save's unclean-exit mark and, while the title waits for a press, answers it with "continue"; the getter runs on (returns 0).
int on_past_title(::Ctx* c);
void reset();
}  // namespace title
// ---- a member's take-out of its Ordered Items and Gifts (pkp_coop_takeout.cpp) ----
namespace takeout {
// The hook site (pkp_coop.cpp): midhook 0x2eea74 in the shared move 0x2ee774, the `and w3, w0, #1` after its IsVisitor call that picks
// the store the moved item is removed from. Called by the take-out screen for kinds 0x14 / 0x1a, a visitor's answer becomes 0 (the
// own store, the one listed); a written save is owed for the take (savenow); returns 0.
int on_remove_store(::Ctx* c);
}  // namespace takeout
// ---- save now and confirm the save was written (pkp_coop_savenow.cpp) ----
namespace savenow {
// A change of this process's save state wants a written save (a take-out, a deposit, a placed rebuilding kit); returns the change's
// number (the journal's "the game save holds change N").
uint32_t owe();
// Asks the game's autosave to save until a save that started after the last owed change has written (once a frame).
void tick(::Ctx* c);
void reset();
}  // namespace savenow
// ---- a member's deposit into the story's materials drop (pkp_coop_deposit.cpp) ----
namespace deposit {
// pkp_coop_owner.cpp, at a member's grant of the drop (class 0x326dc98, x23 = g, owned here): true when this module runs the use
// (at the next frame); false: the grant is given back as before (no session, or an ask of this member's is still waiting).
bool take_grant(::Ctx* c, uint64_t g);
// pkp_coop_owner.cpp, the authority: the host's own use of the drop g went on past its press. Watched: an open that finds no container
// record (0x7e6680 leaves +0x4c clear) never reaches the close 0x7e67c0, whose hook is the only give-back of the host's use, so the
// drop stayed the host's for the session (every member's press: "Someone else is using this right now."). Given back then.
void on_host_use(::Ctx* c, uint64_t g);
// The hook sites (pkp_coop.cpp). Entry 0x5b1c84, the container slice: on a member, a type 0x11 slice asked with the visitor's temp
// list resolves to the own store. Midhook 0x7e693c in the drop's close, the `tbz w0` after the screen's confirm flag: a member's
// confirm does not go on (x0 = 0) and is asked of the authority. Each returns 0.
int on_store(::Ctx* c);
int on_confirm(::Ctx* c);
// The messages (pkp_coop_link.cpp): the authority takes a member's ask; a member takes the authority's stage and answers.
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_state_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// A member runs its granted use, sends its ask and plays a paid stage's scenes; the authority answers the asks and sends its drop's
// stage (once a frame).
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace deposit
// ---- a member's building kit start, applied on the authority (pkp_coop_buildstart.cpp) ----
namespace buildstart {
// The hook sites (pkp_coop.cpp; site: its main offset): entry 0x8603dc (the kit's apply of request kind 0x1a), entry 0x86bc20 (its
// requirement check: passed over for a member's start, returns 1), midhooks 0x86322c (the commit), 0x2227b0 (the apply's end), and in
// 0x221d00 0x222778, 0x221d84, 0x22292c, 0x2229a8 (the gates, journalled). Every other site returns 0.
int on_site(::Ctx* c, uint64_t site);
// A member: the authority refused this player's build (BuildRefused): the player's line, when the requester's index is this player's.
void on_refused_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// pkp_coop_linkqueue.cpp, a member: its kit start's request (0x85b430's send at 0x85b7e4; obj its x19, rec the record) is going out
// (now or kept): kept so a refusal can undo the member's own copy.
void on_kit_start_sent(::Ctx* c, uint64_t obj, uint64_t rec);
void reset();
}  // namespace buildstart
// ---- a member's building completion, the host's notice on the authority (pkp_coop_builddone.cpp) ----
namespace builddone {
// The hook site (pkp_coop.cpp): midhook 0x86322c, 0x862ee0's commit (SetBuildState; x0 obj, w1 state, w2 sender), before
// buildstart's. On the authority in a session a member's commit is journalled and a completion (state 0xc) queued. Returns 0.
int on_commit(::Ctx* c);
// The hook site (pkp_coop.cpp): midhook 0x85eae0 in the kit use 0x85e600 (x19 the building, w0 the press posting's answer), before
// owner::on_use_refused. In a session, logs only: the build state, the worker and what the use does next (BUILD-KIT-1205-RE.md).
void on_kit_use(::Ctx* c);
// Posts the queued completions' notices at a safe moment (once a frame, the authority).
void tick(::Ctx* c, bool in_game);
// The building (1..0x7f) was completed in this save (its history bit, unlocks::building_built) and does not stand unfinished (build
// state 7..0xb) in this world, found as the game's condition 0xb81 finds it: the reconcile's fact for a record that waits for the
// "building completed" notice.
bool completed(::Ctx* c, uint8_t building);
struct Confirmed {
    bool called = false;   // the completer ran
    int before = -1, after = -1, type = -1;   // the build state before / right after, the building type (-1: not read)
    std::string why;       // not called: the reason
};
// The authority's confirm of the build at record slot (state 9 -> 0xc, the game's completer 0x863d48(obj); by names the caller in
// the log): the backstop's call, kept for any caller. Not called with no placed building, a state other than 9, a trip window, a
// closed notice gate (intents::post_block) or a visitor process. The next frames' readback is lined by the tick.
Confirmed confirm_build(::Ctx* c, uint32_t slot, const char* by);
void on_session_change();   // this process joined or left: the queue dropped
void reset();
}  // namespace builddone
// ---- old saves' stuck story states, repaired on the authority (pkp_coop_repairs.cpp) ----
namespace repairs {
// The authority's loader state 0xc (group::on_stage_data, after the record went into the save): the byte repairs. What it writes
// in a group record field the record's next look takes.
void on_stage_data();
// Once per area entry, at the first safe moment a while after the stage start: the repairs that need the world (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the next settled area runs the repairs again
void reset();
}  // namespace repairs
// ---- the keeper characters' containers in one world store, not per member index (pkp_coop_containers.cpp) ----
namespace containers {
// The pick 0x2876a4 at 0x287940 (midhook), in a session: a member's container becomes the world store; logged per kind; returns 0.
int on_pick(::Ctx* c);
// The authority's stage play start (before the load's member flush 0x5c37c0) and pre-save (before 0x5afd20): the member index table.
void on_play_start(::Ctx* c);
void on_presave();
// The authority, from the save repairs' area-entry pass: a member's leftover container items into the world slice (logged per item).
void repair(::Ctx* c, uint64_t root);
// Log lines only: the world slices, the visitor list, the member containers and the member index table, on change (once a frame).
void tick(::Ctx* c, bool in_game);
void on_session_change(bool joined);
void reset();
}  // namespace containers
// ---- records that wait on a state that is already true, on the authority (pkp_coop_reconcile.cpp) ----
namespace reconcile {
// Once per area entry, kAfter seconds after it settled, at a safe moment: a spent record's scene that never played is asked for with
// contents::ask_scene (one at a time, once per area entry), a notice a listed record waits for that already happened is posted again, a
// walk a waiting record needs is issued again. Every detection and repair is one journal line "stuck record" (once a frame, the
// acting authority).
void tick(::Ctx* c, bool in_game);
void on_session_change();   // this process joined or left: the queue and the asked scenes are forgotten
void reset();
}  // namespace reconcile
// ---- a story follow on a member (pkp_coop_follow.cpp) ----
namespace follow {
// The hook site (pkp_coop.cpp): entry 0x2a1ed4, the contents' "follow this player" attach (command 0xdac mode 3, through 0x117b18).
// In a session it does not run (returns 1): on the authority the creature becomes an escort of its own player, on a member the ask
// is sent to the authority. 0 outside a session.
int on_story_follow(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x659588, the leave every follower's leave ends in (x3 = &the creature's actor id). In a
// session a creature in the escort record leaves only as pkp_coop_follow_leave.cpp says (the story's release, its leader's word
// when no live story step owns it, the teardown, our own); else it does not (returns 1). Every other creature's leave runs.
int on_leave(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x659bf8, the story's own leave (x2 = &the creature's actor id). In a session, for an escort:
// on the authority it is released; on the member that leads it the release is sent to the authority. Returns 0.
int on_story_leave(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x2a1f44, the scripted release (x0 = &the creature's actor id), which reaches 0x659bf8 only
// for a creature with a leader. In a session an escort that follows nobody here is released as on_story_leave does. Returns 0.
int on_story_release(::Ctx* c);
// The hook site (pkp_coop.cpp): entry 0x5519bc, the host's RequestPartyNPC handler. On the authority in the session a member's leave
// of a creature another player leads is refused as handled (x0 = 0, returns 1); 0 elsewhere (the game's handler runs).
int on_party_request(::Ctx* c);
// The messages (pkp_coop_link.cpp): a member's story follow (the creature becomes the asker's escort), the leading member's
// release, and on a member the authority's escort record.
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_release_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_record_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
// A member joined or left (the authority): the record is sent again; a leader that left hands its escorts to the authority's player.
void on_member_change(int node, bool joined);
// The authority: the escorts whose leader is node (a leaver's count, pkp_coop_join.cpp).
size_t led_by(int node);
// The authority, when the group's agreed move to another area is made (pkp_coop_travel.cpp): every player's invited followers
// leave their leaders through the game's own leave; an escort stays in the record. Nothing on a member or outside a session.
void release_for_move(::Ctx* c);
// The invited follower (guest &u16 actor id at npc, in slot's list) is taken as the authority's party tick takes a yes from the
// creature: the leader id is written and the slot's list is raised to the members. False when the invite did not turn its follow on.
bool accept(::Ctx* c, uint64_t npc, uint16_t leader, uint8_t slot);
// The actor id of the session player of `slot` here (0: none); the creature of data id `data` is in the escort record.
uint16_t player_actor(uint8_t slot);
bool is_escort(uint16_t data);
// The creature of data id `data` (any data id outside 1..0x3ff: any creature) is an escort in the record here (on a member the
// authority's copy); *slot its leader's session slot.
bool escort_leader(uint16_t data, uint8_t* slot);
// The escorts' owners between sessions, for the group-state file (pkp_coop_follow_owner.cpp; layout there). Every process keeps
// the table it read, also outside a session, so a save point alone writes it back.
bool owners_image(std::vector<uint8_t>* out);
// A member sends its asks and releases and marks the escorts of the record it received; the authority finds the saved record's
// creatures, attaches the escorts that do not follow their leader and sends the record (once a frame, after the channel's
// handlers).
void tick(::Ctx* c, bool in_game);
void reset();
// The escort record in the save (pkp_coop_escort_marks.cpp): the game's own story mark of a character, named by the creature's
// save index (the u32 of its party block; 0 and anything out of range name no row).
namespace marks {
// The mark in this player's own save.
bool marked(uint32_t index);
// Sets or clears the mark: in this player's own save, or with `visiting` in the copy of the host's rows a visiting game reads.
// False when there is no such row to write.
bool put(uint32_t index, bool on, bool visiting);
}  // namespace marks
}  // namespace follow
// ---- the followers who can come cross areas with the group (pkp_coop_carry.cpp) ----
namespace carry {
// The authority, right before the group's move releases its followers (follow::release_for_move): the record is taken now.
void before_move(::Ctx* c);
// The authority records every slot's invited followers who can come while the group walks in an area, and attaches them to their
// leaders once the group walks in the next one (once a frame, after the follow module's tick). Nothing on a member.
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace carry
// ---- the follow offer census (pkp_coop_offer.cpp): log lines only ----
namespace offer {
// Every process in a session: the global terms of talk condition 0x4e (the offer to come along), logged when one changes and at
// every talk start.
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace offer
// ---- the group record (pkp_coop_group.cpp): the authority's shared save fields, with sequence numbers, in every process's save ----
namespace group {
// The record's fields (wire::Type::GroupState and the group-state file carry them by this id).
enum class Domain : uint8_t {
    TownFlags = 1,      // m_charaTownFlag, R+0x4a27cc
    TownTargets = 2,    // m_targetStageForEnableMoveStage, R+0x4a32e0
    StageFlags = 3,     // m_storyStageUniqueFlag, R+0x4a26cc + stage * 8
    MissionUi = 4,      // m_storyQuestUIState, R+0x4a4100 + row
    TrainerLevel = 5,   // m_trainerLevel, R+0x4a4400
    StoryFlags = 6,     // m_storyCtrlFlag, R+0x4a26c8 (flags 1..20)
    Abilities = 7,      // the ability bits, R+0x4a26a8 (ids 1..0xf9)
    StoryLines = 8,     // m_story[1..0xfe], R+0x4a4410 + b * 0x10, each entry's +8..+0xd
    SaveFlag = 9,       // R+0xa0 bit 0 (story-line step action 9)
    AreaLevels = 10,    // m_developmentLevel, R+0x741494 + stage (a visitor's mirror R+0x1718490)
    StoryStage = 11,    // m_storyStageState, R+0x4a2bcc + stage * 8 bit 0, and byte 0x10 bit 1 (quest effect 0x22)
    HomeAreas = 12,     // m_stageHistoryVer2 +1 bit 2, R+0x6d7775 + stage * 0x34, stages 1..31 but Cloud Island (a home registered)
};
constexpr size_t kDomainCount = 12;
// A field's part hears what a member's readers' copy held before and after the record wrote it (n bytes; live: a write at the
// member's own tick, not an area load's), for the fix-ups a byte write does not make.
using Applied = void (*)(const uint8_t* before, const uint8_t* after, size_t n, bool live);
// The area load's sites (pkp_coop.cpp). The trip filing 0xbcde0 (after the entry part): the authority takes its last changes into
// the record. Loader state 0xc 0xb2874 (after the CMNDAT read, before the stage start 0xb2920): the authority applies the record
// into its save (its first one seeds the record), so the stage start's writes and the held messages land on top. The stage play
// start 0xb4240 (after the entry part replayed the held messages): a member applies the authority's copy into its save.
void on_trip_filed();
void on_stage_data();
void on_area_entry();
// The authority looks for changes and sends them; a member writes the record wherever its save differs (once a frame, a held tick).
void tick(bool in_game);
void on_state_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's fields
// A member: the record has field d (the authority's copy arrived), its byte `at` (0 without one), and n bytes from `at` (false
// without one).
bool have(Domain d);
uint8_t byte(Domain d, size_t at);
bool bytes(Domain d, size_t at, uint8_t* out, size_t n);
// A member: its bits `mask` of byte `at` of field d (a write it asked the authority for) are kept at `value` over the record, also
// after a load, until the record has them or a time limit passes; hold_bytes() keeps n whole bytes at `values` likewise, let_go()
// ends the hold of n bytes; held() says whether bits still are held.
void hold(Domain d, size_t at, uint8_t mask, uint8_t value);
void hold_bytes(Domain d, size_t at, const uint8_t* values, size_t n);
void let_go(Domain d, size_t at, size_t n);
bool held(Domain d, size_t at, uint8_t mask);
// A member (the digest's pull): field d's copy goes over its save at the next safe moment (its live fields at the next tick), its
// holds let go and with no rise rule (the authority is the truth); one line says what was written. False without a copy of d.
bool pull_field(Domain d, const char* why);
// The authority: the whole record's image for the group-state file (false: no record yet).
bool image(std::vector<uint8_t>* out);
// This process joined or left a session (pkp_coop_link.cpp on_member): a member's copy is dropped; the authority keeps its record.
void on_session_change(bool joined, bool authority);
void send_whole();   // a member pulled (parts::full_send): the whole record goes at the next look
bool whole_due();    // that whole send has not gone out yet
void reset();
}  // namespace group
// ---- the group-state file (pkp_coop_groupfile.cpp): <save dir>/group.bin, the group record and the escort owners between sessions ----
namespace groupfile {
// The file's record image (group::image's layout); false: none, or not one of this build (logged).
bool read(std::vector<uint8_t>* image);
// The file's escort owners image (follow::owners_image's layout); false as read().
bool escorts(std::vector<uint8_t>* image);
// The authority, at a save point (pkp_coop_savecopy.cpp, before the copy is read): the record now, written whole. False: no record
// yet, or the write failed (logged).
bool write();
}  // namespace groupfile

// ---- the one shared save (pkp_coop_savecopy.cpp) ----
namespace savecopy {
// At the feature's install, before the game opens its save: a received copy left half moved is completed; this PC's copy is read.
void install();
// The messages (pkp_coop_link.cpp).
void on_have_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);    // the authority: a member's copy
void on_offer_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's copy, announced
void on_chunk_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: a part of one of its files
// A member event (pkp_coop_link.cpp on_member): self, this process joined or left a session.
void on_member(int node, bool joined, bool self);
// The authority finds its save points and sends copies; a member says hello and takes a received copy (once a frame).
void tick(::Ctx* c);
void reset();
}  // namespace savecopy
// ---- a record the authority runs for a member: its warp or push is made on that member (pkp_coop_warp.cpp) ----
namespace warp {
// The hook sites (pkp_coop.cpp), entries 0x12af00 (warp to a cell), 0x12b108 (warp to a stage point), 0x12dbb8 (push), site = the
// entry's main offset: on the authority, while a record runs for a member, the action is sent to that member and not made here
// (returns 1); everything else returns 0.
int on_action(::Ctx* c, uint64_t site);
// The message (pkp_coop_link.cpp): the member makes the action, in the stage it names only.
void on_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
}  // namespace warp
// ---- a creature's talk record flag a member's talk arms (pkp_coop_talkrec.cpp) ----
namespace talkrec {
// The hook site (pkp_coop.cpp): midhook 0x4ae7e8 in script callback slot 195 0x4ae68c, the `bl 0x77ecb0` after its store of the talk
// record's +0x10 outside Cloud Island. On a member in the session the set is queued for the authority; returns 0.
int on_armed(::Ctx* c);
// The authority, a member's set (intents::Kind::TalkArmed; pkp_coop_intents.cpp): valid, and its apply (the flag in its own record).
bool valid_intent(const intents::Intent& it);
intents::Result apply_intent(::Ctx* c, const intents::Intent& it, bool again);
}  // namespace talkrec
// ---- co-op stage mode (pkp_coop_stage.cpp): in a session every process uses Cloud Island's record set for the families of
// pkp_coop_stage_table.inc, as Cloud Island does for host and visitor alike ----
namespace stage {
// One per PKP_STAGE_FAMILY of the table, in its order (pkp_coop_stage.cpp checks).
enum class Family : uint8_t { Talk, Count };
// The hook sites (pkp_coop.cpp), each returns 0 (the game's code runs on). A row (midhook after a `bl 0x77ecb0`, site its main
// offset): while the family's mode is on, x0 = 1 (Cloud Island); a reset row also clears that record's fields in the Cloud set.
int on_answer(::Ctx* c, uint64_t site);
// Entry 0x5aa8b8 (the pre-save fixups; game thread or the TaskMgr thread) and entry 0x241324 (the save request), site the entry's
// main offset: the authority copies the group's fields Cloud -> own, so the CMNDAT it writes holds them.
int on_save_point(::Ctx* c, uint64_t site);
// Entry 0x5a8748 (a stage data load posted): the group's fields are set aside before a visited area's STGDAT replaces the Cloud
// set. Entry 0x5af540 (the post-STGDAT-load fix-up): they are written back.
int on_load_job(::Ctx* c);
int on_load_fixup(::Ctx* c);
// Midhook 0x24319c (the loader's arrival step, w1 = the event for the online area move: 0x1084, or 0x1085 = the Spectator Mode line):
// in a session w1 = 0 so 0x2400e0 starts no event (every member acts as player 1; co-op has no Spectator Mode). Returns 0.
int on_arrival_event(::Ctx* c);
// A member event (pkp_coop_link.cpp on_member): self, this process joined or left the session's channel.
void on_member(int node, bool joined, bool self);
// The messages (pkp_coop_link.cpp).
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);     // the authority: a member asks for a family's fields
void on_table_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the authority's fields of a family
// Seeds and ends each family's mode, asks for the authority's fields, logs the answer counts (once a frame).
void tick(bool in_game);
void reset();
// At arming (main is loaded, every row's word already checked): each row's `bl 0x77ecb0` is read once, a warn names each row left off.
void verify_sites();
// The family's mode is on here: in the session, this process's Cloud set seeded, no area load in flight. Any thread.
bool on(Family f);
// Save root + : the record set the authority's game uses for the family (Cloud while its mode is on, else its own set).
uint64_t authority_set(Family f);
}  // namespace stage
// ---- the Star Piece swap in a member's talk (pkp_coop_talk.cpp) ----
namespace talk {
// The hook site (pkp_coop.cpp): midhook 0x4a1adc in script callback slot 119 0x4a17fc. A member's parent term is the group's record of
// the creature (its copy of the host's has parents), as for the host; returns 0.
int on_swap_parent(::Ctx* c);
}  // namespace talk
// ---- a player's leave and drop, a lost session (pkp_coop_drop.cpp) ----
namespace drop {
// The channel's member events (pkp_coop_link.cpp): the authority tells a member's drop from its leave (logged; nobody waits).
void on_member(int node, bool joined, bool self);
// The messages (pkp_coop_link.cpp).
void on_leaving_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // the authority: a member's own leave is filed
void on_closing_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: the host closes the session
void on_revoke_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);    // a member: ... no longer (its trip never started)
// A member whose session ended and whose game is about to close: the session part starts no search then.
bool closing();
// The session part's search finished (found: there is a session to join). A member that lost its session and finds none closes.
void on_search(bool found);
// The hook sites (pkp_coop.cpp): the entries of the trip filers (site: its main offset). A member's filed leave and the host's
// close are announced (returns 0); the kick's filing on a member is refused (returns 1).
int on_trip_file(::Ctx* c, uint64_t site);
// Entry 0x547278, the online error display: error 3103 held back in a co-op session and its rejoin window (returns 1), anything else shown.
int on_error(::Ctx* c);
// A filed leave's or close's take-back, the leave claim's beat, the rejoin window and a member's close (once a frame, after the
// channel's handlers).
void tick(::Ctx* c, bool in_game);
void reset();
}  // namespace drop

namespace quality {
// Entry 0x231890, the simulation step (pkp_coop.cpp): hides the game's "connection is unstable" levels 1, 2 and 3 and logs a change of
// its link-quality level (never handled: returns 0).
int on_sim_step(::Ctx* c);
void reset();
}  // namespace quality

namespace cutoff {
// Entry 0x5373b8 (NM x0, reason x1), the funnel every one of the game's self-disconnects passes (pkp_coop.cpp). In a session of the
// channel a reason that judges the link (0, 1, 2, 6) is held (returns 1: nothing is armed) and logged; the other reasons, and every
// reason outside a session, run (returns 0). Any thread the game's code runs on.
int on_self_disconnect(::Ctx* c);
// The game thread, once a frame (the registry): an episode's end, and the health line.
void tick(::Ctx* c, bool in_game);
// This process joined or left a session's channel: the counts and episodes start over.
void on_session_change(bool joined, bool authority);
void reset();
}  // namespace cutoff

}  // namespace nxrt::games::pkp::coop

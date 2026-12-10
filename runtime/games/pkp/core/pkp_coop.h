// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, seamless co-op (pkp_coop.cpp; [pkp] coop, coop_role, coop_group, coop_member): a launch the launcher starts as one
// member of a co-op group. The players share one story and one save; the process that opened the session (the authority) holds the save
// files, runs the world effects, grants the talk locks and relays the story state.
//
// The switch is set by the launcher in the environment of one launch (NXRT_PKP_COOP=1, NXRT_PKP_COOP_ROLE=host|visit,
// NXRT_PKP_COOP_GROUP=<id>, NXRT_PKP_COOP_MEMBER=<32 hex digits>); it has no row in the game's Settings, since it cannot change while the
// game runs. Without it the module registers no hook at all: every other launch keeps exactly the game's code paths.
#pragma once
#include <cstdint>
#include <string>

#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

enum class CoopRole : uint8_t { Host, Visit };

// One launch's co-op facts, as the launcher gave them.
struct CoopLaunch {
    CoopRole role = CoopRole::Host;
    std::string group;
    std::string member;   // 32 hex digits, lowercase
};

// The co-op rules this build plays a session by, as an entry of the session's mods fingerprint (services ldnapi::set_coop_mods,
// pkp_linkplay.cpp): a co-op launch adds it, so the session's own join check (the co-op module compares the fingerprint on every scan,
// WELCOME and join) refuses a player whose build plays by other rules, and the launcher says so (coop_diag.rs). Raised whenever two
// builds would play one session by different rules; the message layouts have wire::kVersion, but a mismatch there joins and only
// drops messages. 2: the authority alone moves the quests on and a member asks it (pkp_coop_quests.cpp, QuestFlagAsk); a build
// before it sends no entry. 3: every member's bag is kept as a record of ours and written into the bag the game selects
// (pkp_coop_bags.cpp, BagRecord / BagRestore); a build where the game's own join hand-back still owns a member's bag would undo
// that, and an authority without the records would never answer a member's. 5: a member reads the area-open gate through the host's
// branch (pkp_coop_role_table.inc 0x630fcc), from the bytes the authority's open-areas record sends (pkp_coop_records.cpp record 9);
// under an authority that sends no such record every area would read closed. 6: a creature following any player answers the
// story's "is it following" checks on every process, and an area gate's press releases no follower (pkp_coop_party_table.inc); a build
// without it answers those checks for its own player alone, so the two would set a creature's story talk against each other and its
// player's gate press would still release the followers. 7: a member's event of kind 2 or 14 says whether a record of its own took
// the notice (pkp_coop_feed.cpp kTakenFlag, a bit of the event's argument); an authority without it reads the bit as part of the
// argument and drops the event, so the story's records waiting on a member's scene end or press would not run for the group.
// 8: a story or quest check of "has this item" counts any one player's bag (pkp_coop_party_table.inc count rows, from the
// authority's PartyBags); a build without it answers for its own bag alone, so the two would run a story record on one process
// and not on the other.
// 9: a story follower is an escort of the player who asked, kept in the authority's record and at the follower's leave
// (pkp_coop_follow.cpp), and marked as the story's follower in the rows every player's game reads (pkp_coop_escort_marks.cpp); a
// build without it would attach the story's follower to its own player, release an escort at any leave and not mark it.
// 10: a creature's request that only asks to have two items counts any one player's bag for each (pkp_coop_party_table.inc,
// request type 0xd); a build without it answers for its own bag alone, so the request would be ready on one process and not on
// another.
// 11: a member has the town's creatures as its own and a creature following any player can be offered a house by every player
// (pkp_coop_party_table.inc, the predicate and leader rows), and the story flags are the group's (pkp_coop_story_flags.cpp); a
// build without them would offer the talks of somebody else's creature, and neither send its flag sets to the authority nor take
// the authority's flags, so its records would go another way than the group's.
// 12: co-op stage mode (pkp_coop_stage.cpp): every process uses Cloud Island's record set for the talk record's talk fields, the
// authority's seeded from its own records and a member's from the authority's StageTable; a build without it reads and writes those
// fields in its own records (a member: its copy of the host's), so the two would keep a creature's walk-up timer and event-talk flag
// in different records, and its authority would never answer a member's StageAsk.
// 13: the area entry (pkp_coop_entry.cpp): nothing is applied while a process's area loads (its trip window), and a member pulls
// the group's state from the authority after each of its own area entries (EntryPull / EntryDone, wire version 4) instead of the
// authority pushing it at the member's join; a build without it would neither ask nor answer, so a member would never get the
// group's state.
// 14: audit and repair (pkp_coop_digest.cpp, pkp_coop_fields.cpp; wire version 5): a member and the authority repair each other's
// union domains (dex, habitats, recipes, unlocks, played scenes, tips; a member takes the host's visited areas) from the digests'
// compares, the StateReport carries every difference, and the authority audits the shared save fields (FieldDigest); a build
// without it would neither repair nor read the new StateReport, so the two would keep different knowledge for good.
// 15: durable intents (pkp_coop_intents.cpp; wire version 6): a member's talks, scene ends, presses, feeds, first talks, quest asks
// and request outcomes travel as one acknowledged queue (Intent / IntentAck) that waits for its area and is retired only by its
// rules, instead of the four relays that dropped on a stage change or a timer; a build without it would send and read the old
// relays, so the authority would never make a member's actions happen.
// 16: the trainer level is the authority's on every member (story record 10, pkp_coop_records.cpp; wire version 7), and a gate a
// content refused is asked of the group after its scene (pkp_coop_travel.cpp); a build without them would keep its own level, so
// the same gate would answer each player differently again.
// 17: the group record (pkp_coop_group.cpp; wire version 8): the town flags and targets, the stage flags, the mission UI
// rows, the trainer level and the story flags are the authority's record, kept outside save memory with sequence numbers, applied
// on every process at each area load and carried in the group-state file with the save copy; a build without it would neither
// send nor read GroupState, so a member would keep its own copies of them.
// 18: a member's discovery scene plays on the member, not on the authority's slot 0, and every receiver checks its own placed index (pkp_coop_discovery.cpp; wire version 9); intents post on the scheduler's own gate (pkp_coop_intents.cpp).
// 19: where-a-player-is triggers (box, owner area, placed near, near a creature, quest condition 5) answer for every player on the
// authority and a member defers to it when a teammate is present (pkp_coop_party_answers.cpp); a build without it would run
// such a record on its own and the other build would run it again.
// 20: the group record's fields 7..10 (wire version 10): the abilities, the story lines, the story's save flag and the area levels
// are the authority's too, a member's talk writes of abilities and its own line steps are asked of the authority (AbilitySet,
// StoryLines); a build without them would keep the old union of abilities and lines, so a step one player's process took back
// would come back from another.
// 21: a content scene a member's talk caused plays on that member (pkp_coop_scenes_route.cpp; wire version 11); a build without it would play it on the host's screen as before.
// 22: a polled scene whose start aborts on a member is asked of the authority once and started there with a bounded retry (pkp_coop_scenes_polled.cpp; wire version 12); a build without it would retry it on the member for ten minutes.
// 23: a member steps no quest and runs no content record (pkp_coop_memberhold.cpp, pkp_coop_story_steps.cpp; wire version 13); a
// build without it would run the same records a second time and step quests its save still flags.
// 24: ScenePolled is gone with the polled-scenes part (no member runs a content record since 23); the story's lost-scene rows ask with a bounded retry and give a scene up until its condition stops holding (pkp_coop_contents.cpp; wire version 14).
// 26: the talk lock's holders are claims (pkp_coop_lease.h) the holder beats (ClaimBeat; wire version 16): the authority frees a
// character whose holder went silent in 6 s; a build without it would not beat and lose every talk lock it holds 6 s after the grant.
// 27: a polled record that reads a request the authority closed for a member's hand-in runs for that member, so its scene plays
// on that member (pkp_coop_actor_ledger.cpp since; the reward's follow-up, such as the scene that teaches an ability), a request outcome is
// retired once its close ran (its world part waits for the creature on the authority), request 137 is a story request, and the
// IntentAck carries its reason (wire version 17); a build without it would play such a scene on the host's screen.
// 28: an area change is the group's own vote over the co-op channel (pkp_coop_vote.cpp; wire version 18), not the game's area poll; a
// build without it would open the game's poll, which this one no longer answers.
// 29: what the authority runs has one cause (pkp_coop_actor.h: scope, chain, credit), scene routes are lease claims the member
// beats (wire version 19); a build without it would not beat its routes and lose each one 6 s after it starts. 28 is the travel vote.
// 30: a friendship gain carries the once-gate bytes it set as a mask (FriendAsk, wire version 20); a build without it would send an
// offset the authority reads as a mask and count a gain twice or not at all.
// 31: a filed leave or close is a claim that ends unless beaten, and is taken back with DropRevoke (wire version 21); a build
// without it would never beat its leave and be counted as dropped 14 s after filing it. 30 is the friendship mask.
// 32: an escort has an owner (content, quest) and is a claim its quest state keeps (wire version 22); a build without it would
// send follow asks without the content and release escorts the authority still holds. 30, 31: other slices.
// 33: event setup and talk ends answer from our talk and scene claims, not the game's character ownership (wire version 23); a
// build without it would leave members' characters owned by the host and drop their talk outcomes. 30-32: other slices.
// 34: a member is told when the authority refuses its build, and each process sends its Link Play health report (wire version 24).
// 35: a member's friendship gains and talk records go through the intents queue and every ask has an end (wire version 25). 34: the health report.
// 36: members join and leave at any time: no launch-roster gate, a member's drop holds no one, each join is one logged sequence (wire version 26). 35: intents.
// 37: a record the authority runs for a member warps that member, and a kit is placed at its buyer (wire version 27). 36: drop-in.
// 38: the role answers are one table generated from the role census (a member answers several "am I the host" checks
// differently), and the host's area move by index is never held for a vote. 37: member warps.
// 39: a member's notices are one generic kind the authority replays through the game's own poster (wire version 28). 38: role table.
// 40: members run their own story records under a claim the authority grants, and scene routing is gone (wire version 29). 39: generic notice.
// 43: a member keeps its own waiting tip and its records' hint-group bits, which reach the authority (StoryRecordBits, wire version 32);
// a build without it would write the authority's tip id and hint bits back over a member's own. 42: a member's story talk.
// 44: what a member's own record orders a character to do (walk, place, pose, join) is made on the authority (Intent words, kind 12,
// wire version 33); a build without it would leave a creature that leads a member standing still. 43: story record bits.
// 45: the photo album (SCSHDAT, the 3D printer's references) is each player's own, not part of the group's save copy (wire version
// 34); a build without it would offer its album in a copy this one refuses, or move a member's album aside. 44: story orders.
// 46: a member's record claim ends on its end report or its leave, not on a 6 s silence; the authority ends its copy through the
// game's own resume at the record's end and takes a left member's run over at its beaten pc (wire version 35); a build without it
// would give claims up after 6 s and run the authority's copy from its start. 45: photo album.
// 47: the group record's field 11, the stage states (m_storyStageState, wire version 36); a build without it cannot read a
// GroupState that carries it and would take none of the record. 46: record claim ends.
// 49: the group record's field 12, the home areas (m_stageHistoryVer2 bit 2, wire version 38); a build without it cannot read a
// GroupState that carries it and would take none of the record. 48: world epoch.
// The rules also carry a hash of the hook sites the lift was made from (PKP_SITES_HASH, runtime/games/pkp/CMakeLists.txt), so a build
// lifted from other sites is refused at the join. (The launcher's rules-number guess then names a mismatch as other mods, not other
// build.)
// The launcher knows the "Recompia co-op rules" prefix.
#ifndef PKP_SITES_HASH
#define PKP_SITES_HASH "unknown"
#endif
inline constexpr const char* kCoopRules = "Recompia co-op rules 49 sites " PKP_SITES_HASH;

// Pure: the launch's co-op facts from the settings' text. False when a value is missing or malformed, with the reason in *why.
bool coop_launch_parse(const std::string& role, const std::string& group, const std::string& member, CoopLaunch* out, const char** why);

// A feature of the registry (pkp_game.cpp): its install returns at once unless [pkp] coop is on and the launch's facts parse; then it
// registers every co-op hook site (main is not loaded yet). Its frame callback's first call checks the sites (pkp_site_check.h) and arms
// the hooks, or removes them all when one is not as expected; logs once either way.
extern const Feature kCoopFeature;

}  // namespace nxrt::games::pkp

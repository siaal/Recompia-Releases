// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer, seamless co-op (pkp_coop.cpp; [pkp] coop, coop_role, coop_group, coop_member, coop_members): a launch the launcher starts as one
// member of a co-op group. The players share one story and one save; the process that opened the session (the authority) holds the save
// files, runs the world effects, grants the talk locks and relays the story state.
//
// The switch is set by the launcher in the environment of one launch (NXRT_PKP_COOP=1, NXRT_PKP_COOP_ROLE=host|visit,
// NXRT_PKP_COOP_GROUP=<id>, NXRT_PKP_COOP_MEMBER=<32 hex digits>, NXRT_PKP_COOP_MEMBERS=<n>); it has no row in the game's Settings, since it cannot change while the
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
    int members = 0;      // how many members the group has (coop_members); 0 or 1: the session does not wait for anyone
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
// The launcher knows the "Recompia co-op rules" prefix.
inline constexpr const char* kCoopRules = "Recompia co-op rules 24";

// Pure: the launch's co-op facts from the settings' text. False when a value is missing or malformed, with the reason in *why.
bool coop_launch_parse(const std::string& role, const std::string& group, const std::string& member, CoopLaunch* out, const char** why);

// A feature of the registry (pkp_game.cpp): its install returns at once unless [pkp] coop is on and the launch's facts parse; then it
// registers every co-op hook site (main is not loaded yet). Its frame callback's first call checks the sites (pkp_site_check.h) and arms
// the hooks, or removes them all when one is not as expected; logs once either way.
extern const Feature kCoopFeature;

}  // namespace nxrt::games::pkp

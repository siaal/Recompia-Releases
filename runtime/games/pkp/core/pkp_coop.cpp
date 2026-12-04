// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's hooks into the 2.0.1 main (pkp_coop.h).
//
// Every site the co-op phases need is registered here, in coop mode only, so the game libraries are lifted once with all of them
// (recomp/games/pkp/main.sites). Each hook hands its site to the part of co-op that owns it (pkp_coop_internal.h); the comment of each
// site says what that part does there. The sites marked "reserved" have no part yet and pass through (returns 0: the game's own code
// runs). The sites are checked once main is loaded (pkp_site_check.h): one that is
// not the expected instruction, or a midhook site the lifted libraries lack, removes every co-op hook.
#include "core/pkp_coop.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_join.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_linkhealth.h"
#include "core/pkp_coop_polls.h"
#include "core/pkp_coop_parts.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_vote.h"
#include "core/pkp_strings.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "core/pkp_site_check.h"

#include <atomic>
#include <cctype>
#include <cstddef>
#include <optional>

#include "nxrt/hooks.h"
#include "nxrt/log.h"
#include "nxrt/notices.h"

namespace nxrt::games::pkp {

namespace {

constexpr const char* kTag = "pkp";
constexpr size_t kMemberDigits = 32;
constexpr const char* kOffNotice = "pkp.coop";   // the notice of co-op turning itself off at the site check
constexpr double kOffNoticeSeconds = 12.0;       // long enough to read; shown at start-up and again at the first gameplay frame


// What the game does at a site; the hook's user value.
enum class Site : uintptr_t {
    // ---- the shared story ----
    TalkStart,        // the talk start: the talk lock for that character is asked of the authority; refused, the player gets the busy
                      // line and no talk starts
    TalkNone,         // the talk start right after its talk event call 0x4bf7c0 returns (every return): w22 bit 0 clear there is the
                      // "no talk after all" path (the function then returns 0), where the lock is given back
    TalkEnd,          // the end of a talk's event chain: the lock of that talk slot is given back; a gate a content refused is asked
                      // of the group once its refusal scene's chain ended (pkp_coop_travel.cpp)
    QuestState,       // a story quest's state is set: every write comes from the quest pump's own steps, which every process runs on
                      // the flag alone, so nothing is sent; a write from anywhere else is logged once. On the authority each write is
                      // a quest step for the intents (pkp_coop_intents.cpp): a notice no record took is posted again
    QuestFlag,        // a story quest's flag is set here: on a member in the session it does not run, and a step the member's own
                      // player made is asked of the authority as an intent (pkp_coop_quests.cpp); elsewhere logged (pkp_coop_story.cpp)
    QuestEffect,      // one effect command of a completed quest: world kinds run once, on the authority (the game's replication brings
                      // them to the others); personal kinds and story flags run on every member
    TownAction,       // a story line's step action 6 (the town register and house arrival, table 0x322d658 row 6): a member's own scene
                      // end leaves it to the authority, whose world is the group's; the line still steps
    WildPop,          // a wild creature's appearance armed or cleared (event-script command 0xc1e, quest effect 0x33): a member's goes
                      // to the authority, whose world is the group's
    AbilityScript,    // script command 0x12c35c, an ability set or cleared by a talk: a member's is held and asked of the authority
                      // (pkp_coop_abilities.cpp)
    AbilityStep,      // the story-line step action that sets or clears an ability: a member's write is held over the group record
    AbilityTier,      // story-line step action 8, the next ability of a tier ladder: likewise
    NameEntry,        // event-script command 0x44, the name entry: after the talker's, every other member enters a name of their own
    ScriptItems,      // event-script command 0xbea, items given by a script: replayed for every member
    StoryFlag,        // contents action 0xbbd, a story flag set or cleared: a member's set is asked of the authority, its clear is
                      // the authority's to make (pkp_coop_story_flags.cpp)
    RewardItem,       // the item of a character's reward list (its talk reward): replayed for every member likewise; a member's
                      // reward talk runs the list on the host, so without this the member never got the item
    MaskStart,        // the permission-mask builder starts: its arguments are set so every stage type builds the full mask
    MaskPattern,      // the mask builder's online pattern: every member gets the full permissions with the story system on
    // ---- the requests ----
    GiverCheck,       // "can this creature have requests here" (the bind gate of the unique request manager): a member answers as at
                      // home, so the creatures of the group's world bind its own requests
    GoalCount,        // a unique request's completion step, right before its town goal +1: the run's one-off world effects are
                      // decided (once for the group), the goal skipped when they are not this run's
    Friendship,       // the friendship that completion step adds: skipped as decided at GoalCount
    CompletionUi,     // the completion step's UI trigger (#14): skipped while the authority runs the step for a member
    CompletionOffer,  // the completion step's follow-up offer talk (#15): the same
    GeneralGoal,      // a general request's completion, right before its town goal +1: a replay of another player's hand-in skips
                      // it, so each hand-in counts once; the talker's own hand-in shares its reward with the group
    CleanCount,       // the sludge cleaning count's online gate (Lapras's request): the authority counts the group's cleanings
    // ---- the session ----
    PastTitle,        // the title's result getter: while the title waits for a press, the co-op save continues with no press, and its
                      // "did not disconnect correctly" mark is cleared (pkp_coop_title.cpp)
    SimStep,          // the simulation step 0x231890: skipped while the group waits for a dropped member and nothing is in flight
                      // (pkp_coop_drop.cpp); the network and the menus run on
    TripFile,         // the trip filers (0xbd45c, 0xbdc68, 0xbdd28, the kick 0x5483a0, the host's StageMove 0xbe5f0): Save and Quit
                      // and the group's moves run (a member's leave and the host's close are announced first); the kick's "go
                      // home" filing is refused in a session (pkp_coop_drop.cpp); a member's StageMove that would self-disconnect
                      // mid-load is held and made again (pkp_coop_travel.cpp)
    DropCheck,        // the drop check 0xbca8c: not handled, the game's own code runs (a process whose session ended is sent home,
                      // and pkp_coop_session.cpp joins again; pkp_coop_drop.cpp keeps that trip). It is entered every frame the trip
                      // record is idle (0xbaf54's tail call) and decides inside
    AreaMove,         // the area move by destination index: in a session a member's is refused and asks the group's vote, the host's
                      // goes on (every caller is past its fade) with a line naming its source (pkp_coop_travel.cpp)
    MoveSource,       // the tail calls of event callbacks 0x52 / 0x53 into the area move by index: they name its source
    GateEntry,        // an area gate's entry (its passage): in a session it waits for the group's vote, before anything fades
    GateTaken,        // a content record took the gate's press (w0 bit 0 clear after its notice 0x7659c8, in 0x7b0690): the scene
                      // it plays is the gate's refusal or hint, so the group is asked about the gate (pkp_coop_travel.cpp)
    GatePress,        // a door's interact 0x7b0420: an area gate's press is remembered, so a content's refusal scene for it is followed
                      // by the group's vote (pkp_coop_travel.cpp)
    PollStart,        // a poll's start 0x539408 (StartPoll's opener): in a group the area poll (kind 1) opens no game poll, its script
                      // is held for the group's vote (pkp_coop_travel.cpp); the Dream Island poll (kind 2) opens none where the trip
                      // is blocked (pkp_coop_polls.cpp)
    PollEnd,          // the poll's end 0x5820bc, every process: the result of a game poll of kinds 2..5 (pkp_coop_polls.cpp)
    PollRefused,      // a poll's solo result 0x46a788 (StartPoll or the host opened none): why no poll of kinds 2..5 opened
    Error3103,        // the online error display 0x547278: error 3103 (the session was lost) is held back in a co-op session and its
                      // rejoin window says it instead (pkp_coop_drop.cpp)
    LinkMenu,         // the PC's Link Play screen's state entry: in a session, a state that makes a session call is refused, the
                      // co-op session is the launcher's (pkp_coop_doors.cpp)
    PauseMenu,        // the pause menu's state entry: in a session, the host's "send this member home" and a member's rejection are
                      // refused; Save and Quit (the host closes the session, a teammate leaves it) stays (pkp_coop_doors.cpp)
    // ---- the save ----
    SaveWrite,        // a save write (0x245200, 0x5a8a34): reserved for holding a member's own writes once the authority writes the
                      // shared co-op save; not handled yet, the game's own code runs (every member saves its own copy)
    SaveRequest,      // the save request 0x241324 (the type-5 CMNDAT saves): the authority copies co-op stage mode's Cloud fields into
                      // its own records first (pkp_coop_stage.cpp); the request runs on
    // ---- the bags: each member's is a record of ours (pkp_coop_bags.cpp); the game's writers that fight it are off (pkp_coop_bag.cpp) ----
    JoinBagSend,      // the host's side of a join's bag sync: it sends "no stored bag", so a member keeps its own bag instead of the
                      // host's stale copy
    MirrorFill,       // the host's fill of a joining visitor's mirror from its per-user table: the mirror gets the member's record
    StageBagClear,    // the stage load's clear of the online bag (Cloud Island, a visitor in a session): skipped
    BagToStorage,     // the stage load's step and the GameShare end that move the bag into the PC: skipped, the share bit cleared
    HostBagStore,     // the host's moves between its per-user table and a bag (Cloud Island's own bag, the pre-save store): skipped
    RefusalReset,     // a member's bag reset to the host's copy when the host refused a request: the reset is skipped
    RefusalResetWait, // the same in kind 0xb's reply, whose skipped path also releases the request's wait (done by the hook)
    BagScreen,        // the bag / container screen's frame: while it runs, an apply of the record waits
    StandTrade,       // the host's stand trade (kind 0x1e): a member's mirror is set to its bag before the trade (pkp_coop_bags.cpp)
    // ---- the shops ----
    ShopGrant,        // a purchase's give on the buyer's process (the shop's buy, or a visitor's buy the host answered): logged for the
                      // group, so every member gets it too (pkp_coop_purchases.cpp)
    PlaceCell,        // a kit's placement 0x78b740 right after it read the player's cell: the host's replay of a member's kit puts it
                      // next to that member's cell (pkp_coop_purchase_world.cpp)
    VisitorSync,      // the visitor's "every Link Play request answered" test: for every caller but the release gates (those have their
                      // own midhooks), true once the counters stopped meeting (a member's held story events; pkp_coop_held.cpp)
    RecordSend,       // the talk-end record's send: one with items the busy queue would drop is kept and sent later (pkp_coop_linkqueue.cpp)
    QueueReceive,     // the receive check of a strict request / answer: a seq ahead of the counter brings it up (lost requests)
    QueueReset,       // the visitor's request queue reset at session start: also clears a strict request an earlier session left out,
                      // which refused every talk-end record with items (pkp_coop_linkqueue.cpp)
    ChallengePay,     // the coins of a claimed challenge: on a member (the host's goal update pays it) only once per challenge, the
                      // ledger pkp_coop_money.cpp also pays the group's claims from
    OfflineGoods,     // "this shop row is for offline play only" (the bag upgrades among them): no row is, in a session, so the shop
                      // lists them as it does offline (#780)
    ShopTile,         // the PC menu's "a visitor may open the shop" test: a member opens it, which the member mask's cleared bit 23
                      // (no per-row visitor lock) would otherwise grey out
    StockGet,         // the shop's stock left, on a member: the own record, which holds the authority's numbers (pkp_coop_stock.cpp)
    StockSet,         // the shop's stock set, on a member: the own record, and the count taken goes to the authority
    Restock,          // the daily lineup restock, on a member: not run (the authority's reaches it)
    // ---- the PC menu's locks (pkp_coop_pclock.cpp) ----
    PaneNotice,       // the kind-28 notice of the PC's Shop / challenges pane: a lock still set after it is ended here
    // ---- the discoveries ----
    DexScene,         // the "registered in the Pokédex" scene is queued on the finder's process: sent, so the other members
                      // register the creature with the same scene; the authority takes the data only (pkp_coop_discovery.cpp)
    HabitatScene,     // the "new habitat" scene is queued likewise (a member's goes as HabitatFind): the other members find the
                      // habitat, with its scene where it fits their world; the authority takes the data only
    // ---- the contents ----
    PlacedNotice,     // the "object placed" notice to the contents (from the placement): on a member it waits until the object is in
                      // the member's world, so the contents' "placed near a character" tests see it (pkp_coop_placement.cpp)
    PlayScene,        // a content's "play scene" command: a scene the event queue refuses (a talk on) is asked for again until it
                      // plays, so a one-shot record's scene is not lost (pkp_coop_contents.cpp); a scene plays where its record ran
                      // (pkp_coop_claims.cpp)
    // ---- the unlocks ----
    AreaGateRecord,   // the area gate record's "a session is open" guard: the write goes through, so a gate opened in a session can be
                      // entered, and is shared with the group (pkp_coop_unlocks.cpp)
    // ---- the ability check (pkp_coop_abilities.cpp) ----
    AbilityCheck,     // the ability check's "a visitor reads the host's record" branch: a member reads its own bits, which hold the
                      // group's abilities (the Environment Level panel on a teammate's PC menu)
    // ---- the role answers (pkp_coop_role.cpp) ----
    RoleAnswer,       // a role getter's call listed in pkp_coop_role_table.inc (a permission or display check): a member gets the host's
                      // answer there, every other caller the game's own
    // ---- the party answers (pkp_coop_party_answers.cpp) ----
    PartyFact,        // a condition handler listed in pkp_coop_party_table.inc that checks one player for what the party has (a
                      // creature following): in a session it answers for every player
    PartyOff,         // a refusal listed there whose reason a session does not have: in a session it does not refuse
    PartyCount,       // a count of an item in this player's bag listed there: in a session any one player's bag counts
    PartyCategory,    // the `bl` that counts the items of a category in this player's bag: the category is kept for the count row's hook
    PartyPred,        // a predicate about one creature and this player listed there (the game's own-creature test): a member gets
                      // the party's answer, except for the callers the row keeps
    PartyNear,        // the near predicate listed there (a creature near this player): for its contents callers, the authority
                      // answers for any session player; a member keeps the game's own
    PartyLeader,      // a compare of a creature's leader with this player listed there: in a session any player's follower passes
    PartyWhere,       // this player's cell tested against a box listed there: on the authority any session player's cell passes
    // ---- the creature jobs (pkp_coop_jobs.cpp) ----
    JobTick,          // the item-making tick's IsMine test: the authority also ticks a job on a creature a member holds, which
                      // otherwise no process ticks
    // ---- friendship (pkp_coop_friendship.cpp) ----
    FriendGain,       // a friendship gain with a creature: a member's (outside Cloud Island) is made on the authority, whose record
                      // is the group's
    FriendFlag,       // script callback slot 175's friend record flag: a member's is set on the authority too
    FriendTag,        // the name tag's friendship test: a member reads its copy of the host's records, as the host reads its own
    // ---- the challenges: per-player claims (pkp_coop_money.cpp; a member's shop buys count by a role row) ----
    ClaimVisitor,     // the PC's claim after its visitor test: a member's own claim pays it its coins (kPay's ledger keeps it to once)
    // ---- the creature events (pkp_coop_feed.cpp) ----
    Fed,              // the "fed" notice of a field feed (held-item command kind 9), which skips a visitor: a member's feed is an
                      // intent made on the authority too, so the group's creature eats it
    // ---- a member's talk gift (pkp_coop_friendship.cpp) ----
    FriendGift,       // the host's apply of a member's talk gift: its friendship is made on the authority outside Cloud Island too
    // ---- gimmick ownership (pkp_coop_owner.cpp) ----
    UseRefused,       // a gimmick press a story content took instead of the use: the object is given back, as when the class's
                      // event does not start
    // ---- a newly met creature moving in (pkp_coop_newcomer.cpp) ----
    Befriend,         // the talk end step's befriend call: a member's first talk with a new creature is an intent made on the
                      // authority
    // ---- a shared object a member was using when it left (pkp_coop_gimmicks.cpp) ----
    SharedLeave,      // a multi-user object's own "member left" step (MemberDelete): the character the leaver had at it is let go too
    // ---- a member's later talks with a resident (pkp_coop_talk.cpp) ----
    TalkOwn,          // the talk handler's "this player is the creature's own" test: a member is, for a creature living in the
                      // town, so its talks go on to the host's later stages instead of the stranger's talk
    // ---- gimmick ownership, a grant that starts no use (pkp_coop_owner.cpp) ----
    GrantNoUse,       // a member's ownership grant after which no use runs (its data apply vt+0x2f8 failed, or the class runs none
                      // from a grant): the object is given back
    // ---- gimmick ownership, the host's own use of the story's materials drop ends (pkp_coop_owner.cpp) ----
    HostUseEnd,       // class 0x326dc98's close: the host's own use is given back, which nothing in the class does
    // ---- the talk conditions inside a member's talk (pkp_coop_talk.cpp) ----
    TalkCondParent,   // talk condition 0x52's role test: a member answers as the host, from the group's record of the creature
    TalkCondOnline,   // talk condition 0x22 (IsOnline) for a character with no parents: false in a session, so one with no story
                      // talk gives its ordinary talk, not the "they want to meet <world owner>" stand-in
    TalkCondVisitor,  // talk condition 0x25 (IsVisitor): false for a member, so it gets no visitor-only talk the host would not
    // ---- a gimmick's release on a member's busy request queue, the ownership log (pkp_coop_linkqueue.cpp, pkp_coop_owner.cpp) ----
    ReleaseGate,      // a close's "every request answered" test before its release record: let through, the record is kept instead
    RequestSend,      // the generic request send: a release record the busy queue would refuse is kept and sent once it is idle
    OwnerApply,       // the ownership apply (take / release): logged; a member's new take drops a kept release of the same object
    OwnerPress,       // the player's press on an object: remembered for the busy line's log
    OwnerNotice,      // the message log's post: "Someone else is using this right now." logged with the object
    OwnerRefused,     // a member's grant reply: a take the host turned down is logged
    // ---- the Link Play health lines (pkp_coop_linkhealth.cpp) ----
    LinkHealth,       // an entry counted: the block / parts senders and handlers, the creates, the gimmick params
    // ---- a member's take-out of its Ordered Items and Gifts (pkp_coop_takeout.cpp) ----
    TakeoutStore,     // the shared move's choice of the store a taken item is removed from: the take-out screen's removal of a
                      // member's ordered item or gift uses the own store it listed, not the visitor's temp list
    // ---- a member's deposit into the story's materials drop (pkp_coop_deposit.cpp) ----
    DepositStore,     // the container slice: a member's drop slice is its own store, so its screen, check and our clear share one
    DepositConfirm,   // the drop's close after the screen's confirm: a member's deposit is stepped on the authority, not here
    // ---- a member's building kit start (pkp_coop_buildstart.cpp) ----
    BuildStart,       // the authority's apply of a member's kit start: run as the host's own start; its gates journalled
    // ---- a member's building completion (pkp_coop_builddone.cpp; the commit is buildstart's site too) ----
    BuildCommit,      // 0x862ee0's commit: a member's completion (state 0xc) becomes the host's "building completed" notice
    // ---- a story follow on a member (pkp_coop_follow.cpp) ----
    StoryFollow,      // a story content's "follow this player" attach (0x2a1ed4, local only): on a member it does not run and the
                      // authority makes it for its own copy of the creature, so no member takes the host's follow away
    FollowerLeave,    // the leave every follower's leave ends in: a creature in the escort record does not leave
    StoryLeave,       // the story's own leave: the story releases an escort
    StoryRelease,     // the scripted release before it: an escort that follows nobody is released too
    PartyRequest,     // the host's RequestPartyNPC handler: a member's leave of a creature another player leads is refused, so a
                      // teammate's leave only ever takes its own follower
    // ---- a member's story orders (pkp_coop_orders.cpp) ----
    StoryOrder,       // a contents action that orders a character (walk, place, pose, join): on a member, one of a record of its
                      // own claims is made on the authority, where the character's AI runs
    // ---- a creature's talk record flag a member's talk arms (pkp_coop_talkrec.cpp) ----
    TalkRecArmed,    // script callback 195's set of the talk record's +0x10: a member's is set in the authority's record too
    // ---- the Star Piece swap in a member's talk (pkp_coop_talk.cpp) ----
    TalkSwapParent,   // script callback slot 119's parent term: a member's is the group's record of the creature, as for the host
    // ---- the contents notices (pkp_coop_feed.cpp) ----
    ContentsNotice,   // the contents notifier: each poster checked against its row (pkp_coop_posters.inc), the authority's object use
                      // handed to the contents scenes; every process takes its own notices (the records run under the claims)
    // ---- the give log (pkp_coop_gives.cpp) ----
    GiveLog,          // the entries of the funnel of an item entering a player's bag (0x2e49c0) and of its three wrappers: log only
    // ---- the ground items (pkp_coop_ground.cpp) ----
    GroundTouch,      // a world item's touch 0x93f348: on a member the walk-over kind is off (the ground part asks the host instead)
    GroundHostApply,  // the host's apply of a take request 0x218758: log only
    GroundAnswer,     // a member's answer to its take request 0x227b08: log only (a refusal restarts the retry wait)
    GroundState,      // a world item's update apply 0x947a88: log only
    GroundFall,       // a world item's fall 0x93e2f0: log only
    GroundCreate,     // a world item's create 0x7ab170: log only
    GroundCropDrop,   // the crop plant's drop of its fruits 0x803698: log only
    GroundDropSpawn,  // the drop manager's spawn 0x74f7a0: log only
    // ---- who caused a record the authority runs (pkp_coop_actor.h, pkp_coop_feed.cpp) ----
    RecordQueued,     // a record put into the contents scheduler's run queue: the authority gives each queued record its cause (the
                      // actor); then the record claims decide where
                      // it runs (pkp_coop_claims.cpp: a member parks it and asks the authority, the authority holds its copy of a
                      // record a member claimed)
    RecordRun,        // a queued record's run: the record whose actions run from now
    ActorAction,      // a content's warp or push of this process's player: not made by a record the authority runs for a member, sent to it
                      // (pkp_coop_warp.cpp; a member's own records run on the member under the record claims, pkp_coop_claims.cpp)
    // ---- a member does not step the story (pkp_coop_memberhold.cpp) ----
    QuestPump,        // the quest pump: not on a member (its quests move by the authority's states)
    QuestFlagSteps,   // the flagged quests' start / complete walk (the pump's and the stage start's): not on a member
    // ---- the event setup's characters (pkp_coop_charown.cpp, then pkp_coop_contents.cpp) ----
    SceneTake,        // the event setup's "every character is ready" test: a member's is answered from the talk and scene claims; a
                      // remembered scene refused long enough starts anyway
    ApplyOwner,       // the host's apply of a member's talk-end entry: its owner test passed (applied) or failed (dropped whole)
    ApplyNoTest,      // the same apply: an entry with flag bit 25, applied with no owner test
    // ---- co-op stage mode (pkp_coop_stage.cpp) ----
    StageAnswer,      // a Cloud Island test's call listed in pkp_coop_stage_table.inc: while the family's mode is on, it answers Cloud
                      // Island, so every process uses that set of records
    StagePresave,     // the pre-save fixups: the authority copies the Cloud fields into its own records before the save copies them
    StageLoadJob,     // a stage data load posted: the Cloud fields are set aside before a visited area's STGDAT replaces them
    StageLoadFixup,   // the post-STGDAT-load fix-up: the set-aside fields are written back
    // ---- the area entry (pkp_coop_entry.cpp) ----
    TripAct,          // the trip act step 0xbcde0 (x0 = the record; the journal hooks it too): every trip a record files opens this
                      // process's trip window, in which nothing is applied
    StageData,        // loader state 0xc's step 0xb2874 (after the CMNDAT read, before the stage start): the authority's group
                      // record into its save
    PlayStart,        // the stage play start 0xb4240 (x0 = GM, loader state 0x13): the area entry; the window closes, what it held
                      // runs, and a member pulls the group's state
    // ---- the Spectator Mode tips (pkp_coop_tutorials.cpp) ----
    TipShow,          // the tip queue 0xa8cc30 and the tip message box 0xa8a8b0: in a session the Spectator Mode tips are not
                      // shown (every member counts as player 1, and co-op has no Spectator Mode)
    // ---- when a process is cut off (pkp_coop_cutoff.cpp) ----
    SelfCut,          // the self-disconnect funnel 0x5373b8 (the journal hooks it too): in a session the game's link-health reasons are
                      // held, so the channel's watchdog and the drop path decide who is cut
};

struct CoopSite {
    HookSite at;
    Site kind;
};
constexpr CoopSite kSites[] = {
    {{0x3180e0, kPacibsp, true}, Site::TalkStart},
    {{0x3181cc, 0x2a1f03e0u, false}, Site::TalkNone},        // mov w0, wzr (after the talk event call 0x4bf7c0)
    {{0x47bd00, kPacibsp, true}, Site::TalkEnd},
    {{0x5d865c, 0x51000428u, true}, Site::QuestState},       // sub w8, w1, #1
    {{0x5d8774, 0x51000428u, true}, Site::QuestFlag},        // sub w8, w1, #1
    {{0x11b214, 0x39400008u, true}, Site::QuestEffect},      // ldrb w8, [x0]
    {{0x1240dc, kPacibsp, true}, Site::WildPop},
    {{0x10c270, 0xf9400429u, true}, Site::TownAction},       // ldr x9, [x1, #8]
    {{0x12c35c, 0xb9400408u, true}, Site::AbilityScript},    // ldr w8, [x0, #4]
    {{0x10c0d0, kPacibsp, true}, Site::AbilityStep},
    {{0x10c33c, kPacibsp, true}, Site::AbilityTier},
    {{0x43d3e0, kPacibsp, true}, Site::NameEntry},
    {{0x12c734, 0x79400808u, true}, Site::ScriptItems},      // ldrh w8, [x0, #4]
    {{0x12c46c, 0x39401009u, true}, Site::StoryFlag},        // ldrb w9, [x0, #4]
    {{0x3bcbc0, 0xaa0203e8u, true}, Site::RewardItem},       // mov x8, x2
    {{0xb0f74, 0xaa0003f3u, false}, Site::MaskStart},        // mov x19, x0
    {{0xb1030, 0xf2c0002du, false}, Site::MaskPattern},      // movk x13, #1, lsl #32
    {{0x11435c, kPacibsp, true}, Site::GiverCheck},
    {{0x61858c, 0xb4000040u, false}, Site::GoalCount},       // cbz x0, 0x618594 (x0 = the challenge manager, before bl 0x618b00)
    {{0x619410, kPacibsp, true}, Site::Friendship},
    {{0x618884, 0x34000628u, false}, Site::CompletionUi},    // cbz w8, 0x618948 (w8 = GM+0x12)
    {{0x619590, 0x7100053fu, false}, Site::CompletionOffer}, // cmp w9, #1 (w9 = the offer's mode)
    {{0x621be8, 0xb4000040u, false}, Site::GeneralGoal},     // cbz x0, 0x621bf0 (x0 = the challenge manager, before bl 0x618b00)
    {{0x6522ec, 0x36000080u, false}, Site::CleanCount},      // tbz w0, #0, 0x6522fc (w0 = IsOnline's answer) in 0x6520e0
    {{0x652940, 0x36000080u, false}, Site::CleanCount},      // tbz w0, #0, 0x652950 in 0x652880
    {{0xa88214, 0xb00156c8u, true}, Site::PastTitle},        // adrp x8, ...
    {{0x231890, kPacibsp, true}, Site::SimStep},
    {{0xbd45c, 0xb9400008u, true}, Site::TripFile},          // ldr w8, [x0]
    {{0xbdc68, kPacibsp, true}, Site::TripFile},
    {{0xbdd28, kPacibsp, true}, Site::TripFile},
    {{0x5483a0, kPacibsp, true}, Site::TripFile},
    {{0xbe5f0, kPacibsp, true}, Site::TripFile},
    {{0xbca8c, kPacibsp, true}, Site::DropCheck},
    {{0xbda20, kPacibsp, true}, Site::AreaMove},
    {{0x49bad8, 0x17f087d2u, false}, Site::MoveSource},     // b 0xbda20 (event callback 0x52's tail call)
    {{0x49bb54, 0x17f087b3u, false}, Site::MoveSource},     // b 0xbda20 (event callback 0x53's tail call)
    {{0x7b0d80, kPacibsp, true}, Site::GateEntry},
    {{0x7b0420, kPacibsp, true}, Site::GatePress},           // the journal's entry site too
    {{0x7b06fc, 0x36000220u, false}, Site::GateTaken},       // tbz w0, #0 after bl 0x7659c8 in 0x7b0690 (w0 = the press notice's answer)
    {{0x539408, kPacibsp, true}, Site::PollStart},
    {{0x5820bc, kPacibsp, true}, Site::PollEnd},
    {{0x46a788, 0xf00187c8u, true}, Site::PollRefused},     // adrp x8, ... (a leaf, no pacibsp)
    {{0x547278, kPacibsp, true}, Site::Error3103},
    {{0xf282a8, kPacibsp, true}, Site::LinkMenu},
    {{0xfb9ea0, kPacibsp, true}, Site::PauseMenu},
    {{layout::kSaveRequest, kPacibsp, true}, Site::SaveRequest},
    {{0x245200, kPacibsp, true}, Site::SaveWrite},
    {{0x5a8a34, kPacibsp, true}, Site::SaveWrite},
    {{0x5728b4, 0xf9400660u, false}, Site::JoinBagSend},     // ldr x0, [x19, #8] (before the found flag is written)
    {{0x575644, kPacibsp, true}, Site::MirrorFill},
    {{0x5afee0, kPacibsp, true}, Site::StageBagClear},
    {{0x5affe0, kPacibsp, true}, Site::BagToStorage},
    {{0x5b0d60, kPacibsp, true}, Site::BagToStorage},
    {{0x5b0a60, kPacibsp, true}, Site::HostBagStore},
    {{0x5af6a0, kPacibsp, true}, Site::HostBagStore},
    {{0x2288c4, 0xb40002a0u, false}, Site::RefusalResetWait}, // cbz x0 (x0 = the selected bag) in 0x226280's kind 0xb reply
    {{0x228f38, 0xb4000620u, false}, Site::RefusalReset},     // the same, kind 0xf
    {{0x22a298, 0xb40002c0u, false}, Site::RefusalReset},     // kind 0x1a
    {{0x2267fc, 0xb4000660u, false}, Site::RefusalReset},     // kind 0x1d
    {{0x226868, 0xb4000300u, false}, Site::RefusalReset},     // kind 0x1f
    {{0x22a118, 0xb4000660u, false}, Site::RefusalReset},     // kind 0x19 (RE-Q14-Q16-Q23.md Q16)
    {{0xfeee78, kPacibsp, true}, Site::BagScreen},
    {{0x223760, kPacibsp, true}, Site::StandTrade},
    {{0xe889f8, kPacibsp, true}, Site::ShopGrant},
    {{0x78b808, 0x79403ba9u, false}, Site::PlaceCell},       // ldrh w9, [x29, #0x1c] (0x78b740 after 0x84f64: the cell it places at)
    {{0xe87260, kPacibsp, true}, Site::OfflineGoods},
    {{0xe8d428, kPacibsp, true}, Site::ShopTile},
    {{0x646864, kPacibsp, true}, Site::StockGet},
    {{0x646ae8, kPacibsp, true}, Site::StockSet},
    {{0x632380, kPacibsp, true}, Site::Restock},
    {{0x1364f4, kPacibsp, true}, Site::PaneNotice},
    {{0x637480, kPacibsp, true}, Site::ChallengePay},
    {{0x3b9060, kPacibsp, true}, Site::DexScene},
    {{0x45f2a0, 0x12003c28u, true}, Site::HabitatScene},     // and w8, w1, #0xffff
    {{0x313418, kPacibsp, true}, Site::VisitorSync},
    {{0x2159c0, 0x90019a68u, true}, Site::RecordSend},       // adrp x8, 0x3561000
    {{0x214954, 0xb0019a68u, true}, Site::QueueReset},       // adrp x8, 0x3561000
    {{0x2148a0, 0xb0019a68u, true}, Site::QueueReceive},     // adrp x8, 0x3561000 (the journal's watch site too)
    {{0x13596c, 0x12003c29u, true}, Site::PlacedNotice},     // and w9, w1, #0xffff
    {{0x12b544, 0xb9400408u, true}, Site::PlayScene},        // ldr w8, [x0, #4]
    {{0x5c05c0, 0x37000140u, false}, Site::AreaGateRecord},  // tbnz w0, #0, 0x5c05e8 (w0 = IsOnline's answer)
    // the ability check (pkp_coop_story.cpp)
    {{0x1140e8, 0x3617fb08u, false}, Site::AbilityCheck},    // tbz w8, #2, 0x114048 (w8 = GM+0x90, the session bits)
    // ---- the role answers (pkp_coop_role.cpp): one midhook per row (after its `bl`, or at its session-bit test) ----
#define PKP_ROLE_ROW(ret, getter, word, tag, what) {{ret, word, false}, Site::RoleAnswer},
#define PKP_ROLE_BIT(site, reg, bit, word, tag, what) {{site, word, false}, Site::RoleAnswer},
#include "core/pkp_coop_role_table.inc"
#undef PKP_ROLE_BIT
#undef PKP_ROLE_ROW
    // ---- the party answers (pkp_coop_party_answers.cpp): an entry hook per fact row, a midhook (after its `bl`) per off row ----
#define PKP_PARTY_FACT(entry, fact, word, tag, what) {{entry, word, true}, Site::PartyFact},
#define PKP_PARTY_PRED(entry, fact, word, tag, what) {{entry, word, true}, Site::PartyPred},
#define PKP_PARTY_NEAR(entry, word, tag, what) {{entry, word, true}, Site::PartyNear},
#define PKP_PARTY_OFF(ret, callee, answer, word, tag, what) {{ret, word, false}, Site::PartyOff},
#define PKP_PARTY_COUNT(ret, callee, item_sp, n_reg, op_reg, word, tag, what) {{ret, word, false}, Site::PartyCount},
#define PKP_PARTY_COUNT_OF(ret, callee, item_sp, kind_reg, kinds, word, tag, what) {{ret, word, false}, Site::PartyCount},
#define PKP_PARTY_COUNT_CAT(pre, ret, callee, n_reg, op_reg, word_pre, word_ret, tag, what)     {{pre, word_pre, false}, Site::PartyCategory}, {{ret, word_ret, false}, Site::PartyCount},
#define PKP_PARTY_LEADER(site, leader_reg, mine_reg, word, tag, what) {{site, word, false}, Site::PartyLeader},
#define PKP_PARTY_WHERE(ret, callee, cell_sp, x0, y0, z0, x1, y1, z1, word, tag, what) {{ret, word, false}, Site::PartyWhere},
#include "core/pkp_coop_party_table.inc"
#undef PKP_PARTY_WHERE
#undef PKP_PARTY_LEADER
#undef PKP_PARTY_COUNT_CAT
#undef PKP_PARTY_COUNT_OF
#undef PKP_PARTY_COUNT
#undef PKP_PARTY_OFF
#undef PKP_PARTY_NEAR
#undef PKP_PARTY_PRED
#undef PKP_PARTY_FACT
    // the creature jobs (pkp_coop_jobs.cpp)
    {{0x3b39a8, 0x36001540u, false}, Site::JobTick},         // tbz w0, #0, 0x3b3c50 (w0 = IsMine's answer)
    // friendship
    {{0x3a89fc, kPacibsp, true}, Site::FriendGain},
    {{0x4ab358, 0x36000120u, false}, Site::FriendFlag},      // tbz w0, #0, 0x4ab37c (w0 = Cloud Island, w19 = the chara)
    {{0x3b7cd0, 0x36000540u, false}, Site::FriendTag},       // tbz w0, #0, 0x3b7d78 (w0 = Cloud Island, on a visitor)
    // the challenges
    {{0x645d18, 0x37000080u, false}, Site::ClaimVisitor},    // tbnz w0, #0, 0x645d28 (w0 = the visitor test 0x376c4; kPay at 0x645d24)
    // the creature events (pkp_coop_feed.cpp)
    {{0x136548, kPacibsp, true}, Site::Fed},
    // a member's talk gift (pkp_coop_friendship.cpp)
    {{0x21c46c, 0x12000003u, false}, Site::FriendGift},      // and w3, w0, #0x1 (w0 = Cloud Island, 0x46e308's w3 at 0x21c484)
    // gimmick ownership (pkp_coop_owner.cpp): the `tbz w0, #0` after a use posts its press to the contents, five classes
    {{0x7c141c, 0x3607dec0u, false}, Site::UseRefused},      // tbz w0, #0, 0x7c0ff4 (class 0x32688e0)
    {{0x79d558, 0x36000120u, false}, Site::UseRefused},      // tbz w0, #0, 0x79d57c (class 0x3265b20)
    {{0x848eac, 0x3607ed40u, false}, Site::UseRefused},      // tbz w0, #0, 0x848c54 (class 0x327a3b8)
    {{0x79b178, 0x3607ec40u, false}, Site::UseRefused},      // tbz w0, #0, 0x79af00 (class 0x3265668)
    {{0x7e78f4, 0x36000da0u, false}, Site::UseRefused},      // tbz w0, #0, 0x7e7aa8 (class 0x326dc98)
    // a newly met creature moving in (pkp_coop_newcomer.cpp)
    {{0x48235c, 0x97fcdcc6u, false}, Site::Befriend},        // bl 0x3b9674 (x0 = the creature's component, x1 = &own user id)
    // gimmick ownership, more classes (pkp_coop_owner.cpp): the same `tbz w0, #0` after the press went to the contents
    {{0x7b9b0c, 0x36000320u, false}, Site::UseRefused},      // tbz w0, #0, 0x7b9b70 (class 0x3268000, its use)
    {{0x7b80d0, 0x36003d40u, false}, Site::UseRefused},      // tbz w0, #0, 0x7b8878 (class 0x3268000, the host's deferred use)
    {{0x82b8e4, 0x36000a80u, false}, Site::UseRefused},      // tbz w0, #0, 0x82ba34 (class 0x32762f8)
    {{0x7e469c, 0x3607e5c0u, false}, Site::UseRefused},      // tbz w0, #0, 0x7e4354 (class 0x326d7e0)
    {{0x808d68, 0x360003a0u, false}, Site::UseRefused},      // tbz w0, #0, 0x808ddc (class 0x3271340)
    {{0x83d0b0, 0x36000580u, false}, Site::UseRefused},      // tbz w0, #0, 0x83d160 (class 0x3278b08)
    {{0x85eae0, 0x36000b20u, false}, Site::UseRefused},      // tbz w0, #0, 0x85ec44 (classes 0x327cf68 / 0x327d8d8 / 0x327e248)
    // a shared object a member was using when it left (pkp_coop_gimmicks.cpp): vt+0x228 of the two multi-user classes
    {{0x74cc60, kPacibsp, true}, Site::SharedLeave},         // class 0x3262c80 (category 2)
    {{0x7568f0, kPacibsp, true}, Site::SharedLeave},         // class 0x3263160 (category 0x13)
    // a member's later talks with a resident (pkp_coop_talk.cpp)
    {{0x4c0574, 0x36000140u, false}, Site::TalkOwn},         // tbz w0, #0, 0x4c059c (w0 = 0x332c80's answer)
    // gimmick ownership, a grant that starts no use (pkp_coop_owner.cpp)
    {{0x539b44, 0x36000120u, false}, Site::GrantNoUse},      // tbz w0, #0, 0x539b68 (w0 = vt+0x2f8's answer, x23 the gimmick)
    // gimmick ownership, the host's own use of the story's materials drop ends (pkp_coop_owner.cpp)
    {{0x7e67c0, kPacibsp, true}, Site::HostUseEnd},          // class 0x326dc98's close (x0 = the gimmick)
    // the talk conditions inside a member's talk (pkp_coop_talk.cpp)
    {{0x4d35f8, 0x52000008u, false}, Site::TalkCondParent},  // eor w8, w0, #1 (w0 = IsHost's answer, in condition 0x52)
    {{0x4d0620, 0x17ed9c29u, true}, Site::TalkCondVisitor},  // b 0x376c4 (condition 0x25, all of it)
    {{0x4d04fc, 0x17ed40adu, true}, Site::TalkCondOnline},   // b 0x207b0 (condition 0x22, all of it; the journal's site too)
    // a gimmick's release on a member's busy request queue, the ownership log (pkp_coop_linkqueue.cpp, pkp_coop_owner.cpp)
    {{0x7b8b68, 0x36000980u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x7b8c98 (class 0x3268000's close 0x7b8960)
    {{0x82a558, 0x36000920u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x82a67c (class 0x32762f8's close 0x82a460)
    {{0x7e20b0, 0x36000180u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x7e20e0 (0x7e2030, class 0x326d7e0)
    {{0x83bec0, 0x36000120u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x83bee4 (0x83bc40, class 0x3278b08)
    {{0x83c288, 0x36000180u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x83c2b8 (0x83c228, class 0x3278b08)
    {{0x83e310, 0x36000160u, false}, Site::ReleaseGate},     // tbz w0, #0, 0x83e33c (0x83e1c0)
    {{0x214974, kPacibsp, true}, Site::RequestSend},
    {{0x538f60, 0x79400008u, true}, Site::OwnerApply},       // ldrh w8, [x0]
    {{0x313eb4, 0xd63f0100u, false}, Site::OwnerPress},      // blr x8 (x0 = the object, x8 its slot 5 handler)
    {{0xa8fba0, kPacibsp, true}, Site::OwnerNotice},
    {{0x539620, kPacibsp, true}, Site::OwnerRefused},
    // the Link Play health lines: entries counted, nothing changed (pkp_coop_linkhealth.cpp)
    {{0x202760, kPacibsp, true}, Site::LinkHealth},          // the ChangeBlock builder (a member's block send)
    {{0x549d8c, kPacibsp, true}, Site::LinkHealth},          // the host's ChangeBlock apply
    {{0x54a62c, kPacibsp, true}, Site::LinkHealth},          // AddParts
    {{0x54a97c, kPacibsp, true}, Site::LinkHealth},          // RemoveParts
    {{0x54b1c0, kPacibsp, true}, Site::LinkHealth},          // ReplaceParts
    {{0x5545b0, kPacibsp, true}, Site::LinkHealth},          // the pick up of placed parts
    {{0x54ecc4, kPacibsp, true}, Site::LinkHealth},          // SyncPartsActivate's apply
    {{0x20ea80, kPacibsp, true}, Site::LinkHealth},          // BlockReplication's receive on a member
    {{0x3f4344, kPacibsp, true}, Site::LinkHealth},          // a cell queued for BlockReplication on the host
    {{0x2c2480, kPacibsp, true}, Site::LinkHealth},          // create an NPC (a visitor's is RequestCreateNPC)
    {{0x54bacc, kPacibsp, true}, Site::LinkHealth},          // the host's RequestCreateNPC handler
    {{0x54d7e4, kPacibsp, true}, Site::LinkHealth},          // SyncGimmickParam's apply
    // a member's take-out of its Ordered Items and Gifts (pkp_coop_takeout.cpp)
    {{0x2eea74, 0x12000003u, false}, Site::TakeoutStore},    // and w3, w0, #0x1 (w0 = IsVisitor's answer, w21 = the container kind)
    // a member's deposit into the story's materials drop (pkp_coop_deposit.cpp)
    {{0x5b1c84, kPacibsp, true}, Site::DepositStore},
    {{0x7e693c, 0x36001ac0u, false}, Site::DepositConfirm},  // tbz w0, #0, 0x7e6c94 (w0 = 0xa94bbc's confirm flag, x19 the gimmick)
    // a member's building kit start (pkp_coop_buildstart.cpp)
    {{0x8603dc, 0x12001c28u, true}, Site::BuildStart},       // and w8, w1, #0xff (vt+0x4e0 of class 0x327cf68)
    {{0x86bc20, kPacibsp, true}, Site::BuildStart},          // the requirement check
    {{0x86322c, 0xd63f0100u, false}, Site::BuildCommit},     // blr x8 (SetBuildState, x0 = the kit; builddone, then buildstart)
    {{0x2227b0, 0x794002a0u, false}, Site::BuildStart},      // ldrh w0, [x21] (after the apply's vt+0x4e0)
    {{0x222778, 0xb40001c0u, false}, Site::BuildStart},      // cbz x0, 0x2227b0 (x0 = 0x7716c0's object)
    {{0x221d84, 0x36006120u, false}, Site::BuildStart},      // tbz w0, #0, 0x2229a8 (the owner check)
    {{0x22292c, 0x360003e8u, false}, Site::BuildStart},      // tbz w8, #0, 0x2229a8 (the bag balance)
    {{0x2229a8, 0xaa1f03e8u, false}, Site::BuildStart},      // mov x8, xzr (the refusal)
    // a story follow on a member (pkp_coop_follow.cpp)
    {{0x659588, kPacibsp, true}, Site::FollowerLeave},      // x3 = &the creature's actor id
    {{0x659bf8, kPacibsp, true}, Site::StoryLeave},         // x2 = &the creature's actor id
    {{0x2a1f44, kPacibsp, true}, Site::StoryRelease},       // x0 = &the creature's actor id
    {{0x2a1ed4, 0xf0018f09u, true}, Site::StoryFollow},      // adrp x9, 0x3484000 (x0 = &the creature's actor id, w1 the flag)
    {{0x5519bc, kPacibsp, true}, Site::PartyRequest},        // x0 = the message, w21 = the sender's member index (0x547980)
    // a member's story orders (pkp_coop_orders.cpp): the order actions of the contents interpreter 0x12f690, x0 = the action's words
    {{0x12b29c, kPacibsp, true}, Site::StoryOrder},          // 0x4b1
    {{0x12c98c, kPacibsp, true}, Site::StoryOrder},          // 0xdb4
    {{0x12caf4, 0xb9400408u, true}, Site::StoryOrder},       // 0xdb7: ldr w8, [x0, #4]
    {{0x12cb40, 0xb9400408u, true}, Site::StoryOrder},       // 0xdc3: ldr w8, [x0, #4]
    {{0x12cb70, 0xaa0003e8u, true}, Site::StoryOrder},       // 0xdc4: mov x8, x0
    {{0x12cba0, kPacibsp, true}, Site::StoryOrder},          // 0xdc6
    {{0x12cd54, 0xb9400408u, true}, Site::StoryOrder},       // 0xdca: ldr w8, [x0, #4]
    {{0x12cd88, 0xb9400408u, true}, Site::StoryOrder},       // 0xdcd: ldr w8, [x0, #4]
    {{0x12cdc4, kPacibsp, true}, Site::StoryOrder},          // 0xdd0
    {{0x12ce90, 0xb9400400u, true}, Site::StoryOrder},       // 0xdd4: ldr w0, [x0, #4]
    {{0x12cfb0, 0xb9400401u, true}, Site::StoryOrder},       // 0xded: ldr w1, [x0, #4]
    {{0x12d09c, 0xb9400401u, true}, Site::StoryOrder},       // 0xdf4: ldr w1, [x0, #4]
    {{0x12d558, 0xaa0003e8u, true}, Site::StoryOrder},       // 0xdf6: mov x8, x0
    {{0x12d6dc, kPacibsp, true}, Site::StoryOrder},          // 0xe02
    // a creature's talk record flag a member's talk arms (pkp_coop_talkrec.cpp)
    {{0x4ae7e8, 0x940b4132u, false}, Site::TalkRecArmed},    // bl 0x77ecb0 (after strb w9, [x8, #0x10] off Cloud Island; w23 = chara)
    // the Star Piece swap in a member's talk (pkp_coop_talk.cpp)
    {{0x4a1adc, 0x2a0802d8u, false}, Site::TalkSwapParent},  // orr w24, w22, w8 (w8 = the parent term, w24 = the data id, in 0x4a17fc)
    // the contents notices (pkp_coop_feed.cpp): the journal's entry site of the contents notifier, shared
    {{0x1353a0, kPacibsp, true}, Site::ContentsNotice},
    {{0x2e49c0, kPacibsp, true}, Site::GiveLog},             // (player, stack, ...): the funnel of an item entering a bag
    {{0x2e4970, kPacibsp, true}, Site::GiveLog},             // its quiet wrapper
    {{0x2e4ea4, kPacibsp, true}, Site::GiveLog},             // its wrapper with the message and the notice
    {{0x2e4ed8, kPacibsp, true}, Site::GiveLog},             // its wrapper with the notice
    // the ground items (pkp_coop_ground.cpp)
    {{0x93f348, kPacibsp, true}, Site::GroundTouch},         // (item, chara, w2 kind): 0x80 walk-over, 0x100 press
    {{0x218758, kPacibsp, true}, Site::GroundHostApply},     // (_, w1 the member's slot, x2 the request record)
    {{0x227b08, kPacibsp, true}, Site::GroundAnswer},        // (_, x1 the request record, w2 bit 0 taken)
    {{0x947a88, kPacibsp, true}, Site::GroundState},         // (pool, w1 index, x2 stream, x3 &mask: bit 0 create, bit 1 state)
    {{0x93e2f0, kPacibsp, true}, Site::GroundFall},          // (item, w1 fall, w2 no effect)
    {{0x7ab170, 0xb4000301u, true}, Site::GroundCreate},     // cbz x1 (pool, x1 the descriptor)
    {{0x803698, kPacibsp, true}, Site::GroundCropDrop},      // (crop plant)
    {{0x74f7a0, kPacibsp, true}, Site::GroundDropSpawn},
    {{0x1350c0, 0xf940002bu, true}, Site::RecordQueued},     // ldr x11, [x1] (x1 = the run slot, its first u64 the record)
    {{0x131200, kPacibsp, true}, Site::RecordRun},           // x0 = the run slot
    {{0x12af00, 0xb9400409u, true}, Site::ActorAction},      // ldr w9, [x0, #4] (action 0x4a6: warp to a cell)
    {{0x12b108, kPacibsp, true}, Site::ActorAction},         // action 0x4ab: warp to a stage point
    {{0x12dbb8, kPacibsp, true}, Site::ActorAction},         // action 0xe74: push
    // a member does not step the story (pkp_coop_memberhold.cpp)
    {{0x11b600, kPacibsp, true}, Site::QuestPump},           // x0 = the quest lists
    {{0x119f60, 0xb9400008u, true}, Site::QuestFlagSteps},   // ldr w8, [x0] (x0 = the quest lists; calls: 0xb2b78, 0x11b628)
    {{0x4774e8, 0x3600013cu, false}, Site::SceneTake},       // tbz w28, #0, 0x47750c (w28 = all characters ready, x19 = the runner)
    {{0x21b970, 0x3607fac0u, false}, Site::ApplyOwner},      // tbz w0, #0, 0x21b8c8 (w0 = 0x2cb7ec's answer, sp+0x240 &actor id)
    {{0x21b97c, 0x36d000e8u, false}, Site::ApplyNoTest},     // tbz w8, #26, 0x21b998 (w8 = the entry's flag word)
    // ---- co-op stage mode (pkp_coop_stage.cpp): one midhook per row (after its `bl 0x77ecb0`), the save and area-load points ----
#define PKP_STAGE_ROW(ret, word, family, what) {{ret, word, false}, Site::StageAnswer},
#define PKP_STAGE_RESET(ret, word, family, reg, what) {{ret, word, false}, Site::StageAnswer},
#include "core/pkp_coop_stage_table.inc"
#undef PKP_STAGE_RESET
#undef PKP_STAGE_ROW
    {{layout::kPreSave, kPacibsp, true}, Site::StagePresave},
    {{layout::kLoadJob, kPacibsp, true}, Site::StageLoadJob},      // x1 = &GM+0x18, w2 = the load's mode
    {{layout::kLoadFixup, kPacibsp, true}, Site::StageLoadFixup},
    {{layout::kTripAct, kPacibsp, true}, Site::TripAct},
    {{layout::kStageData, kPacibsp, true}, Site::StageData},
    {{layout::kPlayStart, kPacibsp, true}, Site::PlayStart},
    // the Spectator Mode tips (pkp_coop_tutorials.cpp): both start with the flag test, no pacibsp
    {{0xa8cc30, 0x72001c1fu, true}, Site::TipShow},          // tst w0, #0xff (the tip queue)
    {{0xa8a8b0, 0x72001c1fu, true}, Site::TipShow},          // tst w0, #0xff (the tip message box)
    {{0x5373b8, kPacibsp, true}, Site::SelfCut},
};
constexpr size_t kSiteCount = sizeof kSites / sizeof kSites[0];

struct State {
    uint64_t base = 0;
    HookSet* hooks = nullptr;
    uint32_t ids[kSiteCount] = {};   // all 0: not coop mode, or not installed
    CoopLaunch launch;
    uint8_t key[coop::kMemberKeyBytes] = {};   // launch.member as bytes (the hex pairs in order)
    std::atomic<bool> armed{false};
    std::atomic<bool> checked{false};
    std::atomic<bool> in_game{false};   // play mode's, from its frame (main thread) for the game-frame tick
    std::optional<strings::Str> off_text;   // the site check turned co-op off: the notice's text, posted again once gameplay starts (frame only); its language is read at each post
};
State& st() {
    static State s;
    return s;
}

// Every co-op site (user: its Site), once the frame callback armed the hooks: the part of co-op that owns the site does its work there.
// A site no part owns yet passes through (returns 0: the game's own code runs).
int hook(::Ctx* c, uint64_t addr, void* user) {
    if (!st().armed.load(std::memory_order_acquire)) return 0;
    switch (static_cast<Site>(reinterpret_cast<uintptr_t>(user))) {
        case Site::MaskStart: return coop::story::on_mask_start(c);
        case Site::MaskPattern: return coop::story::on_mask_pattern(c);
        case Site::QuestState: return coop::story::on_quest_state(c);
        case Site::QuestFlag: return coop::quests::on_quest_flag(c) ? 1 : coop::story::on_quest_flag(c);
        case Site::QuestEffect: return coop::story::on_quest_effect(c);
        case Site::WildPop: return coop::story::on_wild_pop(c);
        case Site::TownAction: return coop::story::on_town_action(c);
        case Site::AbilityScript: return coop::abilities::on_script(c);
        case Site::AbilityStep: return coop::abilities::on_line_step(c);
        case Site::AbilityTier: return coop::abilities::on_tier_step(c);
        case Site::TalkStart: return coop::talk::on_talk_start(c);
        case Site::TalkNone: return coop::talk::on_no_talk(c);
        case Site::TalkEnd:
            coop::travel::on_chain_end(c);
            return coop::talk::on_talk_end(c);
        case Site::NameEntry: return coop::catchup::on_name_entry(c);
        case Site::ScriptItems: return coop::catchup::on_script_items(c);
        case Site::StoryFlag: return coop::storyflags::on_flag_action(c);
        case Site::RewardItem: return coop::catchup::on_reward_item(c);
        case Site::GiverCheck: return coop::requests::on_giver_check(c);
        case Site::GoalCount: return coop::outcomes::on_goal_count(c);
        case Site::Friendship: return coop::outcomes::on_friendship(c);
        case Site::CompletionUi: return coop::outcomes::on_completion_ui(c);
        case Site::CompletionOffer: return coop::outcomes::on_completion_offer(c);
        case Site::GeneralGoal: return coop::requests::on_general_goal(c);
        case Site::CleanCount: return coop::requests::on_clean_count(c);
        case Site::AreaMove: return coop::travel::on_area_move(c);
        case Site::MoveSource: return coop::travel::on_move_source(c, addr - st().base);
        case Site::GateEntry: return coop::travel::on_gate_entry(c);
        case Site::GatePress: return coop::travel::on_gate_press(c);
        case Site::GateTaken: return coop::travel::on_gate_taken(c);
        case Site::PollStart: return coop::travel::on_poll_start(c) ? 1 : coop::polls::on_poll_start(c);
        case Site::PollEnd: coop::polls::on_poll_end(c); return 0;
        case Site::PollRefused: coop::polls::on_solo_result(c); return 0;
        case Site::ShopGrant: return coop::purchases::on_grant(c);
        case Site::PlaceCell: return coop::purchases::world::on_place_cell(c);
        case Site::OfflineGoods: return coop::purchases::on_offline_only(c);
        case Site::ShopTile: return coop::purchases::on_shop_tile(c);
        case Site::StockGet: return coop::stock::on_get(c);
        case Site::StockSet: return coop::stock::on_set(c);
        case Site::Restock: return coop::stock::on_restock(c);
        case Site::PaneNotice: return coop::pclock::on_pane_notice(c);
        case Site::ChallengePay: return coop::money::on_pay(c);
        case Site::JoinBagSend: return coop::bag::on_join_bag_send(c);
        case Site::MirrorFill: return coop::bags::on_mirror_fill(c);
        case Site::StageBagClear: return coop::bag::on_stage_bag_clear(c);
        case Site::BagToStorage: return coop::bag::on_bag_to_storage(c);
        case Site::HostBagStore: return coop::bag::on_host_bag_store(c);
        case Site::RefusalReset: return coop::bag::on_refusal_reset(c, false);
        case Site::RefusalResetWait: return coop::bag::on_refusal_reset(c, true);
        case Site::BagScreen: return coop::bags::on_bag_screen(c);
        case Site::StandTrade: return coop::bags::on_stand_trade(c);
        case Site::DexScene: return coop::discovery::on_dex_scene(c);
        case Site::HabitatScene: return coop::discovery::on_habitat_scene(c);
        case Site::VisitorSync: return coop::held::on_visitor_sync(c);
        case Site::RecordSend: return coop::linkqueue::on_send_record(c);
        case Site::QueueReset: return coop::linkqueue::on_session_reset(c);
        case Site::QueueReceive: return coop::linkqueue::on_receive_check(c);
        case Site::PlacedNotice: return coop::placement::on_placed_notice(c);
        case Site::PlayScene: return coop::contents::on_play_scene(c);
        case Site::ActorAction: return coop::warp::on_action(c, addr - st().base);
        case Site::RecordRun: return coop::actor::on_record_run(c);
        case Site::QuestPump: return coop::memberhold::on_pump(c);
        case Site::QuestFlagSteps: return coop::memberhold::on_flag_steps(c);
        case Site::RecordQueued:
            if (coop::claims::passing(c)) return 0;   // the claims' own insert of a record they held: tagged already
            coop::actor::on_record_queued(c);
            return coop::claims::on_record_queued(c);
        case Site::AreaGateRecord: return coop::unlocks::on_area_gate_record(c);
        case Site::AbilityCheck: return coop::abilities::on_check(c);
        case Site::RoleAnswer: return coop::answers::on_answer(c, addr - st().base);
        case Site::PartyFact: return coop::party::on_fact(c, addr - st().base);
        case Site::PartyOff: return coop::party::on_off(c, addr - st().base);
        case Site::PartyCount: return coop::party::on_count(c, addr - st().base);
        case Site::PartyCategory: return coop::party::on_category(c, addr - st().base);
        case Site::PartyPred: return coop::party::on_pred(c, addr - st().base);
        case Site::PartyNear: return coop::party::on_near(c, addr - st().base);
        case Site::PartyLeader: return coop::party::on_leader(c, addr - st().base);
        case Site::PartyWhere: return coop::party::on_where(c, addr - st().base);
        case Site::JobTick: return coop::jobs::on_job_tick(c);
        case Site::FriendGain: return coop::friendship::on_add_points(c);
        case Site::FriendFlag: return coop::friendship::on_flag_17a(c);
        case Site::FriendTag: return coop::friendship::on_name_tag(c);
        case Site::ClaimVisitor: return coop::money::on_claim_visitor(c);
        case Site::Fed: return coop::feed::on_fed(c);
        case Site::FriendGift: return coop::friendship::on_gift_apply(c);
        case Site::UseRefused: return coop::owner::on_use_refused(c, addr - st().base);
        case Site::Befriend: return coop::newcomer::on_befriend(c);
        case Site::SharedLeave: return coop::gimmicks::on_shared_leave(c, addr - st().base);
        case Site::TalkOwn: return coop::talk::on_talk_own(c);
        case Site::GrantNoUse: return coop::owner::on_grant_no_use(c);
        // the session's doors in the menus (pkp_coop_doors.cpp)
        case Site::LinkMenu: return coop::doors::on_link_menu(c);
        case Site::PauseMenu: return coop::doors::on_pause_menu(c);
        // a co-op start past the title (pkp_coop_title.cpp)
        case Site::PastTitle: return coop::title::on_past_title(c);
        case Site::HostUseEnd: return coop::owner::on_host_use_end(c);
        case Site::TalkCondParent: return coop::talk::on_cond_parent(c);
        case Site::TalkCondVisitor: return coop::talk::on_cond_visitor(c);
        case Site::TalkCondOnline: return coop::talk::on_cond_online(c);
        case Site::ReleaseGate: return coop::linkqueue::on_release_gate(c, addr - st().base);
        case Site::RequestSend: return coop::linkqueue::on_send_request(c);
        case Site::OwnerApply: return coop::owner::on_owner_apply(c);
        case Site::OwnerPress: coop::pclock::on_press(c); return coop::owner::on_press(c);
        case Site::OwnerNotice: return coop::owner::on_notice(c);
        case Site::OwnerRefused: return coop::owner::on_grant_reply(c);
        case Site::LinkHealth: return coop::linkhealth::on_site(c, addr - st().base);
        case Site::TakeoutStore: return coop::takeout::on_remove_store(c);
        case Site::DepositStore: return coop::deposit::on_store(c);
        case Site::DepositConfirm: return coop::deposit::on_confirm(c);
        case Site::BuildStart: return coop::buildstart::on_site(c, addr - st().base);
        case Site::BuildCommit: coop::builddone::on_commit(c); return coop::buildstart::on_site(c, addr - st().base);
        case Site::StoryFollow: return coop::follow::on_story_follow(c);
        case Site::FollowerLeave: return coop::follow::on_leave(c);
        case Site::StoryLeave: return coop::follow::on_story_leave(c);
        case Site::StoryRelease: return coop::follow::on_story_release(c);
        case Site::PartyRequest: return coop::follow::on_party_request(c);
        case Site::StoryOrder: return coop::orders::on_action(c, addr - st().base);
        case Site::TalkRecArmed: return coop::talkrec::on_armed(c);
        case Site::TalkSwapParent: return coop::talk::on_swap_parent(c);
        case Site::ContentsNotice: return coop::feed::on_notice(c);
        case Site::GiveLog: return coop::gives::on_give(c, addr - st().base);
        case Site::GroundTouch: return coop::ground::on_touch(c);
        case Site::GroundHostApply: return coop::ground::on_host_apply(c);
        case Site::GroundAnswer: return coop::ground::on_answer(c);
        case Site::GroundState: return coop::ground::on_state(c);
        case Site::GroundFall: return coop::ground::on_fall(c);
        case Site::GroundCreate: return coop::ground::on_create(c);
        case Site::GroundCropDrop: return coop::ground::on_crop_drop(c);
        case Site::GroundDropSpawn: return coop::ground::on_drop_spawn(c);
        case Site::SceneTake: coop::charown::on_setup_ready(c); return coop::contents::on_scene_take(c);
        case Site::ApplyOwner: return coop::charown::on_apply_test(c);
        case Site::ApplyNoTest: return coop::charown::on_apply_bypass(c);
        // co-op stage mode (pkp_coop_stage.cpp)
        case Site::StageAnswer: return coop::stage::on_answer(c, addr - st().base);
        case Site::StagePresave:
        case Site::SaveRequest: return coop::stage::on_save_point(c, addr - st().base);
        case Site::StageLoadJob: return coop::stage::on_load_job(c);
        case Site::StageLoadFixup: return coop::stage::on_load_fixup(c);
        // the area entry and the trip window (pkp_coop_entry.cpp)
        // the digest's keep of the union domains and the group record run right after the entry part (pkp_coop_digest.cpp,
        // pkp_coop_group.cpp). The authority's record goes into its save earlier, at loader state 0xc, so the stage start's writes
        // and the held messages it replays at the play start land on top; a member's goes at the play start, after the held
        // messages, so its copy is the newest one
        case Site::TripAct: {
            const int r = coop::entry::on_trip_filed(c);
            coop::digest::on_trip_filed();
            coop::group::on_trip_filed();
            return r;
        }
        case Site::StageData: coop::group::on_stage_data(); return 0;
        case Site::PlayStart: {
            const int r = coop::entry::on_play_start(c);
            coop::digest::on_area_entry();
            coop::group::on_area_entry();
            coop::intents::on_area_entry();
            return r;
        }
        // a player's leave and drop, a lost session (pkp_coop_drop.cpp)
        case Site::TripFile:
            if (addr - st().base == 0xbe5f0 && coop::travel::on_stage_move(c)) return 1;
            return coop::drop::on_trip_file(c, addr - st().base);
        case Site::SimStep:
            return coop::quality::on_sim_step(c);   // never handled: the step goes on
        case Site::Error3103: return coop::drop::on_error(c);
        case Site::TipShow: return coop::tutorials::on_tip_show(c, addr - st().base);
        case Site::SelfCut: return coop::cutoff::on_self_disconnect(c);
        default: return 0;
    }
}

void remove_hooks(State& s) {
    for (uint32_t& h : s.ids) {
        if (h && s.hooks) s.hooks->remove(h);
        h = 0;
    }
}

void install(const FeatureInstall& in) {
    State& s = st();
    if (s.ids[0] || !settings::get_bool(settings::Key::Coop)) return;
    const char* why = nullptr;
    CoopLaunch launch;
    if (!coop_launch_parse(settings::get_str(settings::Key::CoopRole), settings::get_str(settings::Key::CoopGroup),
                           settings::get_str(settings::Key::CoopMember), &launch, &why)) {
        NXLOG_W(kTag, "Co-op ([pkp] coop): off, the launch's co-op facts are not usable: %s", why);
        return;
    }
    s.launch = launch;
    auto nib = [](char ch) { return ch <= '9' ? ch - '0' : ch - 'a' + 10; };   // coop_launch_parse left lower-case hex digits only
    for (size_t i = 0; i < coop::kMemberKeyBytes; ++i)
        s.key[i] = static_cast<uint8_t>(nib(launch.member[2 * i]) << 4 | nib(launch.member[2 * i + 1]));
    s.base = in.base;
    coop::wirelog::install();
    coop::savecopy::install();   // before the game opens its save
    s.hooks = &in.hooks;
    s.armed.store(false);
    s.checked.store(false);
    for (size_t i = 0; i < kSiteCount; ++i) {
        const HookSite& at = kSites[i].at;
        void* kind = reinterpret_cast<void*>(static_cast<uintptr_t>(kSites[i].kind));
        s.ids[i] = at.entry ? in.hooks.add_entry(in.base + at.site, &hook, kind) : in.hooks.add_mid(in.base + at.site, &hook, kind);
    }
    NXLOG_I(kTag, "Co-op ([pkp] coop): on, %s of group %s, %zu hooks, main is checked once the game runs",
            launch.role == CoopRole::Host ? "host" : "visit", launch.group.c_str(), kSiteCount);
}

// Play mode's frame (main is loaded): the first call checks the sites and arms the hooks or removes them.
// Co-op off at the check tells the player too (a start-up notice can be missed behind the title, so it is posted again once, at the
// first gameplay frame); otherwise they only find their own world and no host.
void frame(bool in_game, double, play::GameFrame*) {
    State& s = st();
    s.in_game.store(in_game, std::memory_order_relaxed);
    if (s.off_text && in_game) {
        notices::post(kOffNotice, strings::get(s.base, *s.off_text), kOffNoticeSeconds);
        s.off_text.reset();
    }
    if (!s.ids[0] || s.checked.exchange(true)) return;
    HookSite at[kSiteCount];
    for (size_t i = 0; i < kSiteCount; ++i) at[i] = kSites[i].at;
    uint32_t word = 0;
    if (const HookSite* bad = first_bad_site(s.base, at, kSiteCount, &word)) {
        remove_hooks(s);
        const bool relink = site_missing_from_lift(*bad, word);
        NXLOG_W(kTag, "Co-op: off: main+0x%llx is not the expected hook site (word %08x, expected %08x)%s",
                static_cast<unsigned long long>(bad->site), word, bad->word,
                relink ? " (the lift has no hook site there: Set up again)"
                       : " (this game build or dump is not the one co-op was made for)");
        s.off_text = relink ? strings::Str::CoopOffSetUpAgain : strings::Str::CoopOffVersion;
        notices::post(kOffNotice, strings::get(s.base, *s.off_text), kOffNoticeSeconds);
        if (in_game) s.off_text.reset();   // already in gameplay: this showing is the gameplay one
        return;
    }
    s.armed.store(true, std::memory_order_release);
    NXLOG_I(kTag, "Co-op: armed (%zu sites)", kSiteCount);
    uint64_t refusal[kSiteCount];
    size_t refusals = 0;
    for (size_t i = 0; i < kSiteCount; ++i)
        if (kSites[i].kind == Site::RefusalReset || kSites[i].kind == Site::RefusalResetWait) refusal[refusals++] = kSites[i].at.site;
    coop::bag::verify_refusal_sites(refusal, refusals);
    coop::stage::verify_sites();
    coop::answers::verify_sites();
}

// The game thread, once a frame. The frame head first: the entry (it may close the trip window and run what it held), the session,
// the channel's drain (a join opens a member's window). Then every part's tick in the registry's order, inside this process's trip
// window only the parts that run there (pkp_coop_parts.cpp: each row says so; the others would apply into the save block the window
// resets and reloads, or send from it).
void game_frame(::Ctx* c) {
    State& s = st();
    if (!s.armed.load(std::memory_order_acquire)) return;
    const bool in_game = s.in_game.load(std::memory_order_relaxed);
    coop::entry::tick(c, in_game);
    coop::session::tick(c, in_game);
    coop::link::tick(c);
    coop::parts::tick(c, in_game);
}

void remove() {   // the registry has removed the hooks
    State& s = st();
    s.armed.store(false);
    s.checked.store(false);
    s.in_game.store(false);
    s.off_text.reset();
    for (uint32_t& h : s.ids) h = 0;
    s.hooks = nullptr;
    coop::bags::reset();   // first: it writes its records' files under this player's member key
    s.launch = {};
    for (uint8_t& b : s.key) b = 0;
    coop::link::reset();
    coop::parts::reset();
    coop::lease::reset();
    coop::refuse::reset();
    coop::story::reset();
    coop::quests::reset();
    coop::requests::reset();
    coop::mud::reset();
    coop::outcomes::reset();
    coop::recipes::reset();
    coop::events::reset();
    coop::discovery::reset();
    coop::unlocks::reset();
    coop::tutorials::reset();
    coop::hints::reset();
    coop::purchases::reset();
    coop::stock::reset();
    coop::shoprows::reset();
    coop::pclock::reset();
    coop::money::reset();
    coop::talk::reset();
    coop::gimmicks::reset();
    coop::vote::reset();
    coop::travel::reset();
    coop::polls::reset();
    coop::catchup::reset();
    coop::notice::reset();
    coop::curtain::reset();
    coop::trace::reset();
    coop::digest::reset();
    coop::fields::reset();
    coop::wirelog::reset();
    coop::held::reset();
    coop::linkqueue::reset();
    coop::placement::reset();
    coop::ground::reset();
    coop::scenes::reset();
    coop::charown::reset();
    coop::contents::reset();
    coop::friendship::reset();
    coop::feed::reset();
    coop::actor::reset();
    coop::claims::reset();
    coop::memberhold::reset();
    coop::steps::reset();
    coop::session::reset();
    coop::records::reset();
    coop::levels::reset();
    coop::abilities::reset();
    coop::storyflags::reset();
    coop::group::reset();
    coop::skits::reset();
    coop::answers::reset();
    coop::party::reset();
    coop::party::bags_reset();
    coop::jobs::reset();
    coop::owner::reset();
    coop::newcomer::reset();
    coop::intents::reset();
    coop::doors::reset();
    coop::title::reset();
    coop::savenow::reset();
    coop::deposit::reset();
    coop::buildstart::reset();
    coop::builddone::reset();
    coop::repairs::reset();
    coop::follow::reset();
    coop::carry::reset();
    coop::offer::reset();
    coop::savecopy::reset();
    coop::stage::reset();
    coop::drop::reset();
    coop::quality::reset();
    coop::cutoff::reset();
    coop::entry::reset();
    coop::join::reset();
}

}  // namespace

namespace coop {

uint64_t base() { return st().base; }
CoopRole role() { return st().launch.role; }
const std::string& member_key() { return st().launch.member; }
const uint8_t* member_key_bytes() { return st().key; }

uint8_t session_bits() {
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(game, layout::kStateSession + 1) ? guest::rd<uint8_t>(game + layout::kStateSession) : 0;
}

uint8_t stage_here() {
    const uint64_t game = guest::rd<uint64_t>(base() + layout::kGameState);
    return guest::ok(game, layout::kStateStage + 1) ? guest::rd<uint8_t>(game + layout::kStateStage) : 0;
}

uint64_t local_player() {
    const uint64_t players = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!guest::ok(players, layout::kManagerPlayer + 8)) return 0;
    const uint64_t me = guest::rd<uint64_t>(players + layout::kManagerPlayer);
    return guest::ok(me, layout::kPosition + 16) ? me : 0;
}

size_t player_characters(uint64_t (&out)[kPlayerCharacters]) {
    static_assert(kPlayerCharacters == layout::kManagerPlayers, "the player manager's slots");
    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
    if (!guest::ok(pm, layout::kManagerPlayer + layout::kManagerPlayers * 8)) return 0;
    size_t n = 0;
    for (uint64_t i = 0; i < layout::kManagerPlayers; ++i)
        if (const uint64_t ch = guest::rd<uint64_t>(pm + layout::kManagerPlayer + i * 8); guest::ok(ch, 8)) out[n++] = ch;
    return n;
}

uint32_t players_present() {
    uint64_t chars[kPlayerCharacters];
    const size_t n = player_characters(chars);
    uint32_t bits = 0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t index = 0xff;
        if (guest::read(chars[i] + layout::kPlayerMemberIndex, index) && index < layout::kManagerPlayers) bits |= 1u << index;
    }
    return bits;
}

}  // namespace coop

bool coop_launch_parse(const std::string& role, const std::string& group, const std::string& member, CoopLaunch* out, const char** why) {
    if (role == "host") out->role = CoopRole::Host;
    else if (role == "visit") out->role = CoopRole::Visit;
    else {
        *why = "coop_role is neither host nor visit";
        return false;
    }
    if (group.empty()) {
        *why = "coop_group is empty";
        return false;
    }
    if (member.size() != kMemberDigits) {
        *why = "coop_member is not 32 hex digits";
        return false;
    }
    out->member.clear();
    for (char ch : member) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) {
            *why = "coop_member is not 32 hex digits";
            return false;
        }
        out->member += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    out->group = group;
    return true;
}

const Feature kCoopFeature = {.name = "coop",
                              .install = &install,
                              .remove = &remove,
                              .frame = &frame,
                              .game_frame = &game_frame,
                              .overlay_active = &coop::curtain::overlay_active,
                              .overlay_draw = &coop::curtain::overlay_draw};

}  // namespace nxrt::games::pkp

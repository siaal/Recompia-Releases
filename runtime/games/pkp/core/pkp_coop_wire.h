// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's messages on the co-op channel (nxrt/coop_channel.h), declared once: the channel type ids and each
// payload's byte layout. Little-endian, packed, no padding. Every payload starts with the same two bytes:
//   +0 u8 version (kVersion; a message of another version is dropped and logged once)
//   +1 u8 origin: the node of the process whose player did the thing (the authority passes a member's message on unchanged)
// Then, by type (offsets from the start of the payload; a payload shorter than its layout is dropped):
//   StoryStates +2 u16 count n, then n times: u16 quest id (1..1000), u8 that quest's state on the origin (2..4)

//   TalkAsk     +2 u32 character key                         (a member asks the authority for the talk lock)
//   TalkDone    +2 u32 character key                         (the holder gives the lock back)
//   TalkHolder  +2 u32 character key, +6 u8 holder node (kNobody: free)   (the authority tells every member who holds it)
//               the key is one character, not its species: (data id << 16) | idx of a resident (pkp_coop_talk.cpp)
//   NamePrompt  nothing more                                 (the talker entered their name in the game's name entry)
//   Items       +2 u16 item id, +4 u8 count (1..255)         (the talker's event script gave items)
//   StoryDigest +2 u16 count n (kQuestCount), n u8 quest states (id 1 first)
//                                                            (the authority's whole story, to every member every few seconds)
//   MemberName  +2 u8 length n, n bytes: the player's name as the game keeps it (UTF-8)
//   ReqUnique   +2 u8 count n, then n times: u8 unique request id (1..200), u8 its state on the origin (3..5)
//   RecipeKnown +2 u16 count n, then n times: u16 recipe id (1..0x5db) the origin's player knows
//   WildPop     +2 u16 habitat id (1..500), +4 u16 creature data id (1..0x3ff), +6 s16 delay in seconds, +8 u8 1 add / 0 remove
//                                                            (a member's event script armed or cleared a wild creature's appearance)
//   Purchase    +2 u16 shop entry (1..0x7ff), +4 u16 count (1..999), +6 u8[16] the buyer's member key   (a member bought it)
//   PurchaseAsk +2 u64 the purchase log this member knows (0: none), +10 u32 the last entry it applied
//   PurchaseLog +2 u64 the authority's purchase log id, +10 u32 its last entry, +14 u16 count n, then n times: u32 entry number,
//               u8[16] buyer's member key, u16 shop entry, u16 count     (new purchases, or the answer to a PurchaseAsk)
//   DexKnown    +2 u16 count n, then n times: u16 Pokédex number (1..999), u8 its entry's bits on the origin (0..0xf)
//   DexScene    +2 u32 actor id, +6 u16 creature id (1..0x3ff), +8 u16 its Pokédex number   (the origin's "registered" scene)
//   HabitatKnown +2 u16 count n, then n times: u16 habitat id (1..500), u8 its bits on the origin (bit 0 found, bit 1 scene shown)
//   HabitatScene +2 u16 habitat id (1..500), +4 u16 placed habitat (0..0x3ff), +6 u8 flag (0..1), +7 u8 the finder's stage,
//                +8 u8 the finder's node   (the authority to every member: a "new habitat" scene that played on its finder, the
//                authority's own or a member's HabitatFind; the finder skips it, a member plays it only in the same stage and when
//                its own placed-habitat table names that habitat at that index)
//   HabitatFind  +2 u16 habitat id (1..500), +4 u16 placed habitat (0..0x3ff), +6 u8 flag (0..1), +7 u8 the finder's stage
//                (a member to the authority: its "new habitat" scene, played on that member; the authority plays none of it and
//                passes it on as HabitatScene)
//   EventHistory +2 u16 n, n bytes: the origin's played-scene bits (byte i bit j = scene id i * 8 + j, ids 1..2998), then u16 m,
//                m bytes: its conversation rows (row 0..m-1, bit 0 kept)   (whole, when either grew; a receiver takes the union)
//   StoryLines   +2 u8 count n, then n times: u8 story line (1..0xfe), u8 the line's id, s16 its step, u16 its condition bits
//                                                            (a member to the authority: its lines ahead of the group record's,
//                                                            which the authority steps on to; pkp_coop_events.cpp)
//   TutorialKnown +2 u16 count n, then n times: u16 tip id (1..0x1f3) the origin has shown   (pkp_coop_tutorials.cpp)
//   TipClosed   +2 u16 tip id (1..0x1f3): the waiting tip was closed on the origin
//   HabitatHints +2 u16 count n, then n times: u16 creature id (1..0x3ff), u8[64] its habitat-hint bitmap on the origin   (pkp_coop_hints.cpp)
//   UnlockKnown +2 u8 list, +3 u16 count n, then n times: u8 entry id the origin's player has   (pkp_coop_unlocks.cpp)
//               lists: 1 moves (id 1..0x3c), 2 emotes (1..0x64), 3 areas visited (stage 1..5), 4 buildings built (0..0x7f),
//               5 area gates opened (0..0x1f), 6 hairstyles learned (0..12: hair items 2460..2472), 7 looks learned (0..24: look
//               items 2400..2424); another list is skipped

//   AreaMusic   +2 u8 the authority's area (stage), +3 u8 that area's quest music there (m_contentsBGM; 0: none), +4 u8 the play flag
//               of the quest step that set it (1 when not known)   (with every digest; pkp_coop_story.cpp)
//   ChallengesClaimed +2 u16 count n, then n u16 challenge ids (1..0x4b0) claimed in the authority's save (pkp_coop_money.cpp): a
//               member reads it as "the host has done it" (each member claims its own at the PC)
//   StateDigest +2 u8 count n, then n times: u8 domain, u32 hash of the domain's entries, u16 how many entries are set
//               (the authority's shared state, every kDigestEvery seconds; pkp_coop_digest.cpp: a member compares its own)
//   StateAsk    +2 u8 domain                               (a member whose digest differed asks for the authority's entries)
//   StateFull   +2 u8 domain, +3 u16 count n, then n times: u32 entry id, u32 its value   (the authority's set entries; of a union
//               or host domain the member takes the bits it lacks)
//   StateReport +2 u8 domain, +3 u16 count n (<= 4096), then n times: u32 entry id, u32 the authority's value, u32 the member's
//               value   (a member's differences: the host's log shows them, and of a union domain the authority takes the bits only
//               the member has)
//   FieldDigest +2 u16 first row, +4 u16 count n, then n times: u32 the authority's hash of that row of pkp_coop_schema.inc (0: not
//               read)   (pkp_coop_fields.cpp: every row once a minute and after each EntryDone; a member compares, logs only)
//   BagRecord   +2 u8[16] the member key the bag belongs to, +18 u64 its record's sequence (0: this process has no record), +26
//               u8[16] the player's user id as the game keeps it (its row in the host's member table), +42 kBagRecordSlots x 16
//               bytes, the bag's slots (pkp_coop_bags.cpp; each slot's first 8 bytes are 0, its last 8 the game's payload)
//               (a member's own record, to the authority: at session up, then at each change)
//   BagRestore  +2 u8[16] member key, +18 u8 1 when the authority has a record for it (0: none, the rest is 0), +19 u64 sequence,
//               +27 kBagRecordSlots x 16 bytes   (the authority's answer to a member's first BagRecord of a session, or to one older than
//               its own copy; a member ignores one for another member's key)
//   StoryRecord +2 u8 record (1 effect commands, 5 hint groups, 6 the materials drop, 7 the campaign history, 8 the cleaning
//               count, 9 the open areas (31 bytes: area 1..31's open byte of the challenge manager); another is skipped),
//               +3 u8 the authority's area (stage), +4 u16 length n (the record's size; another is skipped), n bytes: the record as the
//               authority's save holds it   (when it changed, and all of them at a pull and every so often; pkp_coop_records.cpp)
//   FriendAsk   +2 u8 kind, +3 u16 the creature's actor handle (kind 1; 0 for 2), +5 u32 its chara (< 0x41a), +9 s16 amount (kind 1,
//               >= 1; 0 for 2), +11 u16 a record byte (kind 1: the caller's once-gate, 0 none / 0x175 / 0x177 / 0x17d; kind 2: 0x17a)
//               (kind 1: a member's friendship gain with that creature; kind 2: a member set that friend record flag;
//               pkp_coop_friendship.cpp)
//   FriendState +2 u16 count n, then n times: u16 chara (< 0x41a), u16 friendship points (+0x2c), u16 meter (+0x2e), u8 the bytes
//               +0x175, +0x177, +0x17a, +0x17d   (the authority's friend records that changed, or all set ones to a member that pulls)
//   DepositAsk  +2 u8[16] the asker's member key, +18 u64 ask id (the same on every resend), +26 u32 the drop's cell (x | y << 16),
//               +30 u16 its z, +32 u8 the stage the asker's drop is at, +33 u8 count n (0..3), then n times: u16 item, u8 count
//               (a member confirmed a deposit into the story's materials drop; the authority steps the drop once when its own drop
//               is at that stage and the items and the group's conditions meet the stage's row; pkp_coop_deposit.cpp)
//   DepositState +2 u32 the drop's cell (x | y << 16), +6 u16 its z, +8 u8 the authority's drop stage, +9 u8 verdict (0 none: the
//               stage only, to every member; 1 accepted, 2 refused: the answer to one ask), +10 u8 reason (refused: 1 the stage
//               differs, 2 the stage's needs are not met, 3 no drop at the cell), +11 u8[16] the asker's member key (0 for none),
//               +27 u64 its ask id (0 for none)
//   StoryFollow +2 u8 the origin's stage, +3 u16 the creature's data id (1..0x3ff), +5 u8 the attach's flag   (a member's story
//               content asked the creature to follow its player; the authority attaches its own copy to its own player unless it
//               follows someone already; pkp_coop_follow.cpp)
// The shared save (pkp_coop_savecopy.cpp, pkp_coop_saveset.h). A file list is u8 count n (<= 32), then n times: u8 name length L
// (1..40), L bytes of the name relative to the account folder ("G00/STGDAT01.BIN"; the world files, then "group.bin": the group-state file), u32 size, u64 hash
// (saveset::hash), and in a SaveOffer one more u8: 1 when its bytes follow in SaveChunks to this member.
//   SaveHave    +2 u8[16] the member key, +18 u64 its copy's seq, +26 u64 its saved_at, +34 u8 status (0 hello, 1 applied the offered
//               copy, 2 a copy failed its check), +35 a file list: its copy's world files   (a member to the authority)
//   SaveOffer   +2 u64 seq, +10 u64 saved_at, +18 u8[16] the authority's member key (the copy's writer), +34 a file list (with the sent
//               byte), then u8 count m, m times: u8[16] member key, u64 seq, u64 saved_at (every copy the authority knows, its own too)
//   SaveChunk   +2 u64 the copy's seq, +10 u8 file index (in the offer's list), +11 u32 offset, +15 u32 length n, +19 n bytes of the
//               file   (in order, after the offer; a member writes them into incoming/)
//   TalkRecArmed +2 u16 the creature's chara (< 0x41a)   (a member's talk set that creature's talk record flag +0x10; the authority
//               sets it in its own record; pkp_coop_talkrec.cpp)
//   ---- a dropped player is waited for (pkp_coop_drop.cpp) ----
//   DropHere    +2 u8[16] the member's key, +18 u8 1 once its player is in the world (0: in the session, still arriving)
//               (a member, at each session join; the authority waits only for members that said it)
//   DropLeaving nothing more                                 (a member's own leave is filed: its leave that follows is no drop)
//   DropWait    +2 u8 count n, then n times: u8[16] member key, u8 state (1 awaited, 2 joining again, 3 back, 4 no longer awaited), u16
//               seconds left on the authority's clock, u8 name length m, m bytes the player's name (UTF-8)   (the authority, every
//               second while anyone is awaited and at each change; count 0: no one is)
//   DropClosing nothing more                                 (the authority's own Save and Quit closes the session for everyone)
//   ---- the characters another member's scenes hold (pkp_coop_scenes.cpp) ----
//   SceneHolds  +2 u8 count n (<= 16), then n times u32 a character's talk-lock key   (every process, shared: the characters its
//               running events hold, at each change; n = 0: none)
//   ---- the shared shop stock (pkp_coop_stock.cpp) ----
//   StockState  +2 u16 first shop entry (1), +4 u16 count n (0x7ff), then n times: u8 the record's flags (+1), u8 stock left (+2)
//               (the authority's own shop records; when they change, and to a member that asks)
//   StockAsk    +2 u8 1 when the member wants the whole StockState, +3 u16 count n, then n times: u16 shop entry (1..0x7ff), u16 count
//               (1..999) the member's shop took from the stock   (a member, until a state arrives, and after each buy)
//   ---- the shared shop rows (pkp_coop_shop_rows.cpp) ----
//   ShopRows    +2 u8 the lineup's day, +3 u16 first shop entry (1), +5 u16 count n (0x7ff), then n times: u8 bits (0 listed, 1 / 2
//               unlock condition 0 / 1 met, 3 / 4 hint 0 / 1 met, 7 the row has an area), u16 lineup price, u32 lineup slot word, u16
//               hint 0, u16 hint 1   (the authority's answer for every row, as the game's kind-8 record has it; when it changes,
//               every 30 s and at a member's pull)
//   ---- the story flags (pkp_coop_story_flags.cpp; the flags themselves travel in the group record) ----
//   StoryFlagSet +2 u8 flag n (1..20): a record of the origin's player set it   (a member to the authority)
//   ---- the abilities (pkp_coop_abilities.cpp; the bits travel in the group record) ----
//   AbilitySet  +2 u8 ability id (1..0xf9), +3 u8 1 set / 2 clear: the origin's talk ran script command 0x12c35c with them (a
//               member to the authority, which runs the same command)
//   ---- the escorts (pkp_coop_follow.cpp); the ask is StoryFollow, whose flag byte carries the asker's session slot + 1 in bits
//   1..3 (bit 0 the attach's flag) ----
//   PartyEscorts +2 u8 count n, then n times: u16 the creature's data id, u8 its leader's session slot, u8 its leader's node, u16
//               the creature's save index (0: not seen yet)   (the authority's whole record; when it changes, and when a member
//               joins or leaves)
//   EscortRelease +2 u16 the creature's data id   (the member that leads an escort: the story released it there)
//   ---- the party's bags (pkp_coop_party_bags.cpp) ----
//   PartyBags   +2 u8 players p, then p times: u8 the player's node, u8 kinds k, k times {u16 item id, u16 how many}   (the
//               authority's sums of every present player's bag record; when one changes, at most every 2 s, and when a member
//               joins or leaves)
//   ---- co-op stage mode (pkp_coop_stage.cpp): a family's fields of Cloud Island's record set ----
//   StageAsk    +2 u8 family (pkp_coop_stage_table.inc; 1 talk)   (a member in the session, until its StageTable arrives; again
//               every 5 s)
//   StageTable  +2 u8 family, +3 u16 record count n, +5 u16 field bytes m, then n times m bytes: record i's fields in order (talk:
//               n 0x41a, m 0xc, record i's +0x8..+0x13)   (the authority's Cloud set, to the node that asked; a member takes it only
//               while it asks, with n and m as its table has them)
//   ---- the area entry (pkp_coop_entry.cpp) ----
//   EntryPull   +2 u32 the member's entry count (epoch), +6 u8 its stage   (a member, after its own stage play start 0xb4240: the
//               authority has every part send its whole state, then answers EntryDone; again after 10 s with no answer)
//   EntryDone   +2 u32 the pull's epoch, +6 u8 the authority's stage, +7 u16 how many parts sent their whole state   (once they
//               all have, or after 20 s with some still due)
//   ---- a member's intents (pkp_coop_intents.cpp) ----
//   Intent      +2 u32 the origin's sequence (from 1), +6 u8 kind (intents::Kind 1..7), +7 u8 the origin's stage, +8 u32 a, +12 u32 b
//               (a member, in order; again every 10 s until an
//               IntentAck; the authority answers a sequence it has seen again and never applies it twice). a and b by kind:
//               1 talked to: a the creature's data id (1..0x3ff), b 0; 2 event ended: a the ended value, b the notifier (0 scene
//               1..0xbb7, 1 id 1..0x3e7, 2 n 1..5); 3 object used: a the object kind (1..0xfff), b bits 0..8 the use category
//               (1..0x1ff), bits 12..13 the mode (0: the 0x135d80 notice, 1..3: the 0x135cf4 one); 4 fed: a the data id, b bits
//               0..12 the item (1..0x11f7), bit 15 the feed's flag; 5 newcomer: a the creature's actor handle | its chara (< 0x41a)
//               << 16, b 0; 6 quest ask: a the quest id (1..1000), b the origin's state of it (1..3); 7 outcome: a the unique
//               request id (1..200), b 0
//   IntentAck   +2 u32 the intent's sequence, +6 u8 verdict (1 queued; retired: 2 applied, 3 nothing waits on it, 4 replaced by a
//               newer one, 5 nothing to do here, 6 refused), +7 u16 the records the authority's notice queued (verdict 2)
//               (the authority to the origin: once at receipt, once at retirement)
//   ---- the group record (pkp_coop_group.cpp) ----
//   GroupState  +2 u64 the record's sequence, +10 u8 count n, then n times: u8 field (group::Domain 1..10), u64 the sequence of
//               its last change, u16 its size (the field's; a message with another size is not taken), that many bytes: the field as the
//               authority's save holds it, masked to the group's bits   (the fields that changed; all of them at a member's pull
//               and every 30 s; a member keeps each field whose sequence is newer than its copy's)
//   ---- a content scene on the member who caused it (pkp_coop_scenes_route.cpp) ----
//   SceneRoute  +2 u16 scene (1..2999), +4 u8 the authority's stage   (the authority to the member whose intent made its record
//               queue the scene: the member plays it, the authority does not; answered by one SceneRouteEnd)
//   SceneRouteEnd +2 u16 scene, +4 u8 result (sceneroute::End 1..4: 1 it plays or played there, 2 played there before, 3 that
//               member is in another stage, 4 its retry gave it up or the stage changed under it)   (the member to the authority;
//               1 ends the route, the others hand the scene back to the authority's own retry)
//   SceneElsewhere +2 u16 scene   (the authority to that member: a scene its intent caused stays on the authority, which plays it)
// Every new type and every layout change raises kVersion and the co-op rules together (pkp_coop.h kCoopRules): the rules are in the
// session's mods fingerprint, so a build with other rules is refused at the join; kVersion alone only drops messages. No type is
// optional and none has an older layout beside it.
// Every payload's origin is checked against its real sender (pkp_coop_link.cpp deliver()): a member's message comes from its own
// node, a shared message a member receives comes from the authority, and the authority-only types come from the authority alone.
//   StoryStates states: 2 started, 3 complete, 4 closed; any other value is dropped. StoryDigest states: 0..4, a higher one is
//   skipped for that quest. Items counts: 1..255 per message; a larger give is sent as several messages.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace nxrt::games::pkp::coop::wire {

constexpr uint8_t kVersion = 14;   // 2: StoryStates replaced 1's quest flag sets; 3: StoryDigest, MemberName; 4: EntryPull, EntryDone;
                                  // 5: StateReport's layout, FieldDigest, the digests' domains 14 and 15; 6: Intent and IntentAck
                                  // replaced CreatureEvent, NewcomerAsk, ReqOutcome and QuestFlagAsk; 7: story record 10 (the trainer level);
                                  // 8: GroupState replaced StoryFlags and story records 2, 3, 4 and 10;
                                  // 9: HabitatScene's layout (stage, finder), HabitatFind;
                                  // 10: GroupState fields 7..10 replaced Ability, AbilityCleared, AreaLevels and StoryDigest's
                                  // ability bits, StoryLines goes to the authority alone, AbilitySet;
                                  // 11: SceneRoute, SceneRouteEnd, SceneElsewhere;
                                  // 12: ScenePolled;
                                  // 13: members step no quest and run no content record (StoryStates and StoryDigest take a
                                  // member's quests to the authority's states directly), Intent lost its flags byte;
                                  // 14: ScenePolled removed (members run no content record)
constexpr uint8_t kNobody = 0xff;
constexpr size_t kHeader = 2;
constexpr size_t kEffectSize = 0x14;

constexpr size_t kNameMax = 0x40;
constexpr size_t kBagRecordSlots = 130;  // a whole bag as the game copies one (layout::kBagWholeSlots)
constexpr size_t kBagSlotBytes = 16;

enum class Type : uint32_t {
    StoryStates = 1,   // u16 count, then per quest: u16 id, u8 state

    TalkAsk = 3,
    TalkDone = 4,
    TalkHolder = 5,
    NamePrompt = 6,
    Items = 7,
    StoryDigest = 8,
    MemberName = 9,
    ReqUnique = 10,
    RecipeKnown = 12,
    WildPop = 13,
    Purchase = 14,
    PurchaseAsk = 15,
    PurchaseLog = 16,
    DexKnown = 17,
    DexScene = 18,
    HabitatKnown = 19,
    HabitatScene = 20,
    EventHistory = 21,
    StoryLines = 22,
    UnlockKnown = 23,

    AreaMusic = 26,
    ChallengesClaimed = 27,
    StateDigest = 28,   // the shared-state digests, audit and repair (pkp_coop_digest.cpp)
    StateAsk = 29,
    StateFull = 30,
    StateReport = 31,
    BagRecord = 32,
    BagRestore = 33,
    StoryRecord = 34,   // the story records (pkp_coop_records.cpp)
    // ---- friendship (pkp_coop_friendship.cpp) ----
    FriendAsk = 40,
    FriendState = 41,
    // the group travel (pkp_coop_travel.cpp): u8 the member's player index in the session, u8 the stage
    TravelAsk = 42,
    // ---- a member's deposit into the story's materials drop (pkp_coop_deposit.cpp) ----
    DepositAsk = 44,
    DepositState = 45,
    // ---- a story follow on a member (pkp_coop_follow.cpp) ----
    StoryFollow = 39,
    // ---- the shared save (pkp_coop_savecopy.cpp); 51 is kept for its next kind of message ----
    SaveHave = 48,
    SaveOffer = 49,
    SaveChunk = 50,
    // ---- a creature's talk record flag a member's talk arms (pkp_coop_talkrec.cpp) ----
    TalkRecArmed = 46,
    // ---- a dropped player is waited for (pkp_coop_drop.cpp) ----
    DropHere = 52,
    DropLeaving = 53,
    DropWait = 54,
    DropClosing = 55,
    // ---- the story talks (pkp_coop_skits.cpp): u8 the authority's stage, u16 count, then per character u16 data id, u16 scene,
    // u16 content, u8 timer on, u32 timer (f32 bits) ----
    StorySkits = 56,
    // ---- the characters another member's scenes hold (pkp_coop_scenes.cpp) ----
    SceneHolds = 57,
    // ---- the shared tips and habitat hints (pkp_coop_tutorials.cpp, pkp_coop_hints.cpp) ----
    TutorialKnown = 60,
    TipClosed = 61,
    HabitatHints = 62,
    // ---- the shared shop stock (pkp_coop_stock.cpp) ----
    StockState = 63,
    StockAsk = 64,
    // ---- the shared shop rows (pkp_coop_shop_rows.cpp) ----
    ShopRows = 65,

    // ---- the party's bags (pkp_coop_party_bags.cpp) ----
    PartyBags = 67,
    // ---- the escorts (pkp_coop_follow.cpp) ----
    PartyEscorts = 68,
    EscortRelease = 69,
    // ---- the story flags (pkp_coop_story_flags.cpp) ----
    StoryFlagSet = 71,
    // ---- co-op stage mode (pkp_coop_stage.cpp) ----
    StageAsk = 72,
    StageTable = 73,
    // ---- the area entry (pkp_coop_entry.cpp) ----
    EntryPull = 74,
    EntryDone = 75,
    // ---- the field audit (pkp_coop_fields.cpp) ----
    FieldDigest = 76,
    // ---- a member's intents (pkp_coop_intents.cpp) ----
    Intent = 77,
    IntentAck = 78,
    // ---- the group record (pkp_coop_group.cpp) ----
    GroupState = 79,
    // ---- a member's discovery scene, played on its finder (pkp_coop_discovery.cpp) ----
    HabitatFind = 80,
    // ---- a content scene on the member who caused it (pkp_coop_scenes_route.cpp) ----
    SceneRoute = 81,
    SceneRouteEnd = 82,
    SceneElsewhere = 83,
    // ---- the abilities (pkp_coop_abilities.cpp) ----
    AbilitySet = 90,
};

// Builds one payload: the header, then the fields in order.
class Writer {
public:
    explicit Writer(uint8_t origin) : b_{kVersion, origin} {}
    Writer& u8(uint8_t v) {
        b_.push_back(v);
        return *this;
    }
    Writer& u16(uint16_t v) { return u8(static_cast<uint8_t>(v)).u8(static_cast<uint8_t>(v >> 8)); }
    Writer& u32(uint32_t v) { return u16(static_cast<uint16_t>(v)).u16(static_cast<uint16_t>(v >> 16)); }
    Writer& u64(uint64_t v) { return u32(static_cast<uint32_t>(v)).u32(static_cast<uint32_t>(v >> 32)); }
    Writer& bytes(const uint8_t* p, size_t n) {
        b_.insert(b_.end(), p, p + n);
        return *this;
    }
    std::vector<uint8_t> take() { return std::move(b_); }

private:
    std::vector<uint8_t> b_;
};

// Reads one payload: header() first, then the fields in order; ok() is false once a read ran past the end or the version differs.
class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    bool header(uint8_t* origin) {
        const uint8_t version = u8();
        *origin = u8();
        if (version != kVersion) ok_ = false;
        return ok_;
    }
    uint8_t u8() {
        if (at_ + 1 > n_) {
            ok_ = false;
            return 0;
        }
        return p_[at_++];
    }
    uint16_t u16() {
        const uint16_t lo = u8();
        return static_cast<uint16_t>(lo | u8() << 8);
    }
    uint32_t u32() {
        const uint32_t lo = u16();
        return lo | static_cast<uint32_t>(u16()) << 16;
    }
    uint64_t u64() {
        const uint64_t lo = u32();
        return lo | static_cast<uint64_t>(u32()) << 32;
    }
    void bytes(uint8_t* out, size_t n) {
        if (at_ + n > n_) {
            ok_ = false;
            std::memset(out, 0, n);
            return;
        }
        std::memcpy(out, p_ + at_, n);
        at_ += n;
    }
    bool ok() const { return ok_; }

private:
    const uint8_t* p_;
    size_t n_, at_ = 0;
    bool ok_ = true;
};

}  // namespace nxrt::games::pkp::coop::wire

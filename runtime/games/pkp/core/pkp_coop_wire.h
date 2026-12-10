// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's messages on the co-op channel (nxrt/coop_channel.h), declared once: the channel type ids and each
// payload's byte layout. Little-endian, packed, no padding. Every payload starts with the same two bytes:
//   +0 u8 version (kVersion; a message of another version is dropped and logged once)
//   +1 u8 origin: the node of the process whose player did the thing (the authority passes a member's message on unchanged)
// Then, by type (offsets from the start of the payload; a payload shorter than its layout is dropped):
//   StoryStates +2 u16 count n, then n times: u16 quest id (1..1000), u8 that quest's state on the origin (2..4)

//   TalkAsk     +2 u32 character key, +6 u16 its actor id, +8 u8 the asker's Link Play index   (a member asks the authority for
//               the talk lock; the grant names the asker in the game's owner byte of that actor)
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
//   Purchase    +2 u16 shop entry (1..0x7ff), +4 u16 count (1..999), +6 u8[16] the buyer's member key, +22 u32 the buyer's cell (x | y <<
//               16), +26 u16 its z, +28 u8 the buyer's stage (0: none; only a kit carries a place)   (a member bought it)
//   PurchaseAsk +2 u64 the purchase log this member knows (0: none), +10 u32 the last entry it applied
//   PurchaseLog +2 u64 the authority's purchase log id, +10 u32 its last entry, +14 u16 count n, then n times: u32 entry number,
//               u8[16] buyer's member key, u16 shop entry, u16 count, u32 the buyer's cell, u16 its z, u8 its stage     (new purchases, or the answer to a PurchaseAsk)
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
//               or host domain the member takes the bits it lacks; of a pull domain that differed in 3 digests, all of them)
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
//   StoryRecordBits +2 u8 record (a set-only bit record: 5 hint groups; another is skipped), +3 u16 length n (the record's size),
//               n bytes: the bits the origin's own records set that the authority's copy did not show   (a member to the authority,
//               every 5 s while it holds them; the authority ORs them into its save)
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
//   StoryFollow +2 u8 the origin's stage, +3 u16 the creature's data id (1..0x3ff), +5 u8 the attach's flag, +6 u16 the content id
//               of the record that asked (0: none ran)   (a member's story content asked the creature to follow its player; the
//               authority makes it the asker's escort, owned by that content's quest, unless it follows someone already;
//               pkp_coop_follow.cpp; sent again until the record shows it)
// The shared save (pkp_coop_savecopy.cpp, pkp_coop_saveset.h). A file list is u8 count n (<= 32), then n times: u8 name length L
// (1..40), L bytes of the name relative to the account folder ("G00/STGDAT01.BIN"; the world files, then "group.bin": the group-state file), u32 size, u64 hash
// (saveset::hash), and in a SaveOffer one more u8: 1 when its bytes follow in SaveChunks to this member.
//   SaveHave    +2 u8[16] the member key, +18 u64 its copy's seq, +26 u64 its saved_at, +34 u8 status (0 hello, 1 applied the offered
//               copy, 2 a copy failed its check), +35 a file list: its copy's world files   (a member to the authority)
//   SaveOffer   +2 u64 seq, +10 u64 saved_at, +18 u8[16] the authority's member key (the copy's writer), +34 a file list (with the sent
//               byte), then u8 count m, m times: u8[16] member key, u64 seq, u64 saved_at (every copy the authority knows, its own too)
//   SaveChunk   +2 u64 the copy's seq, +10 u8 file index (in the offer's list), +11 u32 offset, +15 u32 length n, +19 n bytes of the
//               file   (in order, after the offer; a member writes them into incoming/)
//   ---- a player's leave and the host's close (pkp_coop_drop.cpp) ----
//   DropLeaving nothing more                                 (a member's own leave is filed: its leave that follows is no drop)
//   DropClosing nothing more                                 (the authority's own Save and Quit closes the session for everyone)
//   DropRevoke  nothing more                                 (the authority's Save and Quit filed with DropClosing never started its
//               trip: its close is off, a later end of the session is a drop again)
//   ---- a member's build the authority refused (pkp_coop_buildstart.cpp) ----
//   BuildRefused +2 u8 the requester's Link Play index, +3 u8 the gate (1 no building object, 2 the owner test, 3 the bag balance, 4 the
//               request's own test), +4 u32 the request's cell (+0x258)   (the authority, to every member: the one whose own index it is says so to its player)
//   ---- the Link Play health report (pkp_coop_linkhealth.cpp) ----
//   LinkHealth  +2 u8 the sender's Link Play index, +3 u8 its area (stage), +4 f32 x3 its player's place (as u32 bits), +16 u16 the
//               characters placed in its area, +18 u32 a hash of their data ids   (every process, shared: every minute and when the group changes)
//   ---- the characters another member's scenes hold (pkp_coop_scenes.cpp) ----
//   SceneHolds  +2 u8 the sender's Link Play index, +3 u8 count n (<= 16), then n times {u32 a character's talk-lock key, u16 its
//               actor id}   (every process, shared: the characters its running events hold, at each change; n = 0: none)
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
//               the creature's save index (0: not seen yet), u16 its owner's content (0: none), u16 its owner's quest (0: none), u8
//               the authority's check of that owner (lease::Live: 0 on, 1 over, 2 unknown)   (the authority's whole record; when it
//               changes, and when a member joins or leaves)
//   EscortRelease +2 u16 the creature's data id, +4 u8 1: the story released it there, 2: its leader dismissed it (Part Ways, a
//               talk) (follow::Op)   (the member that leads an escort; sent again until the record no longer shows it)
//   ---- the party's bags (pkp_coop_party_bags.cpp) ----
//   PartyBags   +2 u8 players p, then p times: u8 the player's node, u8 kinds k, k times {u16 item id, u16 how many}   (the
//               authority's sums of every present player's bag record; when one changes, at most every 2 s, and when a member
//               joins or leaves)
//   ---- co-op stage mode (pkp_coop_stage.cpp): a family's fields of Cloud Island's record set ----
//   StageAsk    +2 u8 family (pkp_coop_stage_table.inc; 1 talk)   (a member in the session, until its StageTable arrives; again
//               every 5 s, at most 36 times; then every 60 s while its mode is on, to compare)
//   StageTable  +2 u8 family, +3 u16 record count n, +5 u16 field bytes m, then n times m bytes: record i's fields in order (talk:
//               n 0x41a, m 0xc, record i's +0x8..+0x13)   (the authority's Cloud set, to the node that asked; a member takes it while
//               it asks, with n and m as its table has them, and its tally bytes alone while on when that column differed in 2 answers in a row)
//               n 0: not now, m says why (1 the authority's mode is not on, 2 an area load in flight there): the member keeps asking
//   ---- the area entry (pkp_coop_entry.cpp) ----
//   EntryPull   +2 u32 the member's entry count (epoch), +6 u8 its stage   (a member, after its own stage play start 0xb4240: the
//               authority has every part send its whole state, then answers EntryDone; again after 10 s with no answer)
//   EntryDone   +2 u32 the pull's epoch, +6 u8 the authority's stage, +7 u16 how many parts sent their whole state   (once they
//               all have, or after 20 s with some still due), +9 u32 the authority's world epoch (pkp_coop_epoch.h)
//   ---- a member's intents (pkp_coop_intents.cpp) ----
//   Intent      +2 u32 the origin's sequence (from 1), +6 u8 kind (intents::Kind 1..12), +7 u8 the origin's stage, +8 u32 a, +12 u32 b,
//               +16 u8 n (at most 9), n u32 words (0 but for kind 12) (a member, in order; again every 10 s until an
//               IntentAck; the authority answers a sequence it has seen again and never applies it twice). a and b by kind:
//               1 talked to: a the creature's data id (1..0x3ff), b 0; 2 event ended: a the ended value, b the notifier (0 scene
//               1..0xbb7, 1 id 1..0x3e7, 2 n 1..5); 3 object used: a the object kind (1..0xfff), b bits 0..8 the use category
//               (1..0x1ff), bits 12..13 the mode (0: the 0x135d80 notice, 1..3: the 0x135cf4 one); 4 fed: a the data id, b bits
//               0..12 the item (1..0x11f7), bit 15 the feed's flag; 5 newcomer: a the creature's actor handle | its chara (< 0x41a)
//               << 16, b 0; 6 quest ask: a the quest id (1..1000), b the origin's state of it (1..3); 7 outcome: a the unique
//               request id (1..200), b 0; 8 friendship gain: a the creature's actor handle | its chara (< 0x41a) << 16, b the amount
//               (bits 0..15, >= 1) | the mask of once-gate bytes that went 0 -> 1 around the gain << 16 (bit 0 +0x175, bit 1 +0x177,
//               bit 3 +0x17d; 0 none); 9 friendship flag: a the chara, b the friend record byte set (0x17a); 10 talk record armed:
//               a the chara, b 0; 11 story talk: a the data id (1..0x415) | the scene (0..0xbb7) << 16, b the content | the
//               origin's scene before it << 16 (the authority sets it only over that scene); 12 story order: a the order action's
//               id | the character's data id << 16, b the content | the record id << 16, words the action's own (id first);
//               then u32 the sender's world epoch (pkp_coop_epoch.h; the authority refuses another, with no IntentAck)
//   IntentAck   +2 u32 the intent's sequence, +6 u8 verdict (1 queued, 7 still waits; retired: 2 applied, 3 nothing waits on it, 4
//               replaced by a newer one, 5 nothing to do here, 6 refused), +7 u16 the records the authority's notice queued (verdict
//               2), +9 u8 n, n bytes (at most 120, no terminator): why (what it waits for, or the retire's reason; may be empty)
//               (the authority to the origin: once at receipt, at a new wait reason (at most every 10 s), once at retirement)
//   ---- the group record (pkp_coop_group.cpp) ----
//   GroupState  +2 u64 the record's sequence, +10 u8 count n, then n times: u8 field (group::Domain 1..12), u64 the sequence of
//               its last change, u16 its size (the field's; a message with another size is not taken), that many bytes: the field as the
//               authority's save holds it, masked to the group's bits   (the fields that changed; all of them at a member's pull
//               and every 30 s; a member keeps each field whose sequence is newer than its copy's), then u32 the authority's world epoch
//               (pkp_coop_epoch.h; the group-state file does not hold it)
//   (81..83 were the routed scenes; a member runs its own records since slice R14, pkp_coop_claims.h. Not reused.)
//   ---- a record the authority runs for a member (pkp_coop_warp.cpp) ----
//   Warp        +2 u8 kind (1 warp to a cell 0x4a6: x, y, z, yaw; 2 warp to a stage point 0x4ab: point, second arg, yaw, 0; 3 push 0xe74:
//               mode, 0, 0, 0), +3 u8 the authority's stage, +4 4 x u32 the words   (the authority to the member the record runs for;
//               the member makes it in that stage only)
//   ---- the claims (pkp_coop_lease.h) ----
//   ClaimBeat   +2 u8 flags (bit 0: the sender is in its own trip window), +3 u8 count n, then n times: u8 kind (lease::KindId),
//               u64 key, u32 word (the kind's own: a record claim's run pc + 1, 0 while it waits)   (a member to the authority
//               every 2 s: the claims it still holds; not held by the trip window), then u32 the sender's world epoch (pkp_coop_epoch.h),
//               then n times u32 the claim generation the sender holds for mark i (0: not known; pkp_coop_lease.h gen_ok)
//   ---- the group's vote on an area change (pkp_coop_vote.cpp); none of them is held by the trip window ----
//   VoteAsk     +2 u8 source (vote::Source 1 a held script poll, 2 a move by index, 3 an area gate), +3 u8 the stage, +4 u8 the
//               member's stage   (a member's press to the authority; answered by a VoteOpen, or a VoteResult with id 0)
//   VoteOpen    +2 u32 the vote's id (from 1), +6 u8 the presser's node, +7 u8 the stage, +8 u8 source, +9 u8 voters ready, +10 u8
//               voters   (the authority to every member at the open, again at every change of the count, and to a node that joins)
//   VoteAnswer  +2 u32 the vote's id, +6 u8 answer (1 yes, 2 no)   (a member to the authority, once per vote)
//   VoteResult  +2 u32 the vote's id (0: a press refused before any vote opened), +6 u8 result (1 passed, 2 called off), +7 u8 why
//               (vote::Why), +8 u8 the node the why names (0xff none)   (the authority to every member, or to the presser alone for id 0)
//   ---- drop-in / drop-out (pkp_coop_join.cpp; not held by the trip window) ----
//   JoinStep    +2 u8 step (join::Step), +3 u8 mark (join::Mark 1 ok, 2 waits, 3 failed), +4 u16 tenths of a second since the
//               member's channel join   (a member to the authority: a step of its join only it can see; today its standing Member)
//   ---- the record claims (pkp_coop_claims.cpp); none of them is held by the trip window ----
//   RecordClaim +2 u64 the record's key (content << 48 | its sorted index << 32 | its id), +10 u8 how it was queued (claims::Source
//               1 a notice, 2 a poller, 3 a resume), +11 u8 1 for a mode-1 record (0 mode 0), +12 u8 the asker's stage   (a member, for
//               a record it parked; again every 1 s until a RecordVerdict), +13 u32 the sender's world epoch (another: no verdict)
//   RecordVerdict +2 u64 key, +10 u8 verdict (claims::Verdict 1 granted, 2 held by another node, 3 ran on another node, 4 the
//               authority gave the claim up), +11 u8 the node it names (0xff none), +12 u32 the claim's generation (a grant; else 0)
//               (the authority to the asker)
//   RecordEnd   +2 u64 key, +10 u8 how (claims::End 1 it ran there, 2 not run, 3 lost from its slot, 4 not taken: the grant came
//               late), +11 u8 the run's last pc (its slot's pc at its last look there; 0 when it never ran), +12 u32 the sender's world
//               epoch, +16 u32 the claim generation its grant carried (0: none)   (a member, once for each grant it had)
//   RecordEffects +2 u64 the claim's record key, +10 u32 the claim generation, +14 u32 the sender's world epoch, +18 u16 n, then n times:
//               u8 store (stores::Store), u64 key, u32 old, u32 new   (a member to the authority: what its run of the claimed record
//               wrote into the stores of pkp_coop_stores.h, every 2 s while it runs and once before its RecordEnd, 64 a message at
//               most; the authority applies what it has an applier for while the claim is the sender's at that generation)
//   ---- what each node's build can do (pkp_coop_caps.cpp) ----
//   Caps        +2 u32 the sender's bits (caps::kWorldAction ...)   (shared: every node learns every node's). The one optional type:
//               it raised neither kVersion nor the rules, so an older build stays in the session (its channel drops the type with a
//               line) and both sides keep the paths they had, unless both advertise a bit
// Every new type and every layout change raises kVersion and the co-op rules together (pkp_coop.h kCoopRules): the rules are in the
// session's mods fingerprint, so a build with other rules is refused at the join; kVersion alone only drops messages. No type is
// optional (but Caps) and none has an older layout beside it.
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

constexpr uint8_t kVersion = 38;  // 2: StoryStates replaced 1's quest flag sets; 3: StoryDigest, MemberName; 4: EntryPull, EntryDone;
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
                                  // 14: ScenePolled removed (members run no content record);
                                  // 16: ClaimBeat (the talk lock's holders are claims their member beats)
                                  // 17: IntentAck carries its reason, verdict 7 (still waits)
                                  // 18: VoteAsk, VoteOpen, VoteAnswer, VoteResult replaced TravelAsk (the group's own area vote)
                                  // 19: scene routes and owed scenes are lease claims (kinds 3, 4: the member beats its routes)
                                  // 20: FriendAsk +11 is the once-gate byte mask the member derived (was an offset)
                                  // 21: DropRevoke; a member's leave and the host's close are claims (kinds 20, 21) the leaver beats; EntryPull claim (22); copies of up to 128 files (20 is the friendship mask)
                                  // 22: StoryFollow + content, EscortRelease + op, PartyEscorts + owner content, quest and live state (20, 21: other slices)
                                  // 23: TalkAsk + actor id and the asker's Link Play index; SceneHolds + the sender's index and an actor id per key (20-22: other slices)
                                  // 24: BuildRefused (115), LinkHealth (116): a refused build is told to its member; each process reports its place, area and creatures
                                  // 25: friendship gains and talk records are intents (kinds 8-10; FriendAsk and TalkRec messages retired), StageTable answers 'not now' (24: health report)
                                  // 26: JoinStep (100); DropHere (52) and DropWait (54) retired: a member's drop holds nobody (25: intents kinds)
                                  // 27: Warp (125); Purchase and PurchaseLog carry the buyer's cell and stage (26: drop-in)
                                  // 28: intent kinds Ended and Used become one Notice kind replayed through the poster's row (27: member warps)
                                  // 29: RecordClaim (145), RecordVerdict (146), RecordEnd (147): a member runs its own content records under a claim; scene routing (81-83) and lease kinds 3, 4 retired (28: generic notice)
                                  // 30: BuildRefused + the request's cell (a member undoes its refused kit start)
                                  // 31: intent kind 11, a member's story talk (pkp_coop_skits.cpp) (30: refused kit cell)
                                  // 32: StoryRecordBits (35): a member's own bits of a set-only story record reach the authority; record 1's tip id is each process's own (31: story talk intent)
                                  // 33: Intent + u8 n words (kind 12, a member's story order, pkp_coop_orders.cpp) (32: story record bits)
                                  // 34: a save copy (SaveHave, SaveOffer) no longer lists G00/SCSHDAT.BIN: the photo album is each player's own (33: story order words)
                                  // 35: ClaimBeat + u32 word per claim (a record claim's run pc), RecordEnd + u8 last pc (34: album)
                                  // 36: GroupState field 11, the stage states (m_storyStageState) (35: claim run pc)
                                  // 37: world epoch + claim gen (Intent, GroupState, EntryDone, ClaimBeat, RecordClaim, RecordVerdict,
                                  //     RecordEnd: appended), RecordEffects
                                  // 38: GroupState field 12, the home areas (m_stageHistoryVer2 bit 2) (37: world epoch)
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
    StoryRecordBits = 35,
    // ---- friendship (pkp_coop_friendship.cpp); 40 was FriendAsk (now the FriendGain / FriendFlag intents) ----
    FriendState = 41,
    // 42 was TravelAsk (the game's area poll asked of the host), retired at version 17
    // ---- a member's deposit into the story's materials drop (pkp_coop_deposit.cpp) ----
    DepositAsk = 44,
    DepositState = 45,
    // ---- a story follow on a member (pkp_coop_follow.cpp) ----
    StoryFollow = 39,
    // ---- the shared save (pkp_coop_savecopy.cpp); 51 is kept for its next kind of message ----
    SaveHave = 48,
    SaveOffer = 49,
    SaveChunk = 50,
    // 46 was TalkRecArmed (a member's talk record flag; now the TalkArmed intent)
    // ---- a player's leave and the host's close (pkp_coop_drop.cpp); 52 was DropHere and 54 DropWait (the wait for a dropped
    // member), retired by drop-in / drop-out ----
    DropLeaving = 53,
    DropClosing = 55,
    DropRevoke = 99,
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
    // ---- the abilities (pkp_coop_abilities.cpp) ----
    AbilitySet = 90,
    // ---- the claims (pkp_coop_lease.h) ----
    ClaimBeat = 91,
    // ---- the group's vote on an area change (pkp_coop_vote.cpp) ----
    VoteAsk = 92,
    VoteOpen = 93,
    VoteAnswer = 94,
    VoteResult = 95,
    // ---- a member's build the authority refused (pkp_coop_buildstart.cpp): u8 the requester's Link Play index, u8 the gate ----
    BuildRefused = 115,
    // ---- the Link Play health report (pkp_coop_linkhealth.cpp) ----
    LinkHealth = 116,
    // ---- drop-in / drop-out (pkp_coop_join.cpp; 100..104 are this part's) ----
    JoinStep = 100,
    // ---- a record the authority runs for a member: its warp or push, made on that member (pkp_coop_warp.cpp) ----
    Warp = 125,
    // ---- the record claims (pkp_coop_claims.cpp; 145.. this slice's) ----
    RecordClaim = 145,
    RecordVerdict = 146,
    RecordEnd = 147,
    // ---- what each node's build can do (pkp_coop_caps.cpp) ----
    Caps = 160,
    // ---- what a member's claimed record run changed in the authority's stores (pkp_coop_effects.cpp) ----
    RecordEffects = 161,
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

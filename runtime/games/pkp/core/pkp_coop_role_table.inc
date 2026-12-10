// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's role answer table (pkp_coop_role.cpp): the places where the game asks "am I the visitor / the host"
// and a member in a session gets the host's answer. GENERATED: do not edit. Made by modding-docs coop-v2/robustness/tools/
// q11_role_inc.py from the HOST rows of q11-role-answers.tsv there (one decision per role-test site of main, 5616 sites: the census is
// the closed universe, so every site not listed here keeps the game's answer for a named reason). A new row is a HOST decision in that
// TSV (its q11-role-rows.tsv, then q11_gen.py), then this file regenerated; `q11_role_inc.py <checkout> --check` fails on any difference.
//
// Two kinds of row:
//   PKP_ROLE_ROW(ret, getter, word, tag, what)        a call of a role getter
//     ret     main offset of the instruction after the `bl getter` (the guest x30 the call returns to); the midhook runs there, before
//             that instruction, so w0 is still the getter's answer and whatever reads it next reads the host's
//     getter  IsVisitor (0x376c4, GM+0x90 bit 2; the host's answer 0) or IsHost (0xa40bc, GM+0x90 bit 1; the host's answer 1). IsHost
//             is true only for the online host (never offline): a HOST answer on a member gives it online-host-only behaviour, so an
//             IsHost row needs its arm read for that (RE-Q11-Q13 1a)
//   PKP_ROLE_BIT(site, reg, bit, word, tag, what)     an inline read of the session bits: `ldrb wReg, [.., #0x90]` right before site
//     site    main offset of the `tbz / tbnz wReg, #bit` that tests them; the midhook clears bit 2 (the visitor's) or sets bit 1 (the
//             host's) in wReg before the test. Only a site where nothing but that test reads wReg
//   word      the instruction word at the site, checked with every co-op site before the hooks are armed
//   tag       the system, short (shown in the log line the first time the row answers in a session)
//   what      what changes for a member, in player terms
// Never a tail call (`b getter`: it returns to the outer caller, whose x30 is not this site). The instruction before each row is read
// at arming (pkp_coop_role.cpp verify_sites: a warn per row left off, one summary line). Every row needs its `midhook 0x71<site>` line
// in recomp/games/pkp/main.sites. pkp_coop.cpp's site table includes this file too (each row one Site::RoleAnswer midhook).

// ---- TABLE rows ----
PKP_ROLE_ROW(0x7596cc, IsVisitor, 0x37000300u, "effects", "this gimmick plays its type effect when it changes state (fx 0x25 / 0x27 / 0x3e)")
// #1220: a visitor's room entry 0x7b25a0 / exit 0x7b3ca0 send AccessRoom_Request to the host and the room sequence 0x95a608 /
// 0x95b258 waits (no deadline) for the answer (+0x64, -1 until 0x95d120). A member takes the offline / host path; IsHost stays 0,
// so the host-only event 0x13 is not raised. Everything written is the member's own memory (room table R+0x4910).
PKP_ROLE_ROW(0x7b2694, IsVisitor, 0x36000500u, "room", "entering a house / the Center: the room is entered locally (own room table, full entry record), no AccessRoom request to the host and no wait for its answer")
// 0x7b3ca0: the room exit, the same split (the entry's counter +1 is matched by this -1).
PKP_ROLE_ROW(0x7b3db0, IsVisitor, 0x360004c0u, "room", "leaving a house / the Center: the room is left locally (own room table), no AccessRoom request to the host")
PKP_ROLE_ROW(0x7fca2c, IsVisitor, 0x370005a0u, "effects", "the cell effect after a use of this gimmick plays")
PKP_ROLE_ROW(0x7fd1ac, IsVisitor, 0x370005a0u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x7fd6b0, IsVisitor, 0x36000060u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x7fe00c, IsVisitor, 0x370005a0u, "effects", "the cell effect plays (the player cue already ran on both paths)")
PKP_ROLE_ROW(0x7fe450, IsVisitor, 0x360000c0u, "effects", "the end effect plays")
PKP_ROLE_ROW(0x81ce3c, IsVisitor, 0x36001160u, "effects", "the end-of-use effect plays (fx 0x18)")
PKP_ROLE_ROW(0x81d584, IsVisitor, 0x370000c0u, "effects", "this gimmick cell effect plays (fx 0x18)")
PKP_ROLE_ROW(0x81d608, IsVisitor, 0x36000200u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x81d728, IsVisitor, 0x370000c0u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x81d874, IsVisitor, 0x36000540u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x81dce8, IsVisitor, 0x36000320u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x81de30, IsVisitor, 0x36000320u, "effects", "this gimmick cell effect plays")
PKP_ROLE_ROW(0x81f270, IsVisitor, 0x36000120u, "effects", "this gimmick effect plays (fx 0x19), first lookup path")
PKP_ROLE_ROW(0x81f290, IsVisitor, 0x37000100u, "effects", "the same, second lookup path")
// 0x95a608 state 1. State 2 (and its test 0x95a740) is entered only from here, so it is never reached.
PKP_ROLE_ROW(0x95a718, IsVisitor, 0x36000220u, "room", "the room entry goes on to its next step at once (state 3), not to the visitor's wait for the host's answer (state 2)")
// 0x95a608 state 6: with no request +0x64 stays -1, so the visitor arm would skip what a granted visitor runs.
PKP_ROLE_ROW(0x95aa40, IsVisitor, 0x52000008u, "room", "the entry's arrival action plays as for a granted visitor")
// 0x95a608 state 7, the same reason.
PKP_ROLE_ROW(0x95b030, IsVisitor, 0x36000080u, "room", "the entry's arrival steps 0x109d44 / 0xfe20c run, as for a granted visitor")
// 0x95b258 state 0xb. State 0xc (and its test 0x95b434) is entered only from here, so it is never reached.
PKP_ROLE_ROW(0x95b420, IsVisitor, 0x36000180u, "room", "leaving a room goes on at once (state 0xd), not to the visitor's wait for the host's answer (state 0xc)")
PKP_ROLE_ROW(0xab5ad8, IsVisitor, 0x36000200u, "crafting", "with ability 77 off, recipes 0x9a, 0x9c, 0x133 and 0x2a5 can be crafted, not 'cannot craft'")
// #1215: the dex list builders 0xab8c60 (habitats) and 0xab93a0 (creatures) take a visitor-only path that classifies
// entries by the characters gathered from the current world (0xaba5c0, 0xabac00); the host's path reads the dex itself.
PKP_ROLE_ROW(0xab90ac, IsVisitor, 0x360002a0u, "dex", "the habitat list's entries keep the host's state, not the visitor-only 'a required creature is missing' state")
// 0xab93a0: the visitor's three character lists (0xaba5c0 kinds 1..3) stay empty, as on the host.
PKP_ROLE_ROW(0xab959c, IsVisitor, 0x36000240u, "dex", "the creature list is not narrowed to the characters gathered from the current world")
// 0xab93a0: the per-creature state search at 0xab98c8 is skipped, as on the host.
PKP_ROLE_ROW(0xab98a8, IsVisitor, 0x36000300u, "dex", "each creature's list state comes from the host's path, not the visitor-built lists (town residents no longer grey)")
PKP_ROLE_ROW(0xfa9e00, IsVisitor, 0x360000e0u, "requests app", "the tabs of every opened area, not only the current one (type-3 stage, not Cloud Island)")
PKP_ROLE_ROW(0xfaa3d0, IsVisitor, 0xf9000bf3u, "requests app", "the list includes the normal missions and the unique / general requests (first of three inlined copies)")
PKP_ROLE_ROW(0xfaa3e4, IsVisitor, 0xf9000bf3u, "requests app", "the same, second copy")
PKP_ROLE_ROW(0xfaa3f8, IsVisitor, 0xf9000bf3u, "requests app", "the same, third copy")
PKP_ROLE_ROW(0xfab940, IsVisitor, 0x360000e0u, "requests app", "the 'new' badge also scans the normal missions and unique requests")
// #1201: the map / Return Home page (UI class 0xba) picks, online and not host, 0xabe980 (0 for every stage but the current one)
// where the host / offline read 0xabe940 (R+0x6d7775 + stage * 0x34 bit 2, the group record's home areas). IsHost's only
// reader in 0xfbbb6c, 0xfc6c38 and 0xfc74e0 is that pick. A pick becomes the group's vote and move (pkp_coop_travel.cpp).
PKP_ROLE_ROW(0xfbbb94, IsHost, 0x360000c0u, "home", "the map / Return Home page reads the group's per-area home bit (0xabe940), not the live check that is true for the current area alone (0xabe980)")
// 0xfc6c38: the row-selectable test, the same pick.
PKP_ROLE_ROW(0xfc6cc8, IsHost, 0x36000120u, "home", "a Return Home row of another area with a home is selectable, as on the host")
// 0xfc74e0: the list builder; its visitor arm seeds the list with the current stage only (0xfc755c), the host's with 1..4 and
// 0xc (0xfc7b98); 0x168e4 next is the split-screen P2 test.
PKP_ROLE_ROW(0xfc754c, IsVisitor, 0x37000080u, "home", "the Return Home list starts from the main areas (1, 2, 3, 4, 0xc), not from the current area alone")
// 0xfc74e0: the filter loop's pick (0xabe980 / 0xabe940) for each seeded stage.
PKP_ROLE_ROW(0xfc75cc, IsHost, 0x3607ff20u, "home", "each listed area is kept by its home bit, as on the host")

// ---- session-bit rows, after the story-record mirror (pkp_coop_records.cpp, the same build) ----
// The host's path reads the member's own copy of the story records (stage data R+0x972ba0, the town flags R+0x4a27cc), which the
// mirror keeps the authority's; without it these would read stale records. So each row waits for the copy it reads (RE-Q11 1d
// point 3): EffectCommands (record 1, the stage data's story-scene / forced-specialty tables; per area: after each area load until
// the authority's copy is written) or TownFlags (the group record's town flags); the story request 73 rows, the present limit and the
// block grid row read other data and are not gated.
PKP_ROLE_BIT(0x16b70, 8, 2, 0x371002e8u, "story scene", "a creature the story holds in a scene or forced work counts as busy (availability, talk prompt)")
PKP_ROLE_BIT(0x16c44, 8, 2, 0x37100288u, "town flags", "town flag bit 5 of a creature leaves it out of the availability check")
PKP_ROLE_BIT(0x31c84, 8, 2, 0x37100348u, "story scene", "a creature in a story scene is reported as such")
PKP_ROLE_BIT(0x3f650, 8, 2, 0x37100328u, "talk", "talk callbacks 51 / 52 refuse a creature in forced work or a story scene")
PKP_ROLE_BIT(0x3f6e0, 8, 2, 0x37100228u, "talk", "the same callbacks: town flag bit 1 refuses the branch")
PKP_ROLE_BIT(0x3f7a0, 8, 2, 0x37100288u, "town flags", "town flag bit 1 of each creature (talk prompts, a general request read)")
PKP_ROLE_BIT(0x47b9c, 8, 2, 0x37100068u, "specialty", "a story-forced specialty on or off applies (may do its specialty)")
PKP_ROLE_BIT(0x485d8, 8, 2, 0x37100068u, "specialty", "item-making and specialty offers follow the story-forced specialty")
PKP_ROLE_BIT(0x48820, 8, 2, 0x37100428u, "specialty", "a story-forced-off specialty is reported")
PKP_ROLE_BIT(0x49f90, 8, 2, 0x371009a8u, "town flags", "town flag bit 3 (and the per-town rule of creature 0x2c)")
PKP_ROLE_BIT(0x4a028, 8, 2, 0x371004e8u, "town flags", "the same function, the other creature path")
PKP_ROLE_BIT(0x4a0a0, 8, 2, 0x37100128u, "town flags", "the same function, the creature 0x2c fall-through")
PKP_ROLE_BIT(0x4a114, 8, 2, 0x37100288u, "town flags", "town flag bit 3 (talk prompt, daily fill, removal)")
PKP_ROLE_BIT(0x4a808, 8, 2, 0x371004c8u, "interaction", "the interaction-range check refuses a creature in forced work or a story scene")
PKP_ROLE_BIT(0x4a9c0, 8, 2, 0x37100388u, "story scene", "'in a story scene' (talk prompts, availability)")
PKP_ROLE_BIT(0x4a9f0, 8, 2, 0x37100208u, "story scene", "the same, second inlined copy")
PKP_ROLE_BIT(0x4ab5c, 8, 2, 0x37100328u, "interaction", "the interaction check refuses a creature in forced work or a story scene")
PKP_ROLE_BIT(0x51494, 8, 2, 0x37100288u, "story scene", "creature condition 68, in a story scene")
PKP_ROLE_BIT(0x519e4, 8, 2, 0x37100308u, "town flags", "creature condition 76, town flag bit 3")
PKP_ROLE_BIT(0x526a0, 8, 2, 0x371002c8u, "town flags", "creature condition 74, town flag bit 2")
PKP_ROLE_BIT(0x11418c, 8, 2, 0x3717fe08u, "specialty", "the specialty check by creature id follows the story-forced specialty")
PKP_ROLE_BIT(0x13a774, 8, 2, 0x371003a8u, "story scene", "the talk check reads the story-situation entry")
PKP_ROLE_BIT(0x13a834, 8, 2, 0x371002e8u, "story scene", "the same, a second entry")
PKP_ROLE_BIT(0x13a8f4, 8, 2, 0x37100208u, "story scene", "the same, a third entry")
PKP_ROLE_BIT(0x13ae48, 8, 2, 0x37100288u, "story scene", "a creature the story holds back does not walk up to the player")
PKP_ROLE_BIT(0x13af80, 8, 2, 0x37100248u, "story scene", "the story-forced specialty of creature 0x2c (talk prompt)")
PKP_ROLE_BIT(0x13b294, 8, 2, 0x37100068u, "talk", "the present limit: no present the host would refuse")

// ---- talk start: the first talk with a new creature (coop-s3-talkstart) ----
// The talk handler 0x4c024c, outside Cloud Island: on a visitor, a creature with no parents (0x285100 false) of species 0x46 or
// 0x95 returns 0 at once (0x4c03e8..0x4c0474), so the handler never reaches its host / visitor split at 0x4c06d4 (TalkKind) and
// the selector's last stage 0x4c8ba0 offers the visitor's own talk instead (row 35 of its table #960: conditions 0x25 IsVisitor,
// 0x24 no parents, 0x22 online, 0xa4 species 0x46 / 0x95; u16 +2 0xe63). w0 is read by the `tbz` alone; the host's arm 0x4c053c
// reads only what the member has (the actor's own talk record +0x10, 0x332c80 / 0x3bad4c on the member's copy of the friend
// records, the species talk table), as the TalkKind path already does for every other creature.
PKP_ROLE_ROW(0x4c03e4, IsVisitor, 0x36000ac0u, "talk", "the first talk with a new creature of species 0x46 / 0x95 is the host's talk, not the visitor's own one")

// ---- the census's last gates (coop-s7-rows) ----
// 0x4a380(chara): town flag bit 3 (R+0x4a27cc, mirrored) after the resident and Cloud Island tests; its callers 0x4eed90, 0x4f06c0,
// 0x5a2910 and 0x1c91e0 (through 0x284308's tail call) leave a creature out when it is set, as the 0x4a114 row's do. Its stage-start
// caller 0x11915c writes the member's own story bytes R+0x4a2fb7 / +0x4a2f59 / +0x4a2fb8 (not mirrored) when it is set, so those
// three calls keep the visitor's answer (the PKP_ROLE_KEEP rows below).
PKP_ROLE_BIT(0x4a3d0, 8, 2, 0x3717fee8u, "town flags", "town flag bit 3 by creature leaves it out (work, talk and condition checks), as on the host")
// 0x1f0f40(grid, &pos, w2): blocks near a position whose kind has flag bit 1. Talk callback 45 (0x4deb24, w2 = 0) only reads it: a
// block nearby starts talk script 316, none script 321. The replicated block grid is the member's own copy, so the read is the
// world's. Callback 75 (0x498238, w2 = 1) changes every such block (0x1f1200: grid and placed-object calls): a member's local
// change of the world, so that call keeps the visitor's answer (PKP_ROLE_KEEP). The fall-through reloads x8 at once.
PKP_ROLE_BIT(0x1f0f84, 8, 2, 0x371011c8u, "talk", "talk callback 45 sees the blocks near the creature (talk 316 when one is near, not always 321)")
// 0x988fe0(obj, level): a level change of a house this player owns (the owner id at the object's entry vs 0x2fc0bc, the own id
// R+0x13d3a89) posts "Your comfort level is now N!" (message 0xec, 0xa8ec90); in stage 0xc only a visitor does not get it.
// Display only; w0 is read by the `eor` alone.
PKP_ROLE_ROW(0x98906c, IsVisitor, 0x52000008u, "notice", "in stage 0xc the comfort-level notice of a house this player owns shows")
// 0x7fe270 (gimmick class 0x32701a0 slot 103): after a use of types 0x6e / 0x16 the 1 s object timer +0x44 starts, which the class's
// own step (slot 22, 0x7fb894) counts down and slot 87 (0x7fe260) reads. Its sibling uses start the same timer on every process
// (0x7fca24, 0x7fd46c, 0x7fd588, 0x7fd658, no role test); only this one skips a visitor. Local object state, nothing sent.
PKP_ROLE_ROW(0x7fe42c, IsVisitor, 0x37000100u, "gimmicks", "this gimmick's short timer after a use starts, as its siblings' do")
// Unique request 73's state byte R+0x6facfd (R+0x6fabd9 + 73 * 4): pkp_coop_requests.cpp keeps it the group's (taken on, fulfilled,
// done), and the request is a story one. 0x34b20 refuses its creature while the request is 2..4; 0x13aaf4 (creature screen 0xf17d30)
// answers "held by the story" while it is 2 or 3 and the creature's stage record (R+0x972c26 + 0x5f92b4, mirrored) agrees. Both
// only answer no (0x34b20 returns 0 to its callers, 0xf17d30 refuses its action), and the fall-through of each is `bl 0x77ecb0`.
PKP_ROLE_BIT(0x34c68, 8, 2, 0x37100308u, "story request", "the creature of the story request 73 is not free while that request is open")
PKP_ROLE_BIT(0x13ab38, 8, 2, 0x37100548u, "story request", "the creature screen refuses its action for that creature while the request is open")
PKP_ROLE_BIT(0x13aba8, 8, 2, 0x371001c8u, "story request", "the same, the inlined second test")

// ---- the Star Piece swap (coop-s7-starpiece) ----
// Script callback slot 119 0x4a17fc (talk 0x1b3: a creature takes the held Star Piece and gives its item), online, off Cloud Island,
// GM+0x11 bit 0 clear: `bl IsHost` at 0x4a1b6c, then `eor w8, w0, #1` is the flag that queues line 438 ("not a good time") instead
// of the swap. w0 is read by the `eor` alone. The swap's give (slot 27) and receive (slot 28) are the member's own bag; the give's
// friendship reaches the authority by its talk-end apply (0x21c46c, pkp_coop_friendship.cpp). Its parent term: TalkSwapParent.
PKP_ROLE_ROW(0x4a1b70, IsHost, 0x52000008u, "talk", "a creature takes a teammate's Star Piece and gives its item, as for the host")
// The talk handler 0x4c024c, online and outside Cloud Island (census C-68): `orr w8, w25, w0` after `bl IsHost` at 0x4c06d4; w8 bit 0
// clear takes the visitor path 0x4c07e4 (the stub talk kinds 10 / 11), set the host's 0x4c06e0. The talk lock keeps it to one player.
PKP_ROLE_ROW(0x4c06d8, IsHost, 0x2a000328u, "talk", "a teammate gets the character's own talk (quest talks too), not the visitor's stub")

// ---- event setup (census C-63..C-68 stage V2; RE: modding-docs coop-v2/robustness/RE-A4-A5.md A4) ----
// The runner's setup 0x476100, online: both IsHost calls of its host branch. With only the first, the second sends every actor to the
// take with no owner test (0x4774cc): a member would take characters another player holds. On a member the branch asks nothing
// (no RequestCharacterOwnership, no +0x1b10 wait); its owner test reads the member's mirror of the host's bytes, and the ready test
// 0x4774e8 is answered from our claims (pkp_coop_charown.cpp). The setter 0x2af34c and the talk-end walk 0x481350 keep the game's
// answer: a member never broadcasts, and its talk-end entries keep going to the host.
PKP_ROLE_ROW(0x47720c, IsHost, 0x360004a0u, "event setup", "a teammate's event takes the host's branch: no ownership ask, no wait for it")
PKP_ROLE_ROW(0x477264, IsHost, 0x36001340u, "event setup", "the same branch tests each character's owner instead of taking it whoever holds it")

// ---- the campaign creatures' talk test ----
// 0x29d910 (may this creature be talked to; 2 = no), for a creature the area test 0x284660 ties to an event campaign, online and with
// GM+0x11 bit 0 clear: `bl IsHost` at 0x29dcc4, then `tbz w0, #0` sends a non-host to the short test (refused while the creature's
// state is 4). The host's arm reads the campaign history of this process's save (R+0x6cec38 + slot * 6, bit 0), which is the group's
// on a member (pkp_coop_records.cpp record 7), then 0x168e4 / 0x23fb4c. w0 is read by the `tbz` alone.
PKP_ROLE_ROW(0x29dcc8, IsHost, 0x36000420u, "talk", "a campaign creature can be talked to by a teammate when the host could")

// ---- the talk event step's friendship gain (coop-member-talk-gain; RE: modding-docs coop-v2/robustness/RE-MEMBER-WRITES-1201.md 4) ----
// 0x481e2c, after the slot-0x4f event map hit (0xa599e0, events 0x11b / 0x1dd..0x1ee): comp = 0x333f10(&subject); offline (0x207b0) or
// GM+0x11 bit 0 or `bl IsHost` at 0x482214 then `tbnz w0, #0` here all go to 0x482228: 0x286de4(&subject) (the actor's u16 +0x39f2
// below 0x400 or from 0x416), then 0x3a89fc(comp, tuning +0x658, 1). A non-host first needs 0x28538c(comp), record +0x178 (set on Cloud
// Island for a creature acquainted without parents), so a member outside Cloud Island almost never gained. The host's arm is the offline
// one, not online-host-only; w0 is read by the `tbnz` alone (0x48221c and 0x482228 overwrite x0). The member's gain then reaches the
// entry hook 0x3a89fc (pkp_coop_friendship.cpp: a FriendGain intent off Cloud Island). On Cloud Island too: the host skips +0x178 there.
PKP_ROLE_ROW(0x482218, IsHost, 0x37000080u, "friendship", "a teammate's talk event raises friendship with any creature, not only one acquainted without parents (record +0x178)")

// ---- the shop's rows and items (a14-shop) ----
// 0xe85d70(entry), a shop row's state (0 hidden, 1 / 2 shown), for a row whose #70 byte +0x23 bit 1 is clear, off Cloud Island:
// `bl IsVisitor` at 0xe85e08, then `tbz w0, #0` sends the host to state 2 and a visitor to `mov w0, wzr` (hidden). Every row the
// shop lists in the story has bit 1 clear, so a member's shop had no row: the PC menu's shop tile (0xeff7a0, tile 1) needs one row
// from 0xe86494 before its own tests, and stayed grey. The rows with bit 1 set keep the visitor's answer (0xe85e2c).
PKP_ROLE_ROW(0xe85e0c, IsVisitor, 0x36000240u, "shop", "the shop's rows are offered as on the host, and the PC's shop tile lights up")
// 0xe86494 (is row `entry` listed), after 0x64a3f8: `bl IsVisitor` at 0xe8651c, then `tbz w0, #0` skips, for the host, the extra test
// 0x630a34 of the visitor's copy of the host's shop (shop manager + entry * 0x20 + 0x5492, bit 0), which a member never receives.
PKP_ROLE_ROW(0xe86520, IsVisitor, 0x360000a0u, "shop", "a row is listed without the visitor's copy of the host's shop")
// 0x63e3b8 (shop manager, entry) -> the row's item: the row's u16 +8 through 0x9c02e0 (the item's variant, from the tables) for the
// host; a visitor reads its copy of the host's shop instead (manager + entry * 0x20 + 0x5480, bits 0..12), empty on a member. Read
// by the buy screen's count (0xe88568) and the purchase log's names and categories (pkp_coop_purchases.cpp).
PKP_ROLE_ROW(0x63e450, IsVisitor, 0x360001c0u, "shop", "a row's item is the table's, as on the host")

// ---- the area-open gate, after the open-areas record (pkp_coop_records.cpp record 9, the same build) ----
// 0x630fb0(CM, area), is the area open (the shop's rows 0xe86494 / 0xe87424 / 0xe85960 and the challenge lists 0xe52e8c / 0xe53500 /
// 0xe560e0): `bl IsVisitor` at 0x630fc8, then `sub w9, w20, #1` here; w0 is moved to w8 for the `tbnz` that returns a visitor
// "open" for every area 1..31, and ANDed into that answer. The host's arm reads CM + area * 10 + 0x17dde, which the record keeps the
// authority's on a member.
PKP_ROLE_ROW(0x630fcc, IsVisitor, 0x51000689u, "area open", "shop rows and challenges only from the areas the host has opened")

// ---- RE-Q11 1c: the placed building's cell box ----
// 0x9512d8 (a placed building's cell box): `bl IsVisitor` at 0x95137c, then `tbz w24, #0` here (w0 read by the `tbnz w0` at
// 0x951384 alone; both later paths overwrite x0 at 0x951418 / 0x95142c). The host arm only reads the effect-command record
// (R+0x972ba0 +0x30..+0x3b through 0x5f91b4 / 0x5f915c) and writes the out box; record 1 of pkp_coop_records.cpp keeps it the
// authority's on a member, so the row waits for it. Callers 0x15190, 0x12a6f8, 0x377008, 0x377a98, 0x378580 (habitat, placement area).
PKP_ROLE_ROW(0x951380, IsVisitor, 0x36000458u, "habitat box", "a placed building's area is widened by its effect, as on the host")

// ---- challenge counts (census A-068) ----
// The role census names exactly two challenge handlers that never count a member's action (ROLE-CENSUS "Challenge progress"); the
// nine others run on the host for it. 0x6438c0(CM, count), "buy items" (goal type 0x29), callers the shop's buy 0xe88868 on the
// buyer's process and the host's request case 0x21f38c: off Cloud Island `bl IsVisitor; tbnz w0, #0` (0x643934 / here) returns before
// the pending add 0x54fd60, the same add the host makes for its own buy; a member's pending adds reach the host by the manager's
// frame (0x631020 -> 0x633150, RequestChallengeProgress), so the host answer counts the buy once. The other one, habitat detection
// 0x958500, writes the history into the own save on its host arm (0x9536a4 / 0x77cb40): RUN-ON-AUTHORITY, not a row.
PKP_ROLE_ROW(0x643938, IsVisitor, 0x37001220u, "challenges", "a teammate's buy off Cloud Island counts for the town challenge 'buy items'")

// ---- the contents notices a member's own scheduler takes (slice R14, pkp_coop_claims.h) ----
// Three posters return at the visitor test before they write the notice block and call the notifier 0x1353a0: 0x1355ec "talked
// to" (kind 1), 0x135ed8 "a move hits a creature" (kind 19) and 0x1363dc (kind 26). Each reads GM+0x90 into w8 right before the
// test, and the fall-through goes on to the poster's own tests and a `bl`. With the host's answer the member's own notice reaches
// its own scheduler, whose records it queues run under the record claims (they used to be intents posted on the authority).
PKP_ROLE_BIT(0x135630, 8, 2, 0x371003a8u, "contents notice", "talking to a creature is this player's own contents notice (kind 1)")
PKP_ROLE_BIT(0x135f28, 8, 2, 0x37100068u, "contents notice", "a move hitting a creature is this player's own contents notice (kind 19)")
PKP_ROLE_BIT(0x136420, 8, 2, 0x37100388u, "contents notice", "this player's own contents notice of kind 26")

#ifdef PKP_ROLE_READY
// PKP_ROLE_READY(site, what): the row at site answers as the host only once the member's copy of what the host's answer reads exists
// (pkp_coop_role.cpp ready()): until then the game's own answer stands. A row not listed is always ready. what is a `Ready` enumerator.
PKP_ROLE_READY(0xfbbb94, HomeAreas)
PKP_ROLE_READY(0xfc6cc8, HomeAreas)
PKP_ROLE_READY(0xfc754c, HomeAreas)
PKP_ROLE_READY(0xfc75cc, HomeAreas)
PKP_ROLE_READY(0x16b70, EffectCommands)
PKP_ROLE_READY(0x16c44, TownFlags)
PKP_ROLE_READY(0x31c84, EffectCommands)
PKP_ROLE_READY(0x3f650, EffectCommands)
PKP_ROLE_READY(0x3f6e0, TownFlags)
PKP_ROLE_READY(0x3f7a0, TownFlags)
PKP_ROLE_READY(0x47b9c, EffectCommands)
PKP_ROLE_READY(0x485d8, EffectCommands)
PKP_ROLE_READY(0x48820, EffectCommands)
PKP_ROLE_READY(0x49f90, TownFlags)
PKP_ROLE_READY(0x4a028, TownFlags)
PKP_ROLE_READY(0x4a0a0, TownFlags)
PKP_ROLE_READY(0x4a114, TownFlags)
PKP_ROLE_READY(0x4a808, EffectCommands)
PKP_ROLE_READY(0x4a9c0, EffectCommands)
PKP_ROLE_READY(0x4a9f0, EffectCommands)
PKP_ROLE_READY(0x4ab5c, EffectCommands)
PKP_ROLE_READY(0x51494, EffectCommands)
PKP_ROLE_READY(0x519e4, TownFlags)
PKP_ROLE_READY(0x526a0, TownFlags)
PKP_ROLE_READY(0x11418c, EffectCommands)
PKP_ROLE_READY(0x13a774, EffectCommands)
PKP_ROLE_READY(0x13a834, EffectCommands)
PKP_ROLE_READY(0x13a8f4, EffectCommands)
PKP_ROLE_READY(0x13ae48, EffectCommands)
PKP_ROLE_READY(0x13af80, EffectCommands)
PKP_ROLE_READY(0x4a3d0, TownFlags)
PKP_ROLE_READY(0xe85e0c, ShopRows)
PKP_ROLE_READY(0xe86520, ShopRows)
PKP_ROLE_READY(0x63e450, ShopRows)
PKP_ROLE_READY(0x630fcc, OpenAreas)
PKP_ROLE_READY(0x951380, EffectCommands)
#endif
#ifdef PKP_ROLE_KEEP
// PKP_ROLE_KEEP(site, fn, from, why): at the row at site (in the function fn), when fn's frame record (x29 + 8, the caller's x30;
// fn sets x29 before the row on every path) is main + from, the row keeps the game's answer. from - 4 is checked to be `bl fn`.
PKP_ROLE_KEEP(0x4a3d0, 0x4a380, 0x119250, "stage start, creature 0xdb: writes the own R+0x4a2fb7")
PKP_ROLE_KEEP(0x4a3d0, 0x4a380, 0x1192b0, "stage start, creature 0x7d: writes the own R+0x4a2f59")
PKP_ROLE_KEEP(0x4a3d0, 0x4a380, 0x119310, "stage start, creature 0xdc: writes the own R+0x4a2fb8")
PKP_ROLE_KEEP(0x1f0f84, 0x1f0f40, 0x49832c, "talk callback 75 changes the blocks it finds")
#endif

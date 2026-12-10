// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the co-op hook sites (pkp_coop.cpp, included at the table): one row per site, its address, the instruction the hook
// expects there and the Site that says which part of co-op owns it. The Site enumerators are commented in pkp_coop.cpp.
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
    // ---- the party identity (pkp_coop_party_self.cpp): a midhook per compare row, an entry hook per function row ----
#define PKP_PARTY_SELF(site, slo, shi, olo, ohi, word, tag, what) {{site, word, false}, Site::PartySelf},
#define PKP_PARTY_SELF_GROUP(site, slo, shi, olo, ohi, row_reg, data_off, word, tag, what) {{site, word, false}, Site::PartySelf},
#define PKP_PARTY_SELF_FN(entry, id_reg, word, tag, what) {{entry, word, true}, Site::PartySelfFn},
#define PKP_PARTY_SELF_CALL(site, cls, what)
#include "core/pkp_coop_party_self_table.inc"
#undef PKP_PARTY_SELF_CALL
#undef PKP_PARTY_SELF_FN
#undef PKP_PARTY_SELF_GROUP
#undef PKP_PARTY_SELF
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
    {{0x85eae0, 0x36000b20u, false}, Site::KitUse},          // tbz w0, #0, 0x85ec44 (classes 0x327cf68 / 0x327d8d8 / 0x327e248):
                                                             // the kit use's line (builddone), then the same give-back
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
    // the history census lines (pkp_coop_census.cpp)
    {{0x8739f8, kPacibsp, true}, Site::Census},              // building vt+0x4b8 (0x327cf68 / 0x327e248): state 0xa
    {{0x85ec8c, kPacibsp, true}, Site::BuildComplete},       // building vt+0x4b8 (0x327d8d8): state 0xc (census, then worldaction)
    {{0x862ee0, kPacibsp, true}, Site::Census},              // building vt+0x428: the state apply (obj, state, force, sender)
    {{0x1f21b8, kPacibsp, true}, Site::Census},              // m_cropHistory's writer
    {{0x9a8fc8, kPacibsp, true}, Site::Census},              // the honey gift claim (species, option index)
    // a member's take-out of its Ordered Items and Gifts (pkp_coop_takeout.cpp)
    {{0x2eea74, 0x12000003u, false}, Site::TakeoutStore},    // and w3, w0, #0x1 (w0 = IsVisitor's answer, w21 = the container kind)
    // a member's deposit into the story's materials drop (pkp_coop_deposit.cpp)
    {{0x5b1c84, kPacibsp, true}, Site::DepositStore},
    {{0x7e693c, 0x36001ac0u, false}, Site::DepositConfirm},  // tbz w0, #0, 0x7e6c94 (w0 = 0xa94bbc's confirm flag, x19 the gimmick)
    // a member's building kit start (pkp_coop_buildstart.cpp)
    {{0x8603dc, 0x12001c28u, true}, Site::BuildStart},       // and w8, w1, #0xff (vt+0x4e0 of class 0x327cf68)
    {{0x86bc20, kPacibsp, true}, Site::BuildStart},          // the requirement check
    {{0x86322c, 0xd63f0100u, false}, Site::BuildCommit},     // blr x8 (SetBuildState, x0 = the kit; builddone, then buildstart)
    // a member's world actions (pkp_coop_worldaction.cpp)
    {{0x43e7d8, kPacibsp, true}, Site::BuildConfirm},        // script command 0x4e (x0 = the script context; returns 0)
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
    {{0x287940, 0x12001e89u, false}, Site::ContainerPick},   // and w9, w20, #0xff (w20 = type, w22 = owner index, w8 = record +0x178)
    // ---- co-op stage mode (pkp_coop_stage.cpp): one midhook per row (after its `bl 0x77ecb0`), the save and area-load points ----
#define PKP_STAGE_ROW(ret, word, family, what) {{ret, word, false}, Site::StageAnswer},
#define PKP_STAGE_RESET(ret, word, family, reg, what) {{ret, word, false}, Site::StageAnswer},
#include "core/pkp_coop_stage_table.inc"
#undef PKP_STAGE_RESET
#undef PKP_STAGE_ROW
    {{layout::kPreSave, kPacibsp, true}, Site::StagePresave},
    {{layout::kLoadJob, kPacibsp, true}, Site::StageLoadJob},      // x1 = &GM+0x18, w2 = the load's mode
    {{layout::kLoadFixup, kPacibsp, true}, Site::StageLoadFixup},
    {{layout::kArrivalEvent, 0x12800003u, false}, Site::ArrivalEvent},   // mov w3, #-1 (w1 = the arrival event, before bl 0x2400e0)
    {{layout::kTripAct, kPacibsp, true}, Site::TripAct},
    {{layout::kStageData, kPacibsp, true}, Site::StageData},
    {{layout::kPlayStart, kPacibsp, true}, Site::PlayStart},
    {{0x5373b8, kPacibsp, true}, Site::SelfCut},
};

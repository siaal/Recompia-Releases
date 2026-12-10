// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op intents' kinds (pkp_coop_intents_internal.h): what each kind is (its area and moment), who applies
// it, and rule 2's "a newer one replaces it". The queues are pkp_coop_intents.cpp.
#include "core/pkp_coop_intents_internal.h"

namespace nxrt::games::pkp::coop::intents {

namespace {

constexpr Row kRows[] = {
    {Kind::Fed, "fed", true, Moment::Scheduler, true, actor::Why::Notice, &feed::valid_intent, &feed::apply_intent, nullptr},
    {Kind::Newcomer, "first talk", true, Moment::World, true, actor::Why::Talk, &newcomer::valid_intent, &newcomer::apply_intent,
     nullptr},
    {Kind::QuestAsk, "quest ask", false, Moment::Any, false, actor::Why::QuestAsk, &quests::valid_intent, &quests::apply_intent,
     nullptr},
    // Not by area: the close it waits for runs wherever the authority is, and its creature's world part waits in requests.
    {Kind::Outcome, "request outcome", false, Moment::World, false, actor::Why::Outcome, &outcomes::valid_intent,
     &outcomes::apply_intent, &outcomes::receive_intent},
    // By area: its creature's actor handle is the world's where the gain was made (rule 3 then waits for the creature).
    {Kind::FriendGain, "friendship gain", true, Moment::Any, false, actor::Why::Shared, &friendship::valid_intent,
     &friendship::apply_intent, nullptr},
    {Kind::FriendFlag, "friendship flag", false, Moment::Any, false, actor::Why::Shared, &friendship::valid_intent,
     &friendship::apply_intent, nullptr},
    {Kind::TalkArmed, "talk record armed", false, Moment::Any, false, actor::Why::Shared, &talkrec::valid_intent,
     &talkrec::apply_intent, nullptr},
    // Not by area: the talk records are the save's, not a stage's (the professor's, stage data, waits in its apply). World: the
    // setter refreshes the professor's talk mark through his actor.
    {Kind::StorySkit, "story talk", false, Moment::World, false, actor::Why::Shared, &skits::valid_intent, &skits::apply_intent,
     nullptr},
    // By area: the character it orders is the stage's (rule 3 then waits for it). After the talk: a creature the member talks to is
    // given to that member's talk (its owner byte), and no process runs its AI until the talk ends. World: the order releases and
    // places the creature through the game's own calls.
    {Kind::StoryOrder, "story order", true, Moment::World, true, actor::Why::Run, &orders::valid_intent, &orders::apply_intent,
     nullptr},
    // By area: its target is the stage's (a building; rule 3 then waits for it). World: the apply changes a build state and posts
    // the game's own notice. Not after the talk: the target is no creature a talk holds.
    {Kind::WorldAction, "world action", true, Moment::World, false, actor::Why::Notice, &worldaction::valid_intent,
     &worldaction::apply_intent, nullptr},
};

}  // namespace

const Row* row_of(Kind kind) {
    for (const Row& r : kRows)
        if (r.kind == kind) return &r;
    return nullptr;
}

const char* name_of(Kind kind) {
    const Row* r = row_of(kind);
    return r ? r->name : "?";
}

// Rule 2: b replaces a (a waits, b is newer).
bool same_target(const Intent& a, const Intent& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
    case Kind::Fed:
    case Kind::FriendGain:
    case Kind::StorySkit:
    case Kind::StoryOrder: return false;   // each counts (a story talk or order: each is one step over the one before)
    case Kind::Newcomer: return (a.a >> 16) == (b.a >> 16);
    case Kind::QuestAsk: return a.origin == b.origin && a.a == b.a;
    case Kind::Outcome: return a.a == b.a;
    case Kind::WorldAction: return false;   // each is its own (an equal one not sent yet is folded at add)
    case Kind::FriendFlag:
    case Kind::TalkArmed: return a.a == b.a && a.b == b.b;
    }
    return false;
}

}  // namespace nxrt::games::pkp::coop::intents

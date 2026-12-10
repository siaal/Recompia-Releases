// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's registry of parts (pkp_coop_parts.h): the table and its fan-outs.
//
// The table is in tick order: that order is the frame's (steps after the story, the abilities' fix-ups after the group record,
// the scene routes after the contents scenes, the claims right after the channel's drain, the entry first in the frame head). The
// member and session fan-outs follow the same order. Before the registry they had their own hand-written orders (pkp_coop_link.cpp);
// what moved against each other, read for this table: the join row is first since slice DD (its leave summary counts what the rows
// below then end; its join look is before any of them takes something for the joiner), then the lease and refuse hooks (a refusal said by a later hook counts
// in the new session; the claims end before any part clears); the entry's session hook stays right after them; the intents', the
// notices', the member hold's and the group's session hooks only clear or log their own state (the group reads link's standing,
// which the channel has already set), so their place against the others does not matter; the member hooks of the leases, entry,
// travel and the bags now run before the talk lock's and the gimmicks' (a leaver's talk claim is given up by the lease registry
// either way; talk's own leave hook only clears its copy when the leaver was the authority); of the self member hooks, scenes' now
// runs before the save copy's and the drop's (each clears only its own state).
#include "core/pkp_coop_parts.h"

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_census.h"
#include "core/pkp_coop_charown.h"
#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_hooks_census.h"
#include "core/pkp_coop_join.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_effects.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_fadeout.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_linkhealth.h"
#include "core/pkp_coop_minigame.h"
#include "core/pkp_coop_oob.h"
#include "core/pkp_coop_polls.h"
#include "core/pkp_coop_vote.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_journal.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <type_traits>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::parts {

namespace {

constexpr const char* kTag = "pkp";

// How a part's state ends with this process's session (no zero value: a row that does not say does not build).
enum class Clears : uint8_t {
    Hook = 1,   // its session hook clears it
    Member,     // its member hook takes this process's own join and leave (self), before the session fan-out
    Tick,       // its own tick drops the state whenever it finds this process out of a session (read for this table)
    Nothing,    // it keeps nothing a session owns
    Unread,     // not read for a session yet: it relies on its own tick and hooks; named at every session change
};

// Whether a part's tick runs inside this process's trip window (pkp_coop_entry.cpp: from its trip filing to its next stage play
// start). Its save block is reset and reloaded then: a part that would apply into it or send from it waits the window out.
enum class Trip : uint8_t {
    Waits = 1,   // skipped inside the window
    Runs,        // control that must flow during a load, or a part that checks the window itself
};

struct Part {
    const char* name;
    Clears clears;
    void (*session)(bool joined, bool authority);   // Clears::Hook only
    void (*member)(const Member& e);                // optional
    void (*send_whole)(int node);                   // optional: a member pulled the group's state
    bool (*whole_due)();                            // optional (needs send_whole): that whole send has not gone out yet
    void (*tick)(::Ctx* c, bool in_game);           // optional: once a frame
    Trip trip;
};

// The parts' own signatures, adapted to the table's (exact types: a pointer would convert to a bool argument).
template <auto F>
void tick_of(::Ctx* c, bool in_game) {
    using T = decltype(F);
    if constexpr (std::is_same_v<T, void (*)(::Ctx*, bool)>) F(c, in_game);
    else if constexpr (std::is_same_v<T, void (*)(::Ctx*)>) F(c);
    else if constexpr (std::is_same_v<T, void (*)(bool)>) F(in_game);
    else {
        static_assert(std::is_same_v<T, void (*)()>, "a tick the registry does not know");
        F();
    }
}

template <auto F>
void session_of(bool joined, bool authority) {
    using T = decltype(F);
    if constexpr (std::is_same_v<T, void (*)(bool, bool)>) F(joined, authority);
    else if constexpr (std::is_same_v<T, void (*)(bool)>) F(joined);
    else {
        static_assert(std::is_same_v<T, void (*)()>, "a session hook the registry does not know");
        F();
    }
}

template <auto F>
void whole_of(int node) {
    using T = decltype(F);
    if constexpr (std::is_same_v<T, void (*)(int)>) F(node);
    else {
        static_assert(std::is_same_v<T, void (*)()>, "a whole send the registry does not know");
        F();
    }
}

constexpr Part kParts[] = {
    // Drop-in / drop-out: first, so a leaver's summary counts its claims, escorts, routes and vote before the parts below take it
    // out, and a joiner's slate is looked at before any part takes something for it. Its tick tells a member's standing.
    {.name = "join", .clears = Clears::Hook, .session = &session_of<&join::on_session_change>, .member = &join::on_member,
     .tick = &tick_of<&join::tick>, .trip = Trip::Runs},
    // what each node's build can do: early, so a joiner's bits are shared before it can need them; runs in the window (no save memory)
    {.name = "caps", .clears = Clears::Hook, .session = &session_of<&caps::on_session_change>,
     .member = [](const Member& e) { if (!e.self) caps::on_member(e.node, e.joined); },
     .tick = &tick_of<&caps::tick>, .trip = Trip::Runs},
    // The claims and the refusals: right after the channel's drain, so this frame's beats count before a claim is looked at.
    {.name = "lease", .clears = Clears::Hook, .session = &session_of<&lease::on_session_change>,
     .member = [](const Member& e) { if (!e.self) lease::on_member(e.node, e.joined); },   // a leaver's claims are given up at once
     .tick = &tick_of<&lease::tick>, .trip = Trip::Runs},
    {.name = "refuse", .clears = Clears::Hook, .session = &session_of<&refuse::on_session_change>, .tick = &tick_of<&refuse::tick>,
     .trip = Trip::Runs},
    // The entry ticks in the frame head (pkp_coop.cpp): it opens and closes the trip window the ticks below are skipped in.
    {.name = "entry", .clears = Clears::Hook, .session = &session_of<&entry::on_session_change>,
     .member = [](const Member& e) { if (!e.self && !e.joined) entry::on_member_left(e.node); },   // its pull is not answered
     .trip = Trip::Runs},
    {.name = "epoch", .clears = Clears::Hook, .session = &session_of<&epoch::on_session_change>, .trip = Trip::Runs},
    {.name = "story", .clears = Clears::Hook, .session = &session_of<&story::on_session_change>,
     .send_whole = &whole_of<&story::send_whole>, .whole_due = &story::whole_due, .tick = &tick_of<&story::tick>, .trip = Trip::Waits},
    // after the story: a member takes the states its messages brought this frame
    {.name = "steps", .clears = Clears::Hook, .session = &session_of<&steps::on_session_change>, .tick = &tick_of<&steps::tick>,
     .trip = Trip::Waits},
    {.name = "quests", .clears = Clears::Hook, .session = &session_of<&quests::on_session_change>, .trip = Trip::Runs},
    {.name = "requests", .clears = Clears::Hook, .session = &session_of<&requests::on_session_change>,
     .send_whole = &whole_of<&requests::send_whole>, .whole_due = &requests::whole_due, .tick = &tick_of<&requests::tick>,
     .trip = Trip::Waits},
    {.name = "mud", .clears = Clears::Tick, .tick = &tick_of<&mud::tick>, .trip = Trip::Runs},   // its state is the authority's only
    {.name = "recipes", .clears = Clears::Hook, .session = &session_of<&recipes::on_session_change>,
     .send_whole = &whole_of<&recipes::send_whole>, .whole_due = &recipes::whole_due, .tick = &tick_of<&recipes::tick>,
     .trip = Trip::Waits},
    {.name = "events", .clears = Clears::Hook, .session = &session_of<&events::on_session_change>,
     .send_whole = &whole_of<&events::send_whole>, .whole_due = &events::whole_due, .tick = &tick_of<&events::tick>,
     .trip = Trip::Waits},
    {.name = "discovery", .clears = Clears::Hook, .session = &session_of<&discovery::on_session_change>,
     .send_whole = &whole_of<&discovery::send_whole>, .whole_due = &discovery::whole_due, .tick = &tick_of<&discovery::tick>,
     .trip = Trip::Waits},
    {.name = "unlocks", .clears = Clears::Hook, .session = &session_of<&unlocks::on_session_change>,
     .send_whole = &whole_of<&unlocks::send_whole>, .whole_due = &unlocks::whole_due, .tick = &tick_of<&unlocks::tick>,
     .trip = Trip::Waits},
    {.name = "tutorials", .clears = Clears::Hook, .session = &session_of<&tutorials::on_session_change>,
     .send_whole = &whole_of<&tutorials::send_whole>, .whole_due = &tutorials::whole_due, .tick = &tick_of<&tutorials::tick>,
     .trip = Trip::Waits},
    {.name = "hints", .clears = Clears::Hook, .session = &session_of<&hints::on_session_change>,
     .send_whole = &whole_of<&hints::send_whole>, .whole_due = &hints::whole_due, .tick = &tick_of<&hints::tick>,
     .trip = Trip::Waits},
    // its own ask at a session change (not a whole send at a pull); not read for the window yet
    {.name = "purchases", .clears = Clears::Hook, .session = &session_of<&purchases::on_session_change>,
     .tick = &tick_of<&purchases::tick>, .trip = Trip::Runs},
    {.name = "stock", .clears = Clears::Hook, .session = &session_of<&stock::on_session_change>,
     .send_whole = &whole_of<&stock::send_whole>, .whole_due = &stock::whole_due, .tick = &tick_of<&stock::tick>,
     .trip = Trip::Waits},
    {.name = "shoprows", .clears = Clears::Hook, .session = &session_of<&shoprows::on_session_change>,
     .send_whole = &whole_of<&shoprows::send_whole>, .whole_due = &shoprows::whole_due, .tick = &tick_of<&shoprows::tick>,
     .trip = Trip::Waits},
    {.name = "pclock", .clears = Clears::Hook, .session = &session_of<&pclock::on_session_change>, .tick = &tick_of<&pclock::tick>, .trip = Trip::Runs},
    {.name = "money", .clears = Clears::Hook, .session = &session_of<&money::on_session_change>,
     .send_whole = &whole_of<&money::send_whole>, .whole_due = &money::whole_due, .tick = &tick_of<&money::tick>,
     .trip = Trip::Waits},
    // the bag records: applied by its own tick, inside the window too
    {.name = "bags", .clears = Clears::Unread,
     .member = [](const Member& e) { if (!e.self && e.joined) bags::on_member_joined(e.node); }, .tick = &tick_of<&bags::tick>,
     .trip = Trip::Runs},
    {.name = "talk", .clears = Clears::Member,
     .member = [](const Member& e) { talk::on_member(e.ctx, e.node, e.joined, e.authority, e.self); }, .tick = &tick_of<&talk::tick>,
     .trip = Trip::Runs},
    // the state-9 workers' talk lists sent again at a member's entry: the authority's world must be loaded, so not in its window
    {.name = "confirmtalk", .clears = Clears::Hook, .session = &session_of<&confirmtalk::on_session_change>,
     .send_whole = &whole_of<&confirmtalk::send_whole>, .whole_due = &confirmtalk::whole_due, .tick = &tick_of<&confirmtalk::tick>,
     .trip = Trip::Waits},
    {.name = "gimmicks", .clears = Clears::Tick,   // its orphan sweep stops out of a session
     .member = [](const Member& e) { gimmicks::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&gimmicks::tick>, .trip = Trip::Runs},
    // the vote ticks before travel: a vote's end this frame reaches the held script and the departure at once
    {.name = "vote", .clears = Clears::Hook, .session = &session_of<&vote::on_session_change>,   // a held script gets its answer
     .tick = &tick_of<&vote::tick>, .trip = Trip::Runs},
    {.name = "travel", .clears = Clears::Unread, .tick = &tick_of<&travel::tick>, .trip = Trip::Runs},
    // the member records are logged; a leaver is out of an open game poll (kinds 2..5)
    {.name = "polls", .clears = Clears::Unread, .member = [](const Member& e) { if (!e.self) polls::on_member(e.node, e.joined); },
     .tick = &tick_of<&polls::tick>, .trip = Trip::Runs},
    // the minigame state's changes, logged (Zorua's hide-and-seek: a kind 4 poll's game)
    {.name = "minigame", .clears = Clears::Tick, .tick = &tick_of<&minigame::tick>, .trip = Trip::Runs},
    {.name = "catchup", .clears = Clears::Unread, .tick = &tick_of<&catchup::tick>, .trip = Trip::Waits},
    {.name = "linkqueue", .clears = Clears::Unread, .tick = &tick_of<&linkqueue::tick>, .trip = Trip::Runs},
    // names: its own sends at a session change and at another's join (not a whole send at a pull)
    {.name = "notice", .clears = Clears::Hook, .session = &session_of<&notice::on_session_change>,
     .member = [](const Member& e) { if (!e.self && e.joined) notice::on_member_joined(); }, .tick = &tick_of<&notice::tick>,
     .trip = Trip::Runs},
    // a member's waiting notices are dropped whenever it is not a member
    {.name = "placement", .clears = Clears::Tick, .tick = &tick_of<&placement::tick>, .trip = Trip::Runs},
    // a member's asks for the world items its player reaches: dropped whenever it is not a member; never while the area loads
    {.name = "ground", .clears = Clears::Tick, .tick = &tick_of<&ground::tick>, .trip = Trip::Waits},
    {.name = "scenes", .clears = Clears::Member, .member = [](const Member& e) { scenes::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&scenes::tick>, .trip = Trip::Runs},
    // the game's owner bytes from the talk and scene claims: written by the authority outside its trip window (its actors reload)
    {.name = "charown", .clears = Clears::Member, .member = [](const Member& e) { charown::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&charown::tick>, .trip = Trip::Waits},
    {.name = "contents", .clears = Clears::Unread, .tick = &tick_of<&contents::tick>, .trip = Trip::Runs},
    // after the contents' retry (a scene it starts this frame is an event the fade watch sees); its tick drops its watch outside a
    // session and checks the trip window itself (a load's own fade is not its business)
    {.name = "fadeout", .clears = Clears::Tick, .tick = &tick_of<&fadeout::tick>, .trip = Trip::Runs},
    {.name = "trace", .clears = Clears::Unread, .tick = &tick_of<&trace::tick>, .trip = Trip::Runs},
    // the Link Play health lines: after the parts whose counts they read this frame
    {.name = "linkhealth", .clears = Clears::Hook, .session = &session_of<&linkhealth::on_session_change>,
     .tick = &tick_of<&linkhealth::tick>, .trip = Trip::Runs},
    {.name = "digest", .clears = Clears::Hook, .session = &session_of<&digest::on_session_change>, .tick = &tick_of<&digest::tick>,
     .trip = Trip::Waits},
    {.name = "fields", .clears = Clears::Hook, .session = &session_of<&fields::on_session_change>, .tick = &tick_of<&fields::tick>,
     .trip = Trip::Waits},
    {.name = "records", .clears = Clears::Hook, .session = &session_of<&records::on_session_change>,
     .send_whole = &whole_of<&records::send_whole>, .whole_due = &records::whole_due, .tick = &tick_of<&records::tick>,
     .trip = Trip::Waits},
    {.name = "group", .clears = Clears::Hook, .session = &session_of<&group::on_session_change>,
     .send_whole = &whole_of<&group::send_whole>, .whole_due = &group::whole_due, .tick = &tick_of<&group::tick>,
     .trip = Trip::Waits},
    // after the group record: the fix-ups of what it wrote this frame
    {.name = "abilities", .clears = Clears::Hook, .session = &session_of<&abilities::on_session_change>,
     .tick = &tick_of<&abilities::tick>, .trip = Trip::Waits},
    // the group record's level-up cues: played at its next tick
    {.name = "levels", .clears = Clears::Nothing, .tick = &tick_of<&levels::tick>, .trip = Trip::Waits},
    {.name = "storyflags", .clears = Clears::Hook, .session = &session_of<&storyflags::on_session_change>,
     .tick = &tick_of<&storyflags::tick>, .trip = Trip::Waits},
    {.name = "skits", .clears = Clears::Hook, .session = &session_of<&skits::on_session_change>,
     .send_whole = &whole_of<&skits::send_whole>, .whole_due = &skits::whole_due, .tick = &tick_of<&skits::tick>,
     .trip = Trip::Waits},
    {.name = "answers", .clears = Clears::Unread, .tick = &tick_of<&answers::tick>, .trip = Trip::Runs},
    {.name = "party", .clears = Clears::Unread, .tick = &tick_of<&party::tick>, .trip = Trip::Runs},
    {.name = "partyself", .clears = Clears::Unread, .tick = &tick_of<&party::self_tick>, .trip = Trip::Runs},
    // the bags' sums (pkp_coop_party_bags.cpp): its tick forgets the table out of a session
    {.name = "partybags", .clears = Clears::Tick,
     .member = [](const Member& e) { if (!e.self) party::on_member_change(e.node, e.joined); },
     .send_whole = &whole_of<&party::bags_send_whole>, .whole_due = &party::bags_whole_due, .tick = &tick_of<&party::bags_tick>,
     .trip = Trip::Runs},
    // its whole send goes to the pulling node at once: nothing owed after
    {.name = "friendship", .clears = Clears::Unread, .send_whole = &whole_of<&friendship::send_whole>,
     .tick = &tick_of<&friendship::tick>, .trip = Trip::Waits},
    // a member's intents and the authority's apply of them: nothing is applied or acknowledged in the window
    {.name = "intents", .clears = Clears::Hook, .session = &session_of<&intents::on_session_change>,
     .member = [](const Member& e) { if (!e.self) intents::on_member_change(e.node, e.joined); },
     .tick = &tick_of<&intents::tick>, .trip = Trip::Waits},
    // its notice waits out the trip window itself and then for intents::post_block
    {.name = "builddone", .clears = Clears::Hook, .session = &session_of<&builddone::on_session_change>,
     .tick = &tick_of<&builddone::tick>, .trip = Trip::Runs},
    // a member's captures in flight (their intents are the intents'): only forgotten at a session change
    {.name = "worldaction", .clears = Clears::Hook, .session = &session_of<&worldaction::on_session_change>,
     .trip = Trip::Runs},
    // every frame: it sees the area entry's edge, and checks entry::in_trip itself
    {.name = "repairs", .clears = Clears::Hook, .session = &session_of<&repairs::on_session_change>,
     .tick = &tick_of<&repairs::tick>, .trip = Trip::Runs},
    // every frame: it sees the area entry's edge, and checks entry::in_trip itself
    {.name = "reconcile", .clears = Clears::Hook, .session = &session_of<&reconcile::on_session_change>,
     .tick = &tick_of<&reconcile::tick>, .trip = Trip::Runs},
    // the actor: the running record is let go once a frame; a leaver's tags and credits go; nothing of it outlives a session
    {.name = "actor", .clears = Clears::Hook, .session = &session_of<&actor::on_session_change>,
     .member = [](const Member& e) { if (!e.self) actor::on_member(e.node, e.joined); }, .tick = &tick_of<&actor::tick>,
     .trip = Trip::Runs},
    // the record claims: after the actor (its tags of this frame's queues are read); its tick inserts and spends outside the trip
    // window itself, and releases the held records after a session ends
    {.name = "claims", .clears = Clears::Hook, .session = &session_of<&claims::on_session_change>,
     .member = [](const Member& e) { if (!e.self) claims::on_member(e.node, e.joined); }, .tick = &tick_of<&claims::tick>,
     .trip = Trip::Runs},
    {.name = "memberhold", .clears = Clears::Hook, .session = &session_of<&memberhold::on_session_change>,
     .tick = &tick_of<&memberhold::tick>, .trip = Trip::Runs},
    // log lines only (its redirect is a midhook): compares outside the trip window, while the area is settled
    {.name = "containers", .clears = Clears::Hook, .session = &session_of<&containers::on_session_change>,
     .tick = &tick_of<&containers::tick>, .trip = Trip::Waits},
    {.name = "savenow", .clears = Clears::Unread, .tick = &tick_of<&savenow::tick>, .trip = Trip::Runs},
    {.name = "deposit", .clears = Clears::Unread, .tick = &tick_of<&deposit::tick>, .trip = Trip::Waits},
    {.name = "follow", .clears = Clears::Unread,
     .member = [](const Member& e) { if (!e.self) follow::on_member_change(e.node, e.joined); }, .tick = &tick_of<&follow::tick>,
     .trip = Trip::Runs},
    {.name = "carry", .clears = Clears::Unread, .tick = &tick_of<&carry::tick>, .trip = Trip::Runs},
    // log lines only: its tick drops its state out of a session and reads only outside a load (in_game, an area stage)
    {.name = "offer", .clears = Clears::Tick, .tick = &tick_of<&offer::tick>, .trip = Trip::Waits},
    // log lines only: the history census (its watches read the save: they wait the trip window out)
    {.name = "census", .clears = Clears::Hook, .session = &session_of<&census::on_session_change>,
     .tick = &tick_of<&census::tick>, .trip = Trip::Waits},
    {.name = "savecopy", .clears = Clears::Member, .member = [](const Member& e) { savecopy::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&savecopy::tick>, .trip = Trip::Runs},
    {.name = "stage", .clears = Clears::Member, .member = [](const Member& e) { stage::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&stage::tick>, .trip = Trip::Runs},
    {.name = "drop", .clears = Clears::Member, .member = [](const Member& e) { drop::on_member(e.node, e.joined, e.self); },
     .tick = &tick_of<&drop::tick>, .trip = Trip::Runs},
    // the game's self-disconnects held in a session: its episodes and counts start over with the session; it only reads, and its hook is
    // the funnel's entry (any thread), so its tick also runs in the trip window
    {.name = "cutoff", .clears = Clears::Hook, .session = &session_of<&cutoff::on_session_change>, .tick = &tick_of<&cutoff::tick>,
     .trip = Trip::Runs},
    // log lines only: the hook census's 5-minute count line; a session's end writes its end lines
    {.name = "hookcensus", .clears = Clears::Hook, .session = &session_of<&hooks_census::on_session_change>,
     .tick = &tick_of<&hooks_census::tick>, .trip = Trip::Runs},
    // the flight recorder (nxrt/coop_flight.h): its digests of the stores read the save, so outside the trip window
    {.name = "flight", .clears = Clears::Hook, .session = &session_of<&flight::on_session_change>,
     .member = [](const Member& e) { flight::on_member(e.node, e.joined); }, .tick = &tick_of<&flight::tick>, .trip = Trip::Waits},
    // flight recorder: a member's writes into the authority's stores outside the sync path (reads the save: waits the trip window out)
    {.name = "oob", .clears = Clears::Hook, .session = &session_of<&oob::on_session_change>, .tick = &tick_of<&oob::tick>,
     .trip = Trip::Waits},
    // a member's claimed run's effects, batched from the oob diff above and sent every 2 s (sends only: runs in the trip window)
    {.name = "effects", .clears = Clears::Hook, .session = &session_of<&effects::on_session_change>, .tick = &tick_of<&effects::tick>,
     .trip = Trip::Runs},
    // The parts with hooks only (no tick).
    {.name = "talkrec", .clears = Clears::Nothing, .trip = Trip::Runs},   // a member's set is an intent at once
    {.name = "held", .clears = Clears::Hook, .session = &session_of<&held::on_session_change>, .trip = Trip::Runs},
    // the completion step's decision lives from its midhook to its friendship call, within one game call
    {.name = "outcomes", .clears = Clears::Nothing, .trip = Trip::Runs},
};

constexpr bool same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

// Every row says how its state ends with a session and where its tick runs; a session hook exactly when it says Hook; a whole
// send's due only with a whole send; every name once.
consteval bool rows_ok() {
    for (size_t i = 0; i < std::size(kParts); ++i) {
        const Part& p = kParts[i];
        if (!p.name || static_cast<uint8_t>(p.clears) == 0 || static_cast<uint8_t>(p.trip) == 0) return false;
        if ((p.clears == Clears::Hook) != (p.session != nullptr)) return false;
        if (p.whole_due && !p.send_whole) return false;
        for (size_t j = 0; j < i; ++j)
            if (same(kParts[j].name, p.name)) return false;
    }
    return true;
}
static_assert(rows_ok(), "a co-op part's row is incomplete (pkp_coop_parts.cpp)");

struct State {
    bool listed = false;   // the registry's line at the first frame
    int trip = -1;         // the trip window at the last frame's look (-1: not looked at yet)
};
State& st() {
    static State s;
    return s;
}

// The names of the rows that match, space-separated.
template <typename Pred>
std::string names(Pred pred) {
    std::string out;
    for (const Part& p : kParts)
        if (pred(p)) {
            if (!out.empty()) out += ' ';
            out += p.name;
        }
    return out;
}

size_t count(Clears c) {
    size_t n = 0;
    for (const Part& p : kParts) n += p.clears == c;
    return n;
}

void list_once(State& s) {
    if (s.listed) return;
    s.listed = true;
    size_t whole = 0, waits = 0;
    for (const Part& p : kParts) {
        whole += p.send_whole != nullptr;
        waits += p.tick && p.trip == Trip::Waits;
    }
    NXLOG_I(kTag, "Co-op parts: %zu parts; %zu clear at a session change, %zu send their whole state at a pull, %zu wait out the trip "
            "window (%s)", std::size(kParts), count(Clears::Hook), whole, waits,
            names([](const Part& p) { return p.tick && p.trip == Trip::Waits; }).c_str());
}

}  // namespace

void on_member(const Member& e) {
    for (const Part& p : kParts)
        if (p.member) p.member(e);
}

void on_session_change(bool joined, bool authority) {
    for (const Part& p : kParts)
        if (p.session) p.session(joined, authority);
    NXLOG_I(kTag, "Co-op parts: session %s%s: %zu parts cleared, %zu by their member hook, %zu by their tick, %zu keep nothing; not "
            "read for a session yet: %s", joined ? "in" : "out", joined && authority ? " (the authority)" : "", count(Clears::Hook),
            count(Clears::Member), count(Clears::Tick), count(Clears::Nothing),
            names([](const Part& p) { return p.clears == Clears::Unread; }).c_str());
}

int full_send(int node) {
    int asked = 0;
    for (const Part& p : kParts)
        if (p.send_whole) {
            p.send_whole(node);
            ++asked;
        }
    NXLOG_I(kTag, "Co-op parts: node %d pulled the group's state: %d parts send their whole state (%s)", node, asked,
            names([](const Part& p) { return p.send_whole != nullptr; }).c_str());
    return asked;
}

std::string whole_due() {
    return names([](const Part& p) { return p.whole_due && p.whole_due(); });
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    list_once(s);
    // The window is looked at once a frame, at the first part that waits it out: after the claims' and the refusals' ticks, as the
    // frame always did (the entry closes it in the frame head and replays what was held).
    int trip = -1;
    for (const Part& p : kParts) {
        if (!p.tick) continue;
        if (p.trip == Trip::Waits) {
            if (trip < 0) {
                trip = entry::in_trip() ? 1 : 0;
                if (trip != s.trip && s.trip >= 0) {
                    if (trip) NXLOG_I(kTag, "Co-op parts: trip window: %s wait it out",
                                      names([](const Part& q) { return q.tick && q.trip == Trip::Waits; }).c_str());
                    else NXLOG_I(kTag, "Co-op parts: trip window over: every part ticks again");
                }
                s.trip = trip;
            }
            if (trip) continue;
        }
        p.tick(c, in_game);
    }
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::parts

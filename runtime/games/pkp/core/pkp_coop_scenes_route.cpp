// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a content scene on the member who caused it (pkp_coop_internal.h). RE: modding-docs
// coop-v2/sync-overhaul (PLAN.md section 6 slice 4c, RE-Q3-Q4-Q6-scenes.md Q6 and its Verification, IMPL-4c-routed.md).
//
// A content record's "play scene" command 2000 is 0x12b544(cmd): scene u16 at cmd +4 (1..2999), its event the scene table's row
// +0x1a; it calls 0x2e6ce0(slot 0, scene, &local player id, -1, .., flag 1), which queues the event on this process's slot 0
// (0x45d5a0), and returns nothing. Its only caller, the interpreter case 0x12fa1c, steps to cmd +8 at once (return 0x12fa20). So a
// record waits only on that queue call, never on the scene's end: what waits on the end is another record, fed by the kind-2
// "event ended" notice that the runner's end state 4 (0x47e140) posts on the process that played the scene.
// On the authority, the records a member's intent queued (the feed's posts of "talked to", "event ended" and "object used",
// pkp_coop_feed.cpp; behalf::running names the member) would play their scenes on the host's screen, for a player who did nothing
// there. So at 0x12b544 (entry; the member's own copy of the record never runs, its matcher is held: pkp_coop_memberhold.cpp), for an
// unplayed scene of such a record:
//   - a scene of kRouted goes to that member (SceneRoute) and the command does not run here. The member asks for it with the
//     contents scenes' retry (contents::ask_scene: the retry at a safe moment and the character take of a refused scene), so it
//     plays on the member's own runner (0x2e6ce0 -> 0x45d5a0; the setup 0x476100 asks the authority for the characters). Its end
//     reaches the authority as the member's kind-2 intent (pkp_coop_feed.cpp) and its played bit with the event history.
//   - any other scene stays here, with the contents scenes' retry, and the member gets a line in its message log (SceneElsewhere).
// The limit (Q6): on the member the scene's script runs as a visitor, and a command whose visitor branch leaves out a host-only
// step loses it there (0x4e: a building's completion becomes the member's SyncGimmickParam state 0xc, whose apply on the authority
// raises no kind-23 notice; pkp_coop_builddone.cpp posts it). So kRouted holds only the scenes judged from their scripts (LINKDATA
// #12074 + the event table #1164 row byte +0x21; IMPL-4c-routed.md has the tool and the rule): an unplayed content scene a notice
// record asks for (talked to, event ended, object used), whose script has no command that reaches the online state (IsOnline
// 0x207b0, IsHost 0xa40bc, the send to the host 0x2cb584, within two calls), none whose handler itself tests the visitor bit 0x376c4
// or those (but 0x4 and 0xb, read: their tests pick the actor or its motion), no item or drop, home or building (0x4e relayed),
// text input or sub-command. Left out besides: the area gates' refusal and
// hint scenes (pkp_coop_travel.cpp asks the group from the authority's copy) and the scenes of the contents scenes' lost-scene
// rows (their rescue looks at the authority's own retry).
// Not routed either: a scene the authority's own retry asks for already (its record ran here before and the queue refused it), and
// a scene routed to a member already (a mode-1 record of another member's notice) or owed (below): one screen plays it, never two.
// The member asks with Ask::Routed: its first try at the next safe moment, given up after a few starts that did not get past their
// start (an actor not in its world aborts the start every time: scene 1335 asked 45 times on a member, RE-NS-nonsync.md (e)). It
// answers each route once (SceneRouteEnd): "it plays" (its runner is past the event's start, or its played bit is set) ends the
// route; "played here before", "in another stage" and "not played" (its retry gave it up, or a stage change dropped it) hand the
// scene back: the authority asks for it with its own retry, at once when it is in the route's stage, else it is owed until the
// authority is back in that stage (the record is spent and saved as done, so nothing else would ask for it again). A member that
// leaves hands its routes back the same way. Nothing here is dropped by a timer; routes and owed scenes live in memory (a quit
// loses them).
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::sceneroute {

namespace {

constexpr size_t kMost = 16;                 // routes waiting for their end, on either side
constexpr double kTellGap = 30.0;            // a member is told of the same scene staying on the authority at most this often

// The routed scenes (the header's rule, applied to every content file by the script in IMPL-4c-routed.md).
constexpr uint16_t kRouted[] = {
    12, 13, 16, 33, 38, 79, 80, 81, 92, 97, 107, 108, 110, 123, 124, 126, 132, 149, 155, 162, 163, 165, 168, 241, 242, 246, 247,
    272, 500, 503, 522, 603, 608, 613, 614, 684, 743, 772, 834, 840, 846, 869, 911, 918, 1148, 1149, 1163, 1168, 1184, 1194, 1328,
    1329, 1759, 1760, 1763, 1765, 1766, 1767, 1769, 1771, 1773, 1780, 1794, 1809, 1826, 1827, 1867, 1868, 1875, 1972, 2095, 2218,
    2227, 2255, 2256, 2304, 2321, 2365,
};
static_assert(std::is_sorted(std::begin(kRouted), std::end(kRouted)), "kRouted is searched by halves");

// The authority: a scene sent to a member, until its end.
struct Out {
    uint16_t scene;
    uint8_t node, stage;
    double at;
};

// A member: a scene the authority sent here, until it plays or is given up.
struct In {
    uint16_t scene, event;
    uint8_t stage;
    double at;
};

struct Told {
    uint16_t scene;
    uint8_t node;
    double at;
};

struct State {
    std::vector<Out> out;
    std::vector<Out> owed;    // the authority: a route handed back while it was in another stage, asked for when it is back there
    std::vector<In> in;
    std::vector<Told> told;   // the authority: SceneElsewhere sent lately, per member
};
State& st() {
    static State s;
    return s;
}

bool routed(uint16_t scene) { return std::binary_search(std::begin(kRouted), std::end(kRouted), scene); }

const char* end_name(End e) {
    switch (e) {
    case End::Plays: return "it plays there";
    case End::PlayedBefore: return "played there before";
    case End::OtherStage: return "that member is in another stage";
    case End::NotPlayed: return "not played there (its starts did not get past their start, or the stage changed)";
    }
    return "?";
}

void send_end(uint16_t scene, End e) {
    link::to_authority(wire::Type::SceneRouteEnd, wire::Writer(link::self()).u16(scene).u8(static_cast<uint8_t>(e)).take());
}

void ask_here(::Ctx* c, const Out& o) {
    contents::ask_scene(c, o.scene, "came back from the member it was routed to; it plays here");
}

// The authority: a route that did not play on its member comes back to the authority's own retry (unplayed; in the route's stage
// now, else owed until it is).
void hand_back(::Ctx* c, const Out& o, const char* why) {
    State& s = st();
    journal::Rec rec(journal::Area::Event, "routed scene end");
    rec.in("scene=%u node=%u stage=%u here=%u after %.0f s: %s", o.scene, o.node, o.stage, stage_here(), qpc::seconds() - o.at, why);
    if (contents::scene_played(o.scene)) {
        rec.out("played here already: nothing to ask");
        return;
    }
    if (c && stage_here() == o.stage) {
        ask_here(c, o);
        rec.out("asked for here with the contents scenes' retry").expect("it plays on the authority");
        return;
    }
    for (const Out& w : s.owed)
        if (w.scene == o.scene) {
            rec.out("owed here already");
            return;
        }
    if (s.owed.size() >= kMost) {
        rec.out("not asked here: %zu scenes are owed already", s.owed.size()).expect("lost until a record asks for it again");
        return;
    }
    s.owed.push_back(o);
    rec.out("owed: the authority is not in that stage now").expect("asked for here when the authority is back in stage %u", o.stage);
}

// The authority, an unplayed scene that stays: its member is told once in a while (true: told now).
bool tell_elsewhere(int node, uint16_t scene) {
    State& s = st();
    const double now = qpc::seconds();
    s.told.erase(std::remove_if(s.told.begin(), s.told.end(), [now](const Told& t) { return now - t.at >= kTellGap; }), s.told.end());
    for (const Told& t : s.told)
        if (t.scene == scene && t.node == node) return false;
    if (!link::to_node(node, wire::Type::SceneElsewhere, wire::Writer(link::self()).u16(scene).take())) return false;
    if (s.told.size() >= kMost) s.told.erase(s.told.begin());
    s.told.push_back(Told{scene, static_cast<uint8_t>(node), now});
    return true;
}

}  // namespace

int on_play_scene(::Ctx* c) {
    if (!link::in_session() || !link::is_authority() || c->x[30] != base() + layout::kPlaySceneFromRecord)
        return 0;   // not a record's run
    if (!c->x[0] || !guest::ok(c->x[0] + layout::kPlaySceneCmdScene, 2)) return 0;
    const uint16_t scene = guest::rd<uint16_t>(c->x[0] + layout::kPlaySceneCmdScene);
    if (static_cast<uint32_t>(scene - 1) >= layout::kPlaySceneMax || contents::scene_played(scene))
        return 0;   // the game's own way
    behalf::Run run;
    if (!behalf::running(&run) || run.origin < 0 || run.origin == link::self()) return 0;   // the authority's own record
    State& s = st();
    const uint8_t node = static_cast<uint8_t>(run.origin), stage = stage_here();
    journal::Rec rec(journal::Area::Event, "routed scene");
    rec.in("scene=%u event=%u content entry=%u record=%u for n%u stage=%u", scene, contents::event_of(c, scene), run.entry, run.id,
           node, stage);
    for (const Out& o : s.out)
        if (o.scene == scene) {
            rec.out("routed to n%u already; not queued here", o.node).expect("it plays on n%u", o.node);
            return 1;
        }
    bool owed = false;
    for (const Out& w : s.owed) owed = owed || w.scene == scene;
    const char* stays = !routed(scene)           ? "not a routed scene (its script is not judged for a member)"
                        : contents::asking(scene) ? "the authority's own retry asks for it already"
                        : owed                    ? "it is owed to the authority already"
                                                  : nullptr;
    if (stays) {
        const bool told = tell_elsewhere(node, scene);
        rec.out("stays here: %s", stays).expect("it plays here; n%u %s", node, told ? "is told" : "was told lately");
        return 0;
    }
    if (s.out.size() >= kMost) {
        rec.out("stays here: %zu routes wait for their end", s.out.size()).expect("it plays here");
        return 0;
    }
    if (!link::to_node(run.origin, wire::Type::SceneRoute, wire::Writer(link::self()).u16(scene).u8(stage).take())) {
        rec.out("stays here: the route could not be sent").expect("it plays here");
        return 0;
    }
    s.out.push_back(Out{scene, node, stage, qpc::seconds()});
    rec.out("routed to n%u; not queued here", node).expect("it plays on n%u; its end comes back as n%u's event-ended intent", node, node);
    return 1;
}

void on_route_message(::Ctx* c, int, uint8_t origin, wire::Reader& r) {
    const uint16_t scene = r.u16();
    const uint8_t stage = r.u8();
    if (!r.ok() || link::is_authority() || static_cast<uint32_t>(scene - 1) >= layout::kPlaySceneMax) return;
    State& s = st();
    journal::Rec rec(journal::Area::Event, "routed scene here");
    rec.in("scene=%u from n%u stage=%u here=%u", scene, origin, stage, stage_here());
    if (stage != stage_here()) {
        send_end(scene, End::OtherStage);
        rec.out("not played: %s", end_name(End::OtherStage)).expect("it plays on the authority");
        return;
    }
    if (contents::scene_played(scene)) {
        send_end(scene, End::PlayedBefore);
        rec.out("not played: %s", end_name(End::PlayedBefore)).expect("it plays on the authority");
        return;
    }
    for (const In& i : s.in)
        if (i.scene == scene) {
            rec.out("asked for here already");
            return;
        }
    const char* no = !c ? "no game context at this message" : s.in.size() >= kMost ? "too many routes wait here" : nullptr;
    if (!no) {
        contents::ask_scene(c, scene, "was routed here: the authority's record queued it for this player's action",
                            contents::Ask::Routed);
        if (!contents::asking(scene)) no = "the contents scenes' retry is full";
    }
    if (no) {
        send_end(scene, End::NotPlayed);
        rec.out("not played: %s", no).expect("it plays on the authority");
        return;
    }
    s.in.push_back(In{scene, contents::event_of(c, scene), stage, qpc::seconds()});
    rec.out("asked for here with the contents scenes' retry").expect("it plays here; its end goes to the authority as an intent");
}

void on_end_message(::Ctx* c, int, uint8_t origin, wire::Reader& r) {
    const uint16_t scene = r.u16();
    const uint8_t result = r.u8();
    if (!r.ok() || !link::is_authority() || result < 1 || result > 4) return;
    State& s = st();
    const End e = static_cast<End>(result);
    for (size_t i = 0; i < s.out.size(); ++i) {
        const Out o = s.out[i];
        if (o.scene != scene || o.node != origin) continue;
        s.out.erase(s.out.begin() + static_cast<std::ptrdiff_t>(i));
        if (e == End::Plays) {
            journal::Rec(journal::Area::Event, "routed scene end")
                .in("scene=%u node=%u stage=%u after %.0f s", o.scene, o.node, o.stage, qpc::seconds() - o.at)
                .out("%s", end_name(e))
                .expect("its end comes as that member's event-ended intent");
            return;
        }
        hand_back(c, o, end_name(e));
        return;
    }
}

void on_elsewhere_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint16_t scene = r.u16();
    if (!r.ok() || link::is_authority()) return;
    journal::Rec(journal::Area::Event, "scene elsewhere")
        .in("scene=%u on n%u", scene, origin)
        .out("told in the message log")
        .expect("it plays on the authority's screen");
    notice::post(strings::fmt(base(), strings::Str::CoopSceneOnHost, notice::name_of(origin)));
}

void on_member_change(::Ctx* c, int node, bool joined) {
    State& s = st();
    if (joined || !link::is_authority()) return;
    std::vector<Out> back;
    for (size_t i = 0; i < s.out.size();) {
        if (s.out[i].node == node) {
            back.push_back(s.out[i]);
            s.out.erase(s.out.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
    for (const Out& o : back) hand_back(c, o, "that member left");
}

void tick(::Ctx* c) {
    State& s = st();
    if (!link::in_session()) {
        s = State{};
        return;
    }
    if (!c) return;
    if (link::is_authority()) {   // an owed scene is asked for once the authority is back in its stage
        for (size_t i = 0; i < s.owed.size();) {
            const Out o = s.owed[i];
            const bool played = contents::scene_played(o.scene);
            if (!played && stage_here() != o.stage) {
                ++i;
                continue;
            }
            s.owed.erase(s.owed.begin() + static_cast<std::ptrdiff_t>(i));
            journal::Rec rec(journal::Area::Event, "routed scene owed");
            rec.in("scene=%u node=%u stage=%u after %.0f s", o.scene, o.node, o.stage, qpc::seconds() - o.at);
            if (played) {
                rec.out("played here already: nothing to ask");
                continue;
            }
            ask_here(c, o);
            rec.out("back in its stage: asked for here with the contents scenes' retry").expect("it plays on the authority");
        }
        return;
    }
    for (size_t i = 0; i < s.in.size();) {
        const In& in = s.in[i];
        const bool plays = contents::scene_played(in.scene) || (in.event && contents::playing(in.event));
        if (!plays && contents::asking(in.scene)) {   // still asked for: the retry goes on
            ++i;
            continue;
        }
        const End e = plays ? End::Plays : End::NotPlayed;
        send_end(in.scene, e);
        journal::Rec(journal::Area::Event, "routed scene here end")
            .in("scene=%u event=%u stage=%u here=%u after %.0f s", in.scene, in.event, in.stage, stage_here(), qpc::seconds() - in.at)
            .out("%s; told the authority", end_name(e))
            .expect(e == End::Plays ? "its end goes to the authority as an intent" : "it plays on the authority");
        s.in.erase(s.in.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::sceneroute

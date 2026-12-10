// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op on the co-op channel (pkp_coop_internal.h, nxrt/coop_channel.h, the messages in pkp_coop_wire.h).
//
// The channel is opened once the game's session is up and stays open for the launch (it joins the next session on its own); its
// messages and member events are drained once a frame on the game thread, so every handler runs where the game's own code runs.
// Routing: the channel orders the messages of one sender only, so every rule change goes through the authority (node 0, the process
// that opened the session). A shared message is sent to the authority, which applies it (unless its own player is the origin: that
// change is applied already) and passes it on, byte for byte, to every member except the origin. The authority's own changes take
// the same path through the channel's loopback. So every process applies the changes in the authority's order, and never its own
// change twice. The other messages (the talk lock's) go to one node and are applied there.
// While this process is in its trip window (pkp_coop_entry.cpp: from its trip filing to its next stage play start) a message of a
// held route is kept, not applied (nor, on the authority, passed on); the entry runs the kept ones in arrival order (replay_held).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_join.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_effects.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_linkhealth.h"
#include "core/pkp_coop_polls.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_parts.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_coop_vote.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

#include "nxrt/coop_channel.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::link {

namespace {

namespace ch = nxrt::coop_channel;
constexpr const char* kTag = "pkp";
constexpr refuse::Reason kSendFailed{"link.send_failed", journal::Area::Sync, 10.0};
constexpr refuse::Reason kHeldFull{"link.held_full", journal::Area::Sync, 30.0};

// How a message type travels, which also says who may have sent it.
enum class Path : uint8_t {
    Shared,          // a member's (or the authority's own) change, to the authority, which passes it on to every other member
    ToAuthority,     // a member's request to the authority alone
    FromAuthority,   // the authority's word to a member
};

// Every message type, how it travels, whether it waits out the trip window, and the part that applies it, in one place.
// hold: while this process is in its trip window (pkp_coop_entry.cpp) the message is kept and run after the area entry, in arrival
// order. false only for the control messages that must flow during a load, whose handlers write no shared save memory: the talk
// lock and the claims' beats, names, the group's vote, the save copy (files on disk), a leave and the host's close, scene holds, the pulls, the bag records (applied
// by the bags part's own tick) and stage mode (its own load handling: an ask is answered only outside an area load, a table is
// taken only while the mode asks).
struct Route {
    wire::Type type;
    Path path;
    bool hold;
    void (*apply)(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
};
constexpr Route kRoutes[] = {
    {wire::Type::StoryStates, Path::Shared, true, &story::on_states_message},

    {wire::Type::TalkAsk, Path::ToAuthority, false, &talk::on_ask},
    {wire::Type::TalkDone, Path::ToAuthority, false, &talk::on_done},
    {wire::Type::TalkHolder, Path::FromAuthority, false, &talk::on_holder},
    {wire::Type::NamePrompt, Path::Shared, true, &catchup::on_name_message},
    {wire::Type::Items, Path::Shared, true, &catchup::on_items_message},
    {wire::Type::StoryDigest, Path::FromAuthority, true, &story::on_digest_message},
    {wire::Type::MemberName, Path::Shared, false, &notice::on_name_message},
    {wire::Type::ReqUnique, Path::Shared, true, &requests::on_unique_message},
    {wire::Type::RecipeKnown, Path::Shared, true, &recipes::on_known_message},
    {wire::Type::WildPop, Path::ToAuthority, true, &story::on_wild_pop_message},
    {wire::Type::Purchase, Path::ToAuthority, true, &purchases::on_purchase_message},
    {wire::Type::PurchaseAsk, Path::ToAuthority, true, &purchases::on_ask_message},
    {wire::Type::PurchaseLog, Path::FromAuthority, true, &purchases::on_log_message},
    {wire::Type::StockAsk, Path::ToAuthority, true, &stock::on_ask_message},
    {wire::Type::StockState, Path::FromAuthority, true, &stock::on_state_message},
    {wire::Type::ShopRows, Path::FromAuthority, true, &shoprows::on_rows_message},
    {wire::Type::StoryFlagSet, Path::ToAuthority, true, &storyflags::on_set_message},
    {wire::Type::AbilitySet, Path::ToAuthority, true, &abilities::on_set_message},
    {wire::Type::PartyBags, Path::FromAuthority, true, &party::on_bags_message},
    {wire::Type::EventHistory, Path::Shared, true, &events::on_history_message},
    {wire::Type::StoryLines, Path::ToAuthority, true, &events::on_lines_message},
    {wire::Type::DexKnown, Path::Shared, true, &discovery::on_dex_message},
    {wire::Type::DexScene, Path::Shared, true, &discovery::on_dex_scene_message},
    {wire::Type::HabitatKnown, Path::Shared, true, &discovery::on_habitat_message},
    {wire::Type::HabitatScene, Path::FromAuthority, true, &discovery::on_habitat_scene_message},
    {wire::Type::HabitatFind, Path::ToAuthority, true, &discovery::on_habitat_find_message},
    {wire::Type::UnlockKnown, Path::Shared, true, &unlocks::on_known_message},
    {wire::Type::TutorialKnown, Path::Shared, true, &tutorials::on_known_message},
    {wire::Type::TipClosed, Path::Shared, true, &tutorials::on_closed_message},
    {wire::Type::HabitatHints, Path::Shared, true, &hints::on_message},

    {wire::Type::AreaMusic, Path::FromAuthority, true, &story::on_music_message},
    {wire::Type::ChallengesClaimed, Path::FromAuthority, true, &money::on_claimed_message},
    {wire::Type::StateDigest, Path::FromAuthority, true, &digest::on_digest_message},
    {wire::Type::StateAsk, Path::ToAuthority, true, &digest::on_ask_message},
    {wire::Type::StateFull, Path::FromAuthority, true, &digest::on_full_message},
    {wire::Type::StateReport, Path::ToAuthority, true, &digest::on_report_message},
    {wire::Type::FieldDigest, Path::FromAuthority, true, &fields::on_digest_message},
    {wire::Type::BagRecord, Path::ToAuthority, false, &bags::on_record_message},
    {wire::Type::BagRestore, Path::FromAuthority, false, &bags::on_restore_message},
    // the story records (pkp_coop_records.cpp)
    {wire::Type::StoryRecord, Path::FromAuthority, true, &records::on_record_message},
    {wire::Type::StoryRecordBits, Path::ToAuthority, true, &records::on_bits_message},
    // the story talks (pkp_coop_skits.cpp)
    {wire::Type::StorySkits, Path::FromAuthority, true, &skits::on_skits_message},
    // friendship
    {wire::Type::FriendState, Path::FromAuthority, true, &friendship::on_state_message},
    // the group's vote on an area change (pkp_coop_vote.cpp)
    {wire::Type::VoteAsk, Path::ToAuthority, false, &vote::on_ask_message},
    {wire::Type::VoteOpen, Path::FromAuthority, false, &vote::on_open_message},
    {wire::Type::VoteAnswer, Path::ToAuthority, false, &vote::on_answer_message},
    {wire::Type::VoteResult, Path::FromAuthority, false, &vote::on_result_message},
    // a member's deposit into the story's materials drop
    {wire::Type::DepositAsk, Path::ToAuthority, true, &deposit::on_ask_message},
    {wire::Type::DepositState, Path::FromAuthority, true, &deposit::on_state_message},
    // a story follow on a member
    {wire::Type::StoryFollow, Path::ToAuthority, true, &follow::on_ask_message},
    {wire::Type::EscortRelease, Path::ToAuthority, true, &follow::on_release_message},
    {wire::Type::PartyEscorts, Path::FromAuthority, true, &follow::on_record_message},
    // the shared save
    {wire::Type::SaveHave, Path::ToAuthority, false, &savecopy::on_have_message},
    {wire::Type::SaveOffer, Path::FromAuthority, false, &savecopy::on_offer_message},
    {wire::Type::SaveChunk, Path::FromAuthority, false, &savecopy::on_chunk_message},
    // a player's leave and the host's close (pkp_coop_drop.cpp)
    {wire::Type::DropLeaving, Path::ToAuthority, false, &drop::on_leaving_message},
    {wire::Type::DropClosing, Path::FromAuthority, false, &drop::on_closing_message},
    {wire::Type::DropRevoke, Path::FromAuthority, false, &drop::on_revoke_message},
    // the authority refused a member's build
    {wire::Type::BuildRefused, Path::FromAuthority, true, &buildstart::on_refused_message},
    // the Link Play health report: every process's own side, for the others' lines
    {wire::Type::LinkHealth, Path::Shared, false, &linkhealth::on_report_message},
    // the characters another member's scenes hold
    {wire::Type::SceneHolds, Path::Shared, false, &scenes::on_holds_message},
    // co-op stage mode: a family's fields of Cloud Island's record set
    {wire::Type::StageAsk, Path::ToAuthority, false, &stage::on_ask_message},
    {wire::Type::StageTable, Path::FromAuthority, false, &stage::on_table_message},
    // the area entry: a member pulls the group's state after each of its own entries
    {wire::Type::EntryPull, Path::ToAuthority, false, &entry::on_pull_message},
    {wire::Type::EntryDone, Path::FromAuthority, false, &entry::on_done_message},
    // a member's intents: held, so the authority receives, acknowledges and applies them only outside its trip window
    {wire::Type::Intent, Path::ToAuthority, true, &intents::on_intent_message},
    {wire::Type::IntentAck, Path::FromAuthority, true, &intents::on_ack_message},
    // the group record (pkp_coop_group.cpp)
    {wire::Type::GroupState, Path::FromAuthority, true, &group::on_state_message},
    // a warp or push of a record the authority runs for a member (pkp_coop_warp.cpp)
    {wire::Type::Warp, Path::FromAuthority, true, &warp::on_message},
    // the claims' beats: not held, so a member's beats reach the authority through either side's load
    {wire::Type::ClaimBeat, Path::ToAuthority, false, &lease::on_beat_message},
    // a member's own step of its join: not held, so its standing is told while its join window is still open
    {wire::Type::JoinStep, Path::ToAuthority, false, &join::on_step_message},
    // the record claims: not held, so an ask is answered through either side's load (the answer touches no save memory)
    {wire::Type::RecordClaim, Path::ToAuthority, false, &claims::on_claim_message},
    {wire::Type::RecordVerdict, Path::FromAuthority, false, &claims::on_verdict_message},
    {wire::Type::RecordEnd, Path::ToAuthority, false, &claims::on_end_message},
    // a member's claimed run's effects: held, the authority writes its save (the story step, the record's progress) outside its window
    {wire::Type::RecordEffects, Path::ToAuthority, true, &effects::on_message},
    // what each node's build can do: not held, it touches no save memory and a joiner needs it before its first world action
    {wire::Type::Caps, Path::Shared, false, &caps::on_message},
};

constexpr size_t kHeldMax = 4096;   // messages held in one trip window; past it the oldest is dropped

// A message that arrived inside the trip window, copied (the channel's bytes are valid during the handler call only).
struct Held {
    const Route* route;
    int from;
    uint32_t type;
    std::vector<uint8_t> data;
};

struct State {
    uint32_t from_authority = 0;   // messages from the authority delivered (from_authority_count)
    bool open = false;
    uint32_t bad_version = 0;   // bit per type: a message of another version was logged
    uint32_t bad_sender = 0;    // bit per type: a message whose sender may not send it was logged
    ::Ctx* ctx = nullptr;       // the game thread's context while drain() or replay_held() runs the handlers
    std::deque<Held> held;      // the trip window's messages, in arrival order
    size_t held_dropped = 0;    // dropped from the front of held since it was last emptied
    Standing seen = Standing::Solo;   // standing() at the last tick, for the change line
};
State& st() {
    static State s;
    return s;
}

// The sender (m.from, set by the channel) may send this message with this origin. A process sends only its own messages (origin is
// its node; the authority's own reach it through the loopback, from itself), and only the authority passes a member's shared message
// on, byte for byte, so a shared message on a member comes from the authority with any other member as its origin. The authority is
// known before the first message of a session is drained (the channel sets it before it queues our join).
bool sender_ok(Path path, int from, uint8_t origin) {
    const int authority = ch::authority();
    switch (path) {
    case Path::Shared:
        return ch::is_authority() ? from == origin : from == authority && origin != ch::self();
    case Path::ToAuthority:
        return ch::is_authority() && from == origin;
    case Path::FromAuthority:
        return from == authority && origin == from;
    }
    return false;
}

void deliver(const Route& route, const ch::Message& m) {
    State& s = st();
    wire::Reader r(m.data, m.size);
    uint8_t origin = wire::kNobody;
    const uint32_t bit = 1u << (static_cast<uint32_t>(route.type) & 31);
    if (!r.header(&origin)) {
        wirelog::dropped(m.type, m.from, m.data, m.size, "another wire version");
        if (!(s.bad_version & bit)) {
            s.bad_version |= bit;
            NXLOG_W(kTag, "Co-op: dropped message type %u from node %d: version %u, this build speaks %u", m.type, m.from,
                    m.size ? m.data[0] : 0, wire::kVersion);
        }
        return;
    }
    if (!sender_ok(route.path, m.from, origin)) {
        wirelog::dropped(m.type, m.from, m.data, m.size, "its sender may not send it with that origin");
        if (!(s.bad_sender & bit)) {
            s.bad_sender |= bit;
            NXLOG_W(kTag, "Co-op: dropped message type %u from node %d: origin %u, authority node %d; it may not send that", m.type,
                    m.from, origin, ch::authority());
        }
        return;
    }
    if (route.hold && entry::in_trip()) {
        if (s.held.size() >= kHeldMax) {
            s.held.pop_front();
            if (s.held_dropped++ == 0)
                refuse::say(kHeldFull, -1, "more than %zu messages arrived in this trip window; the oldest are dropped", kHeldMax);
        }
        s.held.push_back(Held{&route, m.from, m.type, std::vector<uint8_t>(m.data, m.data + m.size)});
        return;
    }
    if (route.path == Path::Shared && ch::is_authority()) {
        wirelog::received(m.type, m.from, origin, m.data, m.size, origin != ch::self() ? "applying here, then passing on" : "this player's own (applied already), passing on");
        if (origin != ch::self()) route.apply(s.ctx, m.from, origin, r);
        std::string to;
        for (int node : ch::members())
            if (node != origin) {
                const bool taken = ch::send(node, m.type, m.data, m.size);
                to += journal::fmt(" n%d%s", node, taken ? "" : " (not taken)");
                if (!taken) refuse::say(kSendFailed, node, "%s from node %u was not passed on to node %d", wirelog::type_name(m.type), origin, node);
            }
        wirelog::forwarded(m.type, origin, m.data, m.size, to.c_str());
        return;
    }
    wirelog::received(m.type, m.from, origin, m.data, m.size, "applying here");
    if (m.from == ch::authority()) ++s.from_authority;
    route.apply(s.ctx, m.from, origin, r);
}

void on_member(const ch::MemberEvent& e) {
    // Our own leave may be drained once the channel has no node for us any more.
    const bool self = e.node == ch::self() || ch::self() == ch::kNoNode;
    // Every part's member hook, then (our own join or leave) every part's session hook: one table (pkp_coop_parts.cpp). The shared
    // state is not pushed at a join: the member pulls it after its own area entry (parts::full_send, pkp_coop_entry.cpp).
    parts::on_member(parts::Member{st().ctx, e.node, e.joined, e.authority, self});
    if (self) {
        if (!e.joined) {   // what this process held for its trip window belongs to the session it left
            st().held.clear();
            st().held_dropped = 0;
        }
        parts::on_session_change(e.joined, e.authority);   // the claims end first: no claim outlives its session
        NXLOG_I(kTag, "Co-op: %s the session's channel as node %d%s", e.joined ? "in" : "out of", e.node, e.authority ? " (the authority)" : "");
        if (e.joined && e.authority != (role() == CoopRole::Host))
            NXLOG_W(kTag, "Co-op: this process is %s of the session, but its launch role is %s", e.authority ? "the authority" : "a member",
                    role() == CoopRole::Host ? "host" : "visit");
        return;
    }
    NXLOG_I(kTag, "Co-op: node %d %s the session%s", e.node, e.joined ? "joined" : "left", e.authority ? " (the authority)" : "");
}

// The standing's change line (game thread, once a frame): what it was, what it is, and both inputs, so a tester log shows which
// side moved first at a join or a drop.
void note_standing(State& s) {
    const Standing now = standing();
    if (now == s.seen) return;
    const uint8_t bits = session_bits();
    const char* why = now == Standing::Authority ? "the channel made this process its authority"
                      : now == Standing::Member  ? "in the host's world and in the channel's session"
                      : now == Standing::Joining ? (s.seen == Standing::Member ? "the channel left its session; the game is still in the host's world"
                                                                              : "the game is in the host's world; the channel is not in its session yet")
                      : s.seen == Standing::Authority ? "the channel left its session"
                                                     : "the game is not in the host's world";
    NXLOG_I(kTag, "Co-op standing: %s -> %s (%s; visitor bit %u, session bits %02x, channel %s, node %d, authority node %d, launch role %s)",
            standing_name(s.seen), standing_name(now), why, bits & layout::kSessionVisitor ? 1u : 0u, bits,
            in_session() ? "in its session" : s.open ? "open, not in a session" : "not open", ch::self(), ch::authority(),
            role() == CoopRole::Host ? "host" : "visit");
    s.seen = now;
}

void open_channel(State& s) {
    for (const Route& route : kRoutes)
        ch::on_message(static_cast<uint32_t>(route.type), [&route](const ch::Message& m) { deliver(route, m); });
    ch::on_member(&on_member);
    s.open = ch::open();
    NXLOG_I(kTag, "Co-op: the session is up; the co-op channel %s", s.open ? "is open" : "did not open");
}

}  // namespace

void tick(::Ctx* c) {
    State& s = st();
    note_standing(s);
    if (!s.open) {
        if (session_bits() & layout::kSessionOnline) open_channel(s);
        if (!s.open) return;
    }
    s.ctx = c;
    ch::drain();
    s.ctx = nullptr;
}

void reset() {
    State& s = st();
    if (s.open) ch::close();
    for (const Route& route : kRoutes) ch::on_message(static_cast<uint32_t>(route.type), nullptr);
    ch::on_member(nullptr);
    s = State{};
}

uint8_t self() {
    const int node = ch::self();
    return node == ch::kNoNode ? wire::kNobody : static_cast<uint8_t>(node);
}

bool in_session() { return st().open && ch::authority() != ch::kNoNode && ch::self() != ch::kNoNode; }

size_t member_count() { return st().open ? ch::members().size() : 0; }

std::vector<int> members() { return st().open ? ch::members() : std::vector<int>{}; }

bool is_authority() { return in_session() && ch::is_authority(); }

namespace {
// in_session() from the channel's own locked state alone, not State::open (a game-thread field): standing() and acting_authority()
// are asked from the game's other threads too (memberhold's hooks on GmSetupSub). The same answer: the channel exists only between
// link's open and its reset (ch::close). *authority: this process is the channel's authority.
bool channel_in_session(bool* authority) {
    const int me = ch::self(), node = ch::authority();
    *authority = me != ch::kNoNode && me == node;
    return me != ch::kNoNode && node != ch::kNoNode;
}
}  // namespace

Standing standing() {
    bool authority = false;
    const bool session = channel_in_session(&authority);
    if (session && authority) return Standing::Authority;
    if (!(session_bits() & layout::kSessionVisitor)) return Standing::Solo;
    return session ? Standing::Member : Standing::Joining;
}

const char* standing_name(Standing s) {
    switch (s) {
    case Standing::Solo: return "Solo";
    case Standing::Joining: return "Joining";
    case Standing::Member: return "Member";
    case Standing::Authority: return "Authority";
    }
    return "?";
}

bool visiting() {
    if (!(session_bits() & layout::kSessionVisitor)) return false;   // the common answer, without the channel's locks
    const Standing s = standing();
    return s == Standing::Joining || s == Standing::Member;
}

// The launch role answers only while this process is Solo: the launch host's own world is the group's until its channel is up.
uint32_t from_authority_count() { return st().from_authority; }

bool acting_authority() {
    const Standing s = standing();
    bool authority = false;
    return s == Standing::Authority || (s == Standing::Solo && !channel_in_session(&authority) && role() == CoopRole::Host);
}

bool in_group_world() { return acting_authority() || visiting(); }

namespace {
constexpr refuse::Reason kNodeRange{"link.node_range", journal::Area::Sync, 30.0};
}  // namespace

bool node_in_range(int node, const char* where) {
    if (node >= 0 && node < kNodes) return true;
    refuse::say(kNodeRange, -1, "node %d at %s: outside the session's node range 0..%d, cut", node, where, kNodes - 1);
    return false;
}

int authority() { return ch::authority(); }

bool to_authority(wire::Type type, std::vector<uint8_t>&& payload) { return to_node(ch::authority(), type, std::move(payload)); }

bool share(wire::Type type, std::vector<uint8_t>&& payload) { return to_authority(type, std::move(payload)); }

bool to_node(int node, wire::Type type, std::vector<uint8_t>&& payload) {
    const auto t = static_cast<uint32_t>(type);
    wirelog::Pending log = wirelog::sending(t, node, payload.data(), payload.size());
    const bool queued = in_session() && ch::send(node, t, std::move(payload));
    wirelog::sent(log, queued);
    if (!queued && in_session())
        refuse::say(kSendFailed, node, "%s to node %d was not taken by the channel (%s)", wirelog::type_name(t), node,
                    ch::is_authority() ? "this process is the authority" : "this process is a member");
    return queued;
}

size_t replay_held(::Ctx* c) {
    State& s = st();
    std::deque<Held> held = std::move(s.held);   // taken out first: a message run now is never held again
    s.held.clear();
    if (s.held_dropped) NXLOG_W(kTag, "Co-op: %zu messages of this trip window were dropped (more than %zu)", s.held_dropped, kHeldMax);
    s.held_dropped = 0;
    ::Ctx* const before = s.ctx;
    s.ctx = c;
    for (const Held& h : held) {
        ch::Message m;
        m.from = h.from;
        m.type = h.type;
        m.data = h.data.data();
        m.size = h.data.size();
        deliver(*h.route, m);
    }
    s.ctx = before;
    return held.size();
}

size_t held_count() { return st().held.size(); }

void to_members(wire::Type type, const std::vector<uint8_t>& payload) {
    if (!in_session()) return;
    const int count = ch::send_all(static_cast<uint32_t>(type), payload.data(), payload.size());
    wirelog::sent_all(static_cast<uint32_t>(type), payload.data(), payload.size(), count);
    const size_t others = ch::members().size();
    if (static_cast<size_t>(count) < others)
        refuse::say(kSendFailed, -1, "%s to all: %d of %zu other members took it", wirelog::type_name(static_cast<uint32_t>(type)), count, others);
}

}  // namespace nxrt::games::pkp::coop::link

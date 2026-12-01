// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's own group vote on an area change (pkp_coop_vote.h).
#include "core/pkp_coop_vote.h"

#include <algorithm>
#include <string>
#include <vector>

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_strings.h"

#include "nxrt/log.h"
#include "nxrt/notices.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::vote {

namespace {

constexpr const char* kTag = "pkp";
constexpr const char* kNotice = "pkp.coop.vote";   // one overlay line for this process's view of the vote
constexpr double kSilentYes = 15.0;   // a voter asked this long ago with no answer counts as yes (sync PLAN 7 (b), PLAN R7c)
constexpr double kAutoYes = 5.0;      // a voter's countdown before it answers (there is no No button: see the header)
constexpr double kAskWait = 5.0;      // a member's press with no VoteOpen or VoteResult by then is answered "no answer"
// A member's copy of an open vote with no VoteResult by then is off: the authority's own vote ends by kAutoYes + kSilentYes (a
// voter's yes, or the silent yes), so a result this late is lost (an authority that went deaf; a crossed result). Before, the copy
// stayed until the session ended, and running_stage() kept every travel press of this member busy.
constexpr double kResultWait = 30.0;
constexpr double kLineShown = 2.0;    // a countdown line stays up this long unless renewed (it is, every second)
constexpr double kResultShown = 5.0;  // the result line
constexpr uint8_t kYes = 1, kNo = 2;          // VoteAnswer
constexpr uint8_t kPassed = 1, kCalledOff = 2;   // VoteResult

// 0x16918(minigame state, member index) -> bool: the player is in a minigame; cb 0x7c (0x4a4144) makes it before a departure and
// queues the plain event 0xecb instead (TRAVEL-OWN-VOTE-RE 2, row 1a). The state is `**(main + kMinigameRef)`.
constexpr uint64_t kInMinigame = 0x16918;
constexpr uint64_t kMinigameRef = 0x3483b90;
constexpr uint64_t kOwnSlot = 0xb3381;   // NM (layout::kNetManager) + : u8 this player's member index in the session

constexpr refuse::Reason kBusy{"travel.vote_busy", journal::Area::Travel, 5.0};
constexpr refuse::Reason kStale{"travel.vote_stale", journal::Area::Travel, 30.0};

enum class Answer : uint8_t { Asked, Yes, No };
struct Voter {
    int node = -1;
    Answer answer = Answer::Asked;
    double asked = 0.0;
};

// The authority's vote.
struct Vote {
    bool on = false;
    uint32_t id = 0;
    int presser = -1;
    Source source = Source::Script;
    uint8_t stage = 0, from = 0;
    double opened = 0.0;
    std::vector<Voter> voters;
    uint8_t sent_ready = 0xff, sent_count = 0xff;   // the count the last VoteOpen carried
    Why ending = Why::None;                         // set by the claim's give-up (no context there); ended in tick
    int ending_node = -1;
};

// This process's own view (every process, the authority too): the vote it is part of, its countdown and its answer.
struct Mine {
    bool on = false;
    uint32_t id = 0;
    int presser = -1;
    Source source = Source::Script;
    uint8_t stage = 0, ready = 0, count = 0;
    double since = 0.0;
    bool answered = false;
    int shown = -1;   // the seconds (or count) the line up now shows
};

// A member's press not answered yet.
struct Asking {
    bool on = false;
    Source source = Source::Script;
    uint8_t stage = 0;
    double since = 0.0;
};

struct State {
    Vote vote;
    Mine mine;
    Asking asking;
    uint32_t next_id = 1;
    std::vector<Decision> due;   // ends to hand to travel in the next tick (a session change has no context)
};
State& st() {
    static State s;
    return s;
}

void given_up(uint64_t key, int owner, const char* why);
constexpr lease::Kind kClaim{lease::KindId::Vote, "vote", 6.0, true, nullptr, &given_up, 0, true};

void given_up(uint64_t key, int owner, const char* why) {
    Vote& v = st().vote;
    if (!v.on || v.id != key || v.ending != Why::None) return;
    v.ending = Why::PresserLeft;
    v.ending_node = owner;
    NXLOG_I(kTag, "Co-op vote: %u's claim given up (%s): the presser n%d is gone, the vote ends", v.id, why, owner);
}

std::string name(int node) { return node >= 0 && node < 0xff ? notice::name_of(static_cast<uint8_t>(node)) : std::string("?"); }

uint8_t own_slot() {
    const uint64_t nm = guest::rd<uint64_t>(base() + layout::kNetManager);
    return guest::ok(nm, kOwnSlot + 1) ? guest::rd<uint8_t>(nm + kOwnSlot) : 0;
}

void show(const std::string& text, double seconds) { notices::post(kNotice, text, seconds); }

std::string why_text(Why why, int node) {
    using strings::Str;
    switch (why) {
    case Why::SaidNo: return strings::fmt(base(), Str::CoopVoteWhyNo, name(node));
    case Why::PresserLeft: return strings::fmt(base(), Str::CoopVoteWhyLeft, name(node));
    case Why::Loading: return strings::get(base(), Str::CoopVoteWhyLoading);
    case Why::Busy: return strings::get(base(), Str::CoopVoteWhyBusy);
    case Why::NoStart: return strings::get(base(), Str::CoopVoteWhyNoStart);
    default: return strings::get(base(), Str::CoopVoteWhyNotReady);
    }
}

void show_result(const Decision& d) {
    if (d.why == Why::Session) return;   // the session's own lines say that
    if (d.passed) show(strings::get(base(), strings::Str::CoopVoteGo), kResultShown);
    else show(strings::fmt(base(), strings::Str::CoopVoteOff, why_text(d.why, d.node)), kResultShown);
}

std::vector<uint8_t> result_payload(uint32_t id, bool passed, Why why, int node) {
    return wire::Writer(link::self())
        .u32(id)
        .u8(passed ? kPassed : kCalledOff)
        .u8(static_cast<uint8_t>(why))
        .u8(node >= 0 ? static_cast<uint8_t>(node) : wire::kNobody)
        .take();
}

void send_open(const Vote& v, int to) {
    uint8_t ready = 0;
    for (const Voter& x : v.voters) ready += x.answer == Answer::Yes ? 1 : 0;
    std::vector<uint8_t> p = wire::Writer(link::self())
                                 .u32(v.id)
                                 .u8(static_cast<uint8_t>(v.presser))
                                 .u8(v.stage)
                                 .u8(static_cast<uint8_t>(v.source))
                                 .u8(ready)
                                 .u8(static_cast<uint8_t>(v.voters.size()))
                                 .take();
    if (to >= 0) link::to_node(to, wire::Type::VoteOpen, std::move(p));
    else link::to_members(wire::Type::VoteOpen, p);
}

// This process's view of a vote (the authority's own, or a member's from VoteOpen): a new id starts its countdown.
void see(uint32_t id, int presser, Source source, uint8_t stage, uint8_t ready, uint8_t count) {
    Mine& m = st().mine;
    if (!m.on || m.id != id) {
        m = Mine{true, id, presser, source, stage, ready, count, qpc::seconds(), presser == link::self(), -1};
        NXLOG_I(kTag, "Co-op vote: %u seen: n%d (%s) wants stage %u (%s), %u of %u ready; %s", id, presser, name(presser).c_str(),
                stage, source_name(source), ready, count,
                m.answered ? "this player pressed: its yes is given" : "this player answers yes when its countdown runs out");
        return;
    }
    m.ready = ready;
    m.count = count;
}

void deliver(::Ctx* c, const Decision& d) {
    NXLOG_I(kTag, "Co-op vote: %u %s for stage %u (presser n%d, %s)%s%s", d.id, d.passed ? "passed" : "called off", d.stage, d.presser,
            source_name(d.source), d.passed ? "" : ": ", d.passed ? "" : why_name(d.why));
    Mine& m = st().mine;
    if (m.on && m.id == d.id) m = Mine{};
    notices::post(kNotice, "", 0.0);
    show_result(d);
    travel::on_vote_decided(c, d);
}

// ---- the authority ----

void end(::Ctx* c, State& s, bool passed, Why why, int node) {
    Vote& v = s.vote;
    if (!v.on) return;
    const Decision d{v.id, passed, why, node, v.presser, v.source, v.stage};
    std::string answers;
    for (const Voter& x : v.voters)
        answers += journal::fmt(" n%d:%s", x.node, x.answer == Answer::Yes ? "yes" : x.answer == Answer::No ? "no" : "asked");
    NXLOG_I(kTag, "Co-op vote: %u ends after %.1f s: %s%s%s (node %d); voters%s", v.id, qpc::seconds() - v.opened,
            passed ? "passed" : "called off", passed ? "" : ", ", passed ? "" : why_name(why), node, answers.c_str());
    lease::end(lease::find(kClaim, v.id), passed ? "passed" : why_name(why));
    link::to_members(wire::Type::VoteResult, result_payload(v.id, passed, why, node));
    v = Vote{};
    deliver(c, d);
}

void answer(State& s, int node, bool yes, const char* why) {
    Vote& v = s.vote;
    for (Voter& x : v.voters) {
        if (x.node != node) continue;
        if (x.answer != Answer::Asked) {
            NXLOG_I(kTag, "Co-op vote: %u: n%d answered %s again (kept its first answer)", v.id, node, yes ? "yes" : "no");
            return;
        }
        x.answer = yes ? Answer::Yes : Answer::No;
        NXLOG_I(kTag, "Co-op vote: %u: n%d (%s) answers %s after %.1f s (%s)", v.id, node, name(node).c_str(), yes ? "yes" : "no",
                qpc::seconds() - x.asked, why);
        return;
    }
    NXLOG_I(kTag, "Co-op vote: %u: an answer from n%d, who is not a voter (joined after the count or left)", v.id, node);
}

// The voters now: this process and every member of the channel. New ones are asked at once, gone ones leave the count.
void reread(State& s) {
    Vote& v = s.vote;
    std::vector<int> now = link::members();
    now.push_back(link::self());
    const double t = qpc::seconds();
    for (auto it = v.voters.begin(); it != v.voters.end();) {
        if (std::find(now.begin(), now.end(), it->node) != now.end()) {
            ++it;
            continue;
        }
        NXLOG_I(kTag, "Co-op vote: %u: voter n%d left (it had %s); %zu voter(s) now", v.id, it->node,
                it->answer == Answer::Yes ? "said yes" : it->answer == Answer::No ? "said no" : "not answered", v.voters.size() - 1);
        if (it->node == v.presser && v.ending == Why::None) {
            v.ending = Why::PresserLeft;
            v.ending_node = it->node;
        }
        it = v.voters.erase(it);
    }
    for (int node : now) {
        const bool known = std::any_of(v.voters.begin(), v.voters.end(), [&](const Voter& x) { return x.node == node; });
        if (known) continue;
        v.voters.push_back(Voter{node, Answer::Asked, t});
        NXLOG_I(kTag, "Co-op vote: %u: n%d (%s) joined the session mid-vote and is asked now; %zu voter(s)", v.id, node,
                name(node).c_str(), v.voters.size());
        if (node != link::self()) send_open(v, node);
    }
}

void authority_tick(::Ctx* c, State& s) {
    Vote& v = s.vote;
    if (!v.on) return;
    if (v.presser == link::self()) lease::beat_mine(kClaim, v.id);
    reread(s);
    if (v.ending != Why::None) {
        end(c, s, false, v.ending, v.ending_node);
        return;
    }
    const double t = qpc::seconds();
    uint8_t ready = 0;
    for (Voter& x : v.voters) {
        if (x.answer == Answer::No) {
            end(c, s, false, Why::SaidNo, x.node);
            return;
        }
        if (x.answer == Answer::Asked && t - x.asked >= kSilentYes) {
            x.answer = Answer::Yes;
            NXLOG_I(kTag, "Co-op vote: %u: n%d (%s) did not answer in %.0f s: counted as yes", v.id, x.node, name(x.node).c_str(),
                    kSilentYes);
        }
        ready += x.answer == Answer::Yes ? 1 : 0;
    }
    if (ready == v.voters.size()) {
        end(c, s, true, Why::None, -1);
        return;
    }
    const uint8_t count = static_cast<uint8_t>(v.voters.size());
    if (ready != v.sent_ready || count != v.sent_count) {
        v.sent_ready = ready;
        v.sent_count = count;
        send_open(v, -1);
        see(v.id, v.presser, v.source, v.stage, ready, count);
        NXLOG_I(kTag, "Co-op vote: %u: %u of %u ready", v.id, ready, count);
    }
}

// ---- every process: this player's countdown, answer and line ----

}  // namespace

bool own_minigame(::Ctx* c) {
    const uint64_t ref = guest::rd<uint64_t>(base() + kMinigameRef);
    const uint64_t mg = guest::ok(ref, 8) ? guest::rd<uint64_t>(ref) : 0;
    if (!mg) return false;
    return guest::call(c, base() + kInMinigame, mg, own_slot(), 0, 0, 0, guest::scratch(c)) & 1;
}

namespace {

void own_tick(::Ctx* c, State& s) {
    Mine& m = s.mine;
    const double t = qpc::seconds();
    if (s.asking.on && t - s.asking.since > kAskWait) {
        const Asking a = s.asking;
        s.asking = Asking{};
        NXLOG_W(kTag, "Co-op vote: this member's press for stage %u (%s) had no answer from the authority in %.0f s; it is off",
                a.stage, source_name(a.source), kAskWait);
        deliver(c, Decision{0, false, Why::NoAnswer, -1, link::self(), a.source, a.stage});
    }
    if (!m.on) return;
    if (!link::is_authority() && t - m.since > kResultWait) {
        NXLOG_W(kTag, "Co-op vote: %u for stage %u (presser n%d, %s) has no result from the authority after %.0f s (answered %s, %u of %u "
                "ready): this member's copy is off", m.id, m.stage, m.presser, source_name(m.source), t - m.since, m.answered ? "yes" : "no",
                m.ready, m.count);
        deliver(c, Decision{m.id, false, Why::NoAnswer, -1, m.presser, m.source, m.stage});
        return;
    }
    if (m.presser == link::self() && !link::is_authority()) lease::beat_mine(kClaim, m.id);
    if (!m.answered && t - m.since >= kAutoYes) {
        m.answered = true;
        const bool minigame = own_minigame(c);
        const char* why = minigame ? "in a minigame (0x16918): the game would not take this player now" : "countdown ran out";
        NXLOG_I(kTag, "Co-op vote: %u: this player answers %s (%s)", m.id, minigame ? "no" : "yes", why);
        if (link::is_authority()) answer(s, link::self(), !minigame, why);
        else link::to_authority(wire::Type::VoteAnswer, wire::Writer(link::self()).u32(m.id).u8(minigame ? kNo : kYes).take());
    }
    const int left = m.answered ? -1 - (m.ready << 4 | m.count) : static_cast<int>(kAutoYes - (t - m.since)) + 1;
    if (left == m.shown) return;
    m.shown = left;
    if (m.answered)
        show(strings::fmt(base(), strings::Str::CoopVoteWaiting, m.ready, m.count), kSilentYes);
    else
        show(strings::fmt(base(), strings::Str::CoopVoteAsked, name(m.presser), std::max(left, 1)), kLineShown);
}

}  // namespace

const char* source_name(Source s) {
    switch (s) {
    case Source::Script: return "a script's poll (map / return home)";
    case Source::Index: return "a move by index";
    case Source::Gate: return "an area gate";
    }
    return "?";
}

const char* why_name(Why w) {
    switch (w) {
    case Why::None: return "none";
    case Why::SaidNo: return "a voter said no";
    case Why::PresserLeft: return "the presser left";
    case Why::Loading: return "a voter stayed in its trip window";
    case Why::NotReady: return "a departure test failed";
    case Why::Busy: return "another vote or move runs";
    case Why::NoStart: return "no stage change began";
    case Why::Session: return "the session ended";
    case Why::NoAnswer: return "no answer from the authority";
    }
    return "?";
}

uint32_t open(::Ctx*, int presser, Source source, uint8_t stage, uint8_t from) {
    State& s = st();
    Vote& v = s.vote;
    if (v.on) {
        if (v.stage == stage) {
            NXLOG_I(kTag, "Co-op vote: n%d's press for stage %u (%s) joins vote %u for the same stage", presser, stage, source_name(source), v.id);
            for (Voter& x : v.voters)
                if (x.node == presser && x.answer == Answer::Asked) x.answer = Answer::Yes;
            return v.id;
        }
        refuse::say(kBusy, presser, "n%d's press for stage %u (%s): vote %u for stage %u runs", presser, stage, source_name(source), v.id,
                    v.stage);
        return 0;
    }
    v = Vote{};
    v.on = true;
    v.id = s.next_id++;
    if (!s.next_id) s.next_id = 1;
    v.presser = presser;
    v.source = source;
    v.stage = stage;
    v.from = from;
    v.opened = qpc::seconds();
    std::vector<int> nodes = link::members();
    nodes.push_back(link::self());
    for (int node : nodes) v.voters.push_back(Voter{node, node == presser ? Answer::Yes : Answer::Asked, v.opened});
    lease::take(kClaim, v.id, presser);
    std::string list;
    for (const Voter& x : v.voters) list += journal::fmt(" n%d", x.node);
    NXLOG_I(kTag, "Co-op vote: %u opened: n%d (%s) wants stage %u from stage %u (%s); voters%s; silence counts yes after %.0f s",
            v.id, presser, name(presser).c_str(), stage, from, source_name(source), list.c_str(), kSilentYes);
    return v.id;
}

bool ask(Source source, uint8_t stage, uint8_t from) {
    State& s = st();
    const bool sent = link::to_authority(wire::Type::VoteAsk,
                                         wire::Writer(link::self()).u8(static_cast<uint8_t>(source)).u8(stage).u8(from).take());
    if (sent) s.asking = Asking{true, source, stage, qpc::seconds()};
    NXLOG_I(kTag, "Co-op vote: this member asks the authority for a vote on stage %u (%s, from stage %u)%s", stage,
            source_name(source), from, sent ? "" : ": not sent");
    return sent;
}

uint8_t running_stage() {
    const State& s = st();
    if (s.vote.on) return s.vote.stage;
    if (s.mine.on) return s.mine.stage;
    return s.asking.on ? s.asking.stage : 0;
}

void departure_off(::Ctx*, uint32_t id, Why why, int node, uint8_t stage) {
    NXLOG_I(kTag, "Co-op vote: %u's departure to stage %u called off after the pass: %s (node %d)", id, stage, why_name(why), node);
    link::to_members(wire::Type::VoteResult, result_payload(id, false, why, node));
    show_result(Decision{id, false, why, node, -1, Source::Script, stage});
}

void on_ask_message(::Ctx* c, int, uint8_t origin, wire::Reader& r) {
    const uint8_t source = r.u8();
    const uint8_t stage = r.u8();
    const uint8_t from = r.u8();
    if (!r.ok() || !c) return;
    const Source src = source >= 1 && source <= 3 ? static_cast<Source>(source) : Source::Script;
    if (!link::is_authority() || stage == 0 || stage > 31) {
        NXLOG_W(kTag, "Co-op vote: n%u asked for a vote on stage %u (%s): not here (authority %d); refused", origin, stage,
                source_name(src), link::is_authority() ? 1 : 0);
        link::to_node(origin, wire::Type::VoteResult, result_payload(0, false, Why::NotReady, -1));
        return;
    }
    const uint32_t id = open(c, origin, src, stage, from);
    if (!id) {
        link::to_node(origin, wire::Type::VoteResult, result_payload(0, false, Why::Busy, -1));
        return;
    }
    State& s = st();
    s.vote.sent_ready = 0xff;   // the next tick sends the count to everyone, the presser's answer included
    see(id, s.vote.presser, s.vote.source, s.vote.stage, 0, static_cast<uint8_t>(s.vote.voters.size()));
    send_open(s.vote, origin);  // the presser hears its vote's id at once (a joined press too)
}

void on_open_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    const uint32_t id = r.u32();
    const uint8_t presser = r.u8();
    const uint8_t stage = r.u8();
    const uint8_t source = r.u8();
    const uint8_t ready = r.u8();
    const uint8_t count = r.u8();
    if (!r.ok() || link::is_authority()) return;
    State& s = st();
    if (s.asking.on && s.asking.stage == stage) s.asking = Asking{};
    const Source src = source >= 1 && source <= 3 ? static_cast<Source>(source) : Source::Script;
    see(id, presser, src, stage, ready, count);
}

void on_answer_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint32_t id = r.u32();
    const uint8_t a = r.u8();
    if (!r.ok() || !link::is_authority()) return;
    State& s = st();
    if (!s.vote.on || s.vote.id != id) {
        refuse::say(kStale, origin, "an answer (%u) for vote %u, which is not running (running: %u)", a, id, s.vote.on ? s.vote.id : 0);
        return;
    }
    answer(s, origin, a == kYes, a == kYes ? "its countdown ran out" : "the game would not take it now (a minigame)");
}

void on_result_message(::Ctx* c, int, uint8_t, wire::Reader& r) {
    const uint32_t id = r.u32();
    const uint8_t result = r.u8();
    const uint8_t why = r.u8();
    const uint8_t node = r.u8();
    if (!r.ok() || link::is_authority()) return;
    State& s = st();
    Decision d;
    d.id = id;
    d.passed = result == kPassed;
    d.why = why <= static_cast<uint8_t>(Why::NoAnswer) ? static_cast<Why>(why) : Why::NotReady;
    d.node = node == wire::kNobody ? -1 : node;
    const bool mine = s.mine.on && s.mine.id == id;
    d.presser = mine ? s.mine.presser : (id == 0 ? link::self() : -1);
    d.source = mine ? s.mine.source : s.asking.source;
    d.stage = mine ? s.mine.stage : s.asking.stage;
    if (id == 0 || (s.asking.on && s.asking.stage == d.stage)) s.asking = Asking{};
    deliver(c, d);
}

void tick(::Ctx* c) {
    State& s = st();
    if (!s.due.empty()) {
        std::vector<Decision> due = std::move(s.due);
        s.due.clear();
        for (const Decision& d : due) deliver(c, d);
    }
    if (!link::in_session()) return;
    if (link::is_authority()) authority_tick(c, s);
    own_tick(c, s);
}

std::string part_of(int node) {
    const Vote& v = st().vote;
    if (!v.on || !link::is_authority()) return "none";
    if (v.presser == node) return journal::fmt("presser of %u (it ends)", v.id);
    for (const Voter& x : v.voters)
        if (x.node == node)
            return journal::fmt("voter of %u, %s (%zu -> %zu voters)", v.id,
                                x.answer == Answer::Yes ? "said yes" : x.answer == Answer::No ? "said no" : "not answered",
                                v.voters.size(), v.voters.size() - 1);
    return journal::fmt("not a voter of %u", v.id);
}

void on_session_change(bool joined) {
    State& s = st();
    // Every vote this process was part of ends here (its claim ended with the session); travel answers a held script next tick.
    if (s.vote.on) s.due.push_back(Decision{s.vote.id, false, Why::Session, -1, s.vote.presser, s.vote.source, s.vote.stage});
    else if (s.mine.on) s.due.push_back(Decision{s.mine.id, false, Why::Session, -1, s.mine.presser, s.mine.source, s.mine.stage});
    else if (s.asking.on) s.due.push_back(Decision{0, false, Why::Session, -1, link::self(), s.asking.source, s.asking.stage});
    if (!s.due.empty()) NXLOG_I(kTag, "Co-op vote: %s a session: the vote this process was part of ends", joined ? "joined" : "left");
    s.vote = Vote{};
    s.mine = Mine{};
    s.asking = Asking{};
}

void reset() {
    st() = State{};
    notices::post(kNotice, "", 0.0);
}

}  // namespace nxrt::games::pkp::coop::vote

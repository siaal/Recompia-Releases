// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, a member's intents (pkp_coop_internal.h). What a member's player did that only the authority's world
// and story may make happen travels as one acknowledged queue: a creature fed, a first talk with a new creature, a quest step asked
// for, a request's world part. (A member's talks and contents notices are no intents since slice R14: its own scheduler takes them
// and its records run under the record claims, pkp_coop_claims.h; kinds 1 and 2 are not reused.)
// RE: modding-docs coop-v2/sync-overhaul (PLAN.md 3.6 and section 6 slice 2, RE-Q5-Q11-Q14-scheduler.md Q5 and Q14,
// RE-Q1-Q2-stage-entry.md on the trip window).
//
// The owners keep their hooks and their apply code: pkp_coop_feed.cpp (the feed), pkp_coop_newcomer.cpp,
// pkp_coop_quests.cpp (the flag ask), pkp_coop_outcomes.cpp. A hook on a member calls add(); this part sends, acknowledges, waits
// and retires; the owner's apply_intent() makes it happen on the authority and says what it made of it (intents::Verdict).
// The apply runs in the origin's actor scope (pkp_coop_actor.h, Row::why): every record the game queues inside it is that member's
// (the claims hold such a record for that member's own ask, pkp_coop_claims_grant.cpp).
//
// A member: each intent gets the next sequence and is sent in order (a creature's intent once this player's talk has ended, or
// kSendWait after it was made: the creature's ownership is back by then). It is sent again every kResend until the authority's
// first IntentAck, then every kAskEnd until the retiring IntentAck (its end line: the authority answers a resend of one it holds or
// retired, so a lost retiring IntentAck is asked for again). Intents made in this process's trip window wait there
// (the tick is a held one, pkp_coop.cpp game_frame). Nothing is dropped by a timer or a stage.
// The authority: an Intent is a held route (pkp_coop_link.cpp), so it is received, acknowledged and applied only outside its own
// trip window (between the trip filing 0xbcde0 and the stage play start 0xb4240 the save block is reset and reloaded: what is
// applied there is undone). A sequence seen before (a resend) is answered again and never applied twice. The queue waits:
//   - for its area: an intent made in another stage than the authority's waits until the authority is there;
//   - for its moment, one such apply a frame (a record may queue a scene); quest asks need none (each is tried again kRetry after
//     a wait). The feed (whose eat is the creature's world state, then the kind-29 notice) goes when the authority's
//     contents scheduler can take a notice (post_block, RE-Q5-Q11-Q14-scheduler.md 5.6): GM+0x8c bit 0 set, 0x538750() clear,
//     0xb530c(GM) clear (called, not copied: closed, 0x1353a0 returns 0 and the notice is lost), no stage-change request
//     (contents::stage_request: 0x45d5a0 would refuse the scene a record queues) and the autosave's step not 1..5 (a notice changes
//     saved records). The authority's own player is not asked: the game posts notices from inside a slot-0 event itself, and the
//     scene-class records (2000..5999) wait in the scheduler while slot 0 is busy (0x1186ec(0)), losing nothing. A first talk and a
//     request outcome are no notice: they run the creature's talk-end and request steps, which the game itself runs inside its own
//     player's talk, so they wait for a safe world only (World: in play, a player, no autosave), not for the authority's own talk or
//     event (census B-S02: a member's first talk or hand-in waited behind them).
// Retired only when (PLAN.md 3.6):
//   1. it was applied;
//   2. a newer one replaces it: the same kind and target (a first talk: the same chara; a quest ask: the same quest from the same
//      member; an outcome: the same request). Feeds are never replaced (each is an eat);
//   3. a feed's or first talk's creature is not here kNoTarget seconds after the authority's last area entry, or after the intent
//      arrived when that was later (logged as a refusal). A request outcome is never retired so: it waits for its close to run
//      here (the record 5), and is then retired by its owner whatever its creature does (its world part waits for the creature in
//      pkp_coop_requests.cpp, not in this queue).
// Or an owner retires it: done here already, or refused (a quest ask for a state the authority is past).
// What the authority makes of an intent is echoed to its member in the IntentAck, with the reason: the retire's, and each new
// reason it waits for (at most once per kTellGap per intent, the reasons left out counted), so the member's log says why it waits.
// A member that leaves orphans its held intents: still applied, never answered, and their sequences are not remembered (a member
// that joins on that node starts its sequences over).
// Ends (census B-W01..B-W06, B-W21): no intent waits for ever.
//   - the authority gives up an intent it has held kHeldMax (whatever it waits for: a record, its area, a quest state, its moment),
//     retired with its member's IntentAck (a notice's Done: nothing more is done for it; any other kind Refused), the last wait
//     reason in the line (refuse "intents.given_up"). Not an outcome: a unique request's world part waits for the authority's walk
//     however long it takes (dropping it would lose the request for the group). Not an area-bound kind (talk, feed, newcomer,
//     friendship gain): it keeps waiting for the authority to come to its area, where rule 4 bounds it (a player's progress is
//     never dropped because the host was elsewhere; the session's end ends it);
//   - an orphan is given up kOrphanMax after its member left (refuse "intents.orphan_given_up"), not applied for a node that may be
//     another player by then;
//   - an intent still waiting kLongWait after it came (its moment: the authority's own talk or walk, its scheduler; or a record, an
//     area) gets one W line with what it waits for (refuse "intents.long_wait"); the moment is never forced (a notice posted while
//     the scheduler is closed is lost);
//   - a member gives up an intent kOutMax after it was made with no retiring IntentAck (refuse "intents.unanswered"): past the
//     authority's own bound, so only a lost end; the rest of its queue is sent on. Not an outcome, and not an area-bound kind the
//     authority has queued (as above).
// Standing (pkp_coop_standing.h): add() takes an intent while Member, and while Joining (the game in the host's world, the channel
// not up yet: an outcome handed in right after the join, B-R06) it keeps it unsent, with no node yet, and the channel's join keeps
// it; the first Member tick stamps this node and sends it in order ("released"). Standing Solo or Authority at add() refuses it
// (refuse "intents.not_member"). Intents kept while Joining that never reach Member (the game left the host's world first) end with
// a refusal each ("intents.join_ended"), and a queue of the other side's kind (a member's out on the authority, the authority's
// held on a member) ends with one each ("intents.role_flip", B-R07).
#include "core/pkp_coop_acting.h"
#include "core/pkp_coop_actor.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_intents_internal.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::intents {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kResend = 3.0;      // a member: an intent with no IntentAck this long is sent again (same sequence)
constexpr double kAskEnd = 10.0;     // a member: a queued intent with no retiring IntentAck this long is sent again
constexpr double kSendWait = 30.0;   // a member: a creature's intent waits for this player's talk to end, at most this long
constexpr double kNoTarget = 30.0;   // the authority: a creature not here this long after its area entry ends the intent (rule 3)
constexpr double kRetry = 1.0;       // the authority: an intent that had to wait is tried again after this long
constexpr size_t kSeenMax = 1024;    // the authority: retired sequences remembered, to answer a resend
constexpr double kTellGap = 10.0;    // the authority: a waiting intent's new reason is told its member at most this often
constexpr double kHeldMax = 600.0;   // the authority: an intent held this long is given up
constexpr double kOrphanMax = 60.0;  // the authority: an orphan is given up this long after its member left
constexpr double kLongWait = 60.0;   // the authority: an intent still waiting this long gets one line
constexpr double kOutMax = 900.0;    // a member: an intent with no retiring IntentAck this long after it was made is given up
constexpr size_t kWhyMax = 120;      // bytes of a reason in an IntentAck

constexpr refuse::Reason kNotMember{"intents.not_member", journal::Area::Sync, 10.0};
constexpr refuse::Reason kJoinEnded{"intents.join_ended", journal::Area::Sync, 0.0};
constexpr refuse::Reason kMessageDropped{"intents.message_dropped", journal::Area::Sync, 10.0};
constexpr refuse::Reason kAuthorityRefused{"intents.refused", journal::Area::Sync, 10.0};
constexpr refuse::Reason kRoleFlip{"intents.role_flip", journal::Area::Sync, 0.0};
constexpr refuse::Reason kGivenUp{"intents.given_up", journal::Area::Sync, 0.0};
constexpr refuse::Reason kOrphanGivenUp{"intents.orphan_given_up", journal::Area::Sync, 0.0};
constexpr refuse::Reason kLongWaitLine{"intents.long_wait", journal::Area::Sync, 0.0};
constexpr refuse::Reason kUnanswered{"intents.unanswered", journal::Area::Sync, 0.0};

enum class Ack : uint8_t { Queued = 1, Applied = 2, NothingWaits = 3, Replaced = 4, Done = 5, Refused = 6, Waits = 7 };

const char* ack_name(Ack a) {
    switch (a) {
    case Ack::Queued: return "queued";
    case Ack::Applied: return "applied";
    case Ack::NothingWaits: return "retired: nothing waits on it";
    case Ack::Replaced: return "replaced by a newer one";
    case Ack::Done: return "nothing to do there";
    case Ack::Refused: return "refused";
    case Ack::Waits: return "waits";
    }
    return "?";
}

// A member's intent.
struct Out {
    Intent it;
    double made_at = 0;
    double sent_at = 0;   // 0: not sent yet
    bool acked = false;   // the authority queued it: sent again only every kAskEnd, kept for its end line
    bool asked_end = false;   // sent again after it was queued (logged once)
    bool joining = false;     // made while Joining: not sent yet, no node yet (released at the first Member tick)
    std::string told;         // the authority's last wait reason logged here
};

// The authority's intent.
struct Held {
    Intent it;
    double got_at = 0;
    double next_try = 0;      // not tried before this
    bool orphan = false;      // its member left: still applied, never answered
    double orphan_at = 0;     // since then
    bool long_told = false;   // its kLongWait line was written
    const char* said = nullptr;   // the last wait reason logged for it
    double told_at = -1e9;    // its member was last told a wait reason then
    uint32_t untold = 0;      // new wait reasons since, not told
};

struct Seen {
    uint8_t origin;
    uint32_t seq;
    Ack ack;
    uint16_t records;
    std::string why;   // the retire's reason, sent again with a resend's answer
};

struct State {
    uint32_t next_seq = 1;          // a member: this launch's next sequence (never reused in a launch)
    std::vector<Out> out;           // a member's intents, in order
    std::vector<Held> held;         // the authority's queue
    std::deque<Seen> seen;          // the authority: retired sequences
    double entered_at = 0;          // the authority: its last area entry (or the session's start)
};
State& st() {
    static State s;
    return s;
}

uint64_t game_state() { return guest::rd<uint64_t>(base() + layout::kGameState); }

void journal_in(journal::Rec& r, const Intent& it) {
    std::string words;
    for (uint8_t i = 0; i < it.nwords; ++i) words += journal::fmt(i ? " %x" : " words=[%x", it.words[i]);
    if (it.nwords) words += "]";
    r.in("n%u seq=%u %s stage=%u a=%u b=0x%x%s", it.origin, it.seq, name_of(it.kind), it.stage, it.a, it.b, words.c_str());
}

// ---- the authority ----

void ack(const Intent& it, Ack a, uint32_t records, const std::string& why = {}) {
    flight::intent(static_cast<uint8_t>(it.kind), it.seq, 1, static_cast<uint8_t>(a));
    const size_t n = std::min(why.size(), kWhyMax);
    link::to_node(it.origin, wire::Type::IntentAck,
                  wire::Writer(link::self())
                      .u32(it.seq)
                      .u8(static_cast<uint8_t>(a))
                      .u16(static_cast<uint16_t>(std::min(records, 0xffffu)))
                      .u8(static_cast<uint8_t>(n))
                      .bytes(reinterpret_cast<const uint8_t*>(why.data()), n)
                      .take());
}

void remember(const Intent& it, Ack a, uint32_t records, const char* why) {
    State& s = st();
    if (s.seen.size() >= kSeenMax) s.seen.pop_front();
    s.seen.push_back(Seen{it.origin, it.seq, a, static_cast<uint16_t>(std::min(records, 0xffffu)), why});
}

// Retires h (index i of the queue): its line, the member's IntentAck, the sequence remembered.
void retire(size_t i, Ack a, uint32_t records, const char* why) {
    State& s = st();
    const Held h = s.held[i];
    s.held.erase(s.held.begin() + static_cast<std::ptrdiff_t>(i));
    journal::Rec r(journal::Area::Sync, "intent retired");
    journal_in(r, h.it);
    if (a == Ack::Refused) r.refused("%s", why);
    else r.out("%s%s%s", ack_name(a), *why ? ": " : "", why);
    r.note("waited %.1f s%s", qpc::seconds() - h.got_at, h.orphan ? "; its member left: not answered" : "");
    if (a == Ack::Applied && records) r.note("%u records ran", records);
    if (h.orphan) return;   // its member left: a new one on that node reuses the sequence
    remember(h.it, a, records, why);
    ack(h.it, a, records, why);
}

// A wait's reason, logged once per reason and intent, and told its member (Ack::Waits) at most once per kTellGap.
void waits(Held& h, const char* why) {
    if (h.said == why) return;
    h.said = why;
    journal::Rec r(journal::Area::Sync, "intent wait");
    journal_in(r, h.it);
    r.out("waits: %s", why);
    const double now = qpc::seconds();
    if (h.orphan || now - h.told_at < kTellGap) {
        ++h.untold;
        return;
    }
    ack(h.it, Ack::Waits, 0, h.untold ? journal::fmt("%s (%u other reasons since the last told)", why, h.untold) : std::string(why));
    h.told_at = now;
    h.untold = 0;
}

// What the owner's apply said, for intent i.
void settle(::Ctx*, size_t i, const Result& res, double now) {
    State& s = st();
    Held& h = s.held[i];
    h.next_try = now + kRetry;
    switch (res.verdict) {
    case Verdict::Wait: waits(h, *res.why ? res.why : "not now"); return;
    case Verdict::Applied: return retire(i, Ack::Applied, res.records, res.why);
    case Verdict::Done: return retire(i, Ack::Done, 0, res.why);
    case Verdict::Refused: return retire(i, Ack::Refused, 0, res.why);
    case Verdict::NoTarget:
        if (now - std::max(s.entered_at, h.got_at) >= kNoTarget)
            return retire(i, Ack::Refused, 0, "its creature is not here 30 s after the area entry (or its arrival)");
        waits(h, "its creature is not here (yet)");
        return;
    }
}

// The owner's apply, in the origin's actor scope: every record the game queues inside it runs for that member (pkp_coop_actor.h), and
// the game code it calls reads that member's character as "the player" (pkp_coop_acting.h).
Result apply(::Ctx* c, const Row& row, const Held& h) {
    const actor::Scope as(actor::Cause{h.it.origin, row.why, h.it.a, h.it.seq});
    const acting::ActingAs acts(acting::player_index(h.it.origin), row.name, h.it.origin);
    return row.apply(c, h.it, false);
}

// The intent can be tried now (its area, its post state, its retry time); why not, for the log.
const char* not_ready(const Held& h, const Row& row, uint8_t here, double now) {
    if (row.area && h.it.stage != here) return "its area: another stage here";
    if (now < h.next_try) return "";
    return nullptr;
}

// The authority's ends (the header's Ends): given up, orphans, the long-wait line.
void ends(double now) {
    State& s = st();
    for (size_t i = 0; i < s.held.size();) {
        Held& h = s.held[i];
        const Row* row = row_of(h.it.kind);
        const char* last = h.said && *h.said ? h.said : "nothing said";
        if (h.orphan && now - h.orphan_at >= kOrphanMax) {
            refuse::say(kOrphanGivenUp, h.it.origin, "n%u seq=%u %s stage=%u a=%u b=0x%x given up: its member left %.0f s ago (held %.0f s, "
                        "last wait: %s)", h.it.origin, h.it.seq, name_of(h.it.kind), h.it.stage, h.it.a, h.it.b,
                        now - h.orphan_at, now - h.got_at, last);
            flight::intent(static_cast<uint8_t>(h.it.kind), h.it.seq, 4, static_cast<uint8_t>(Ack::Refused));
            retire(i, Ack::Refused, 0, "given up: its member left");
            continue;
        }
        if (now - h.got_at >= kHeldMax && h.it.kind != Kind::Outcome && !(row && row->area)) {
            const std::string why = journal::fmt("given up after %.0f s held here (last wait: %s)", now - h.got_at, last);
            refuse::say(kGivenUp, h.it.origin, "n%u seq=%u %s stage=%u a=%u b=0x%x %s", h.it.origin, h.it.seq,
                        name_of(h.it.kind), h.it.stage, h.it.a, h.it.b, why.c_str());
            flight::intent(static_cast<uint8_t>(h.it.kind), h.it.seq, 4, static_cast<uint8_t>(Ack::Refused));
            retire(i, Ack::Refused, 0, why.c_str());
            continue;
        }
        if (!h.long_told && now - h.got_at >= kLongWait) {
            h.long_told = true;
            refuse::say(kLongWaitLine, h.it.origin, "n%u seq=%u %s stage=%u a=%u b=0x%x still waits after %.0f s: %s (%s)",
                        h.it.origin, h.it.seq, name_of(h.it.kind), h.it.stage, h.it.a, h.it.b, now - h.got_at, last,
                        h.it.kind == Kind::Outcome ? "an outcome is never given up"
                        : row && row->area         ? "waits for its area for the session"
                                                   : "given up at 600 s");
        }
        ++i;
    }
}

void authority_tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (s.held.empty()) return;
    const double now = qpc::seconds();
    ends(now);
    const uint8_t here = stage_here();
    // Quest asks: all of them, each when its retry time has come (no moment needed).
    for (size_t i = 0; i < s.held.size();) {
        Held& h = s.held[i];
        const Row* row = row_of(h.it.kind);
        const size_t before = s.held.size();
        if (row && row->moment == Moment::Any) {
            if (const char* why = not_ready(h, *row, here, now)) {
                if (*why) waits(h, why);
            } else {
                settle(c, i, apply(c, *row, h), now);
            }
        }
        if (s.held.size() == before) ++i;
    }
    // The others: one a frame, at their moment (each moment's test is made once, when an intent first needs it).
    const char* gate = nullptr;
    const char* world = nullptr;
    bool gate_read = false, world_read = false;
    for (size_t i = 0; i < s.held.size(); ++i) {
        Held& h = s.held[i];
        const Row* row = row_of(h.it.kind);
        if (!row || row->moment == Moment::Any) continue;
        const char* why = not_ready(h, *row, here, now);
        if (why) {
            if (*why) waits(h, why);
            continue;
        }
        if (row->moment == Moment::Scheduler) {
            if (!gate_read) gate = post_block(c);
            gate_read = true;
            why = gate;
        } else {
            if (!world_read) world = session::world_block(in_game);
            world_read = true;
            why = world;
        }
        if (why) {
            waits(h, why);
            continue;
        }
        settle(c, i, apply(c, *row, h), now);
        return;
    }
}

// ---- a member ----

void member_tick() {
    State& s = st();
    const double now = qpc::seconds();
    size_t released = 0;
    for (Out& o : s.out) {
        if (!o.joining) continue;
        o.joining = false;
        o.it.origin = link::self();
        ++released;
        journal::Rec r(journal::Area::Sync, "intent");
        journal_in(r, o.it);
        r.out("released: made while Joining %.1f s ago, standing Member now", now - o.made_at);
    }
    if (released)
        NXLOG_I(kTag, "Co-op intents: %zu intents made while Joining released to the authority (node %u)", released, link::self());
    std::erase_if(s.out, [now](const Out& o) {
        const Row* row = row_of(o.it.kind);
        if (o.joining || o.it.kind == Kind::Outcome || (o.acked && row && row->area) || now - o.made_at < kOutMax) return false;
        refuse::say(kUnanswered, -1, "seq=%u %s stage=%u a=%u b=0x%x given up: no end from the authority %.0f s after it was made (%s; "
                    "its last wait: %s)", o.it.seq, name_of(o.it.kind), o.it.stage, o.it.a, o.it.b, now - o.made_at,
                    o.acked ? "queued there" : o.sent_at ? "sent, never acknowledged" : "never sent",
                    o.told.empty() ? "none told" : o.told.c_str());
        flight::intent(static_cast<uint8_t>(o.it.kind), o.it.seq, 4, static_cast<uint8_t>(Ack::Refused));
        return true;
    });
    for (Out& o : s.out) {
        if (o.sent_at != 0 && now - o.sent_at < (o.acked ? kAskEnd : kResend)) continue;
        const Row* row = row_of(o.it.kind);
        if (o.sent_at == 0 && row && row->after_talk && talk::talking() && now - o.made_at < kSendWait) break;   // in order
        wire::Writer w(link::self());
        w.u32(o.it.seq).u8(static_cast<uint8_t>(o.it.kind)).u8(o.it.stage).u32(o.it.a).u32(o.it.b).u8(o.it.nwords);
        for (uint8_t i = 0; i < o.it.nwords; ++i) w.u32(o.it.words[i]);
        w.u32(epoch::world());
        const bool sent = link::to_authority(wire::Type::Intent, w.take());
        if (!sent) break;   // kept for the next frame
        const bool first = o.sent_at == 0, quiet = o.acked && o.asked_end;
        flight::intent(static_cast<uint8_t>(o.it.kind), o.it.seq, first ? 0 : 2, 0);
        o.sent_at = now;
        if (quiet) continue;   // asked for its end again: logged the first time only
        if (o.acked) o.asked_end = true;
        journal::Rec r(journal::Area::Sync, "intent");
        journal_in(r, o.it);
        r.out(first ? "sent to the authority"
                    : o.acked ? "sent again: queued there, no end yet (asked again every 10 s, logged once)" : "sent again: no IntentAck yet");
        r.expect("an IntentAck, then its end");
    }
}

// The standing says this process is not the side a queue is for: each intent in it ends with a refusal. The authority holds no
// member's out (B-R07: a role flip used to clear it silently), a non-authority no held; Solo keeps nothing made while Joining (the
// game left the host's world before the channel came up).
void end_other_side(link::Standing standing) {
    State& s = st();
    const char* now = link::standing_name(standing);
    if (standing == link::Standing::Authority) {
        for (const Out& o : s.out)
            refuse::say(kRoleFlip, -1, "%s seq=%u stage=%u a=%u b=0x%x: this member's intent ends, standing %s (made %.1f s ago, %s)",
                        name_of(o.it.kind), o.it.seq, o.it.stage, o.it.a, o.it.b, now, qpc::seconds() - o.made_at,
                        o.sent_at ? "sent" : "never sent");
        s.out.clear();
    } else {
        for (const Held& h : s.held)
            refuse::say(kRoleFlip, h.it.origin, "%s seq=%u stage=%u a=%u b=0x%x: the authority's held intent ends, standing %s",
                        name_of(h.it.kind), h.it.seq, h.it.stage, h.it.a, h.it.b, now);
        s.held.clear();
    }
    if (standing != link::Standing::Solo) return;
    for (const Out& o : s.out)
        if (o.joining)
            refuse::say(kJoinEnded, -1, "%s stage=%u a=%u b=0x%x: made while Joining %.1f s ago, standing Solo before the channel came up",
                        name_of(o.it.kind), o.it.stage, o.it.a, o.it.b, qpc::seconds() - o.made_at);
    std::erase_if(s.out, [](const Out& o) { return o.joining; });
}

// The session ends: each intent still unanswered gets its end line.
void end_unanswered(const char* why) {
    State& s = st();
    for (const Out& o : s.out) {
        journal::Rec r(journal::Area::Sync, "intent done");
        journal_in(r, o.it);
        r.out("not retired: %s", why);
        r.warn();
    }
    for (const Held& h : s.held) {
        journal::Rec r(journal::Area::Sync, "intent retired");
        journal_in(r, h.it);
        r.out("not retired: %s", why);
        r.warn();
    }
}

}  // namespace

const char* post_block(::Ctx* c) {
    const uint64_t gm = game_state();
    if (!guest::ok(gm, layout::kStateStoryOn + 1) || !guest::ok(gm + layout::kStateAutosave, 4)) return "no game state";
    if (!(guest::rd<uint8_t>(gm + layout::kStateStoryOn) & 1)) return "the story is off (GM+0x8c bit 0)";
    if (guest::call(c, base() + layout::kContentsHold, 0) & 1) return "the contents are held (0x538750)";
    if (guest::call(c, base() + layout::kContentsPlayerHold, gm) & 1) return "slot 0's player holds the contents (0xb530c)";
    uint32_t phase = 0, kind = 0;
    if (contents::stage_request(&phase, &kind)) return "a stage-change request (GM+0x3bb600)";
    if (guest::rd<uint32_t>(gm + layout::kStateAutosave) - 1 < 5) return "an autosave is running";
    return nullptr;
}

uint32_t add(Kind kind, uint8_t stage, uint32_t a, uint32_t b) { return add_words(kind, stage, a, b, nullptr, 0); }

uint32_t add_words(Kind kind, uint8_t stage, uint32_t a, uint32_t b, const uint32_t* words, size_t n) {
    State& s = st();
    if (n > kIntentWordsMax) {
        refuse::say(kNotMember, -1, "%s stage=%u a=%u b=0x%x: %zu words, more than an intent carries (%zu)", name_of(kind), stage, a,
                    b, n, kIntentWordsMax);
        return 0;
    }
    const link::Standing standing = link::standing();
    const bool joining = standing == link::Standing::Joining;
    if (standing != link::Standing::Member && !joining) {
        refuse::say(kNotMember, -1, "%s stage=%u a=%u b=0x%x: standing %s, not a member", name_of(kind), stage, a, b,
                    link::standing_name(standing));
        return 0;
    }
    Intent made{0, joining ? wire::kNobody : link::self(), kind, stage, a, b};
    made.nwords = static_cast<uint8_t>(n);
    for (size_t i = 0; i < n; ++i) made.words[i] = words[i];
    for (Out& o : s.out) {
        // an equal one not sent yet is this one; a quest ask equal to one not retired yet waits already
        const bool equal = o.it.kind == kind && o.it.stage == stage && o.it.a == a && o.it.b == b && kind != Kind::Fed &&
                           kind != Kind::FriendGain && kind != Kind::StoryOrder;   // two equal feeds, gains or orders are two
        if (equal && (o.sent_at == 0 || kind == Kind::QuestAsk)) return o.it.seq;
    }
    Out o;
    o.it = made;
    o.it.seq = s.next_seq++;
    o.made_at = qpc::seconds();
    o.joining = joining;
    s.out.push_back(o);
    journal::Rec r(journal::Area::Sync, "intent");
    journal_in(r, o.it);
    r.out(joining ? "made here while Joining: kept until the channel is up (%zu in this member's queue)" : "made here (%zu in this member's queue)",
          s.out.size());
    if (joining) r.expect("released at standing Member");
    return o.it.seq;
}

void retire_matching(Kind kind, uint32_t a, const char* why) {
    State& s = st();
    if (!link::is_authority()) return;
    for (size_t i = 0; i < s.held.size();) {
        if (s.held[i].it.kind == kind && s.held[i].it.a == a) retire(i, Ack::Done, 0, why);
        else ++i;
    }
}

bool open(uint32_t seq) {
    if (!seq) return false;
    for (const Out& o : st().out)
        if (o.it.seq == seq) return true;
    return false;
}

void on_area_entry() {
    State& s = st();
    if (!link::is_authority()) return;
    s.entered_at = qpc::seconds();
}

void on_intent_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    State& s = st();
    Intent it;
    it.seq = r.u32();
    it.kind = static_cast<Kind>(r.u8());
    it.stage = r.u8();
    it.a = r.u32();
    it.b = r.u32();
    it.nwords = r.u8();
    if (it.nwords > kIntentWordsMax) {   // not a valid intent: row_of() finds no kind 0 below
        it.nwords = 0;
        it.kind = static_cast<Kind>(0);
    }
    for (uint8_t i = 0; i < it.nwords; ++i) it.words[i] = r.u32();
    const uint32_t world = r.u32();
    it.origin = origin;
    if (!r.ok() || !link::is_authority()) {
        refuse::say(kMessageDropped, origin, "an Intent from node %u is ignored: %s", origin, !r.ok() ? "short body" : "this process is not the authority");
        return;
    }
    if (!epoch::accept(origin, world, "an Intent (not acknowledged: the member sends it again)", static_cast<uint64_t>(it.seq) << 8 | static_cast<uint8_t>(it.kind)))
        return;
    for (const Seen& seen : s.seen)
        if (seen.origin == origin && seen.seq == it.seq) {
            ack(it, seen.ack, seen.records, seen.why);   // a resend of a retired one
            return;
        }
    for (const Held& h : s.held)
        if (!h.orphan && h.it.origin == origin && h.it.seq == it.seq) {
            ack(it, Ack::Queued, 0, h.said ? h.said : "");   // a resend of a waiting one, with what it waits for
            return;
        }
    const Row* row = row_of(it.kind);
    if (!row || !row->valid(it)) {
        journal::Rec rec(journal::Area::Sync, "intent retired");
        journal_in(rec, it);
        rec.refused("not a valid intent");
        remember(it, Ack::Refused, 0, "not a valid intent");
        ack(it, Ack::Refused, 0, "not a valid intent");
        return;
    }
    bool waiting = false;
    for (size_t i = 0; i < s.held.size(); ++i)
        if (same_target(s.held[i].it, it)) {
            retire(i, Ack::Replaced, 0, journal::fmt("n%u seq=%u replaces it", origin, it.seq).c_str());
            waiting = true;
            break;
        }
    if (row->receive) {
        const Result res = row->receive(it, waiting);
        if (res.verdict == Verdict::Done || res.verdict == Verdict::Refused) {   // a receive answers Wait, Done or Refused
            journal::Rec rec(journal::Area::Sync, "intent retired");
            journal_in(rec, it);
            const Ack a = res.verdict == Verdict::Refused ? Ack::Refused : Ack::Done;
            if (a == Ack::Refused) rec.refused("%s", res.why);
            else rec.out("%s at receipt: %s", ack_name(a), res.why);
            remember(it, a, 0, res.why);
            ack(it, a, 0, res.why);
            return;
        }
    }
    Held h;
    h.it = it;
    h.got_at = qpc::seconds();
    s.held.push_back(h);
    ack(it, Ack::Queued, 0);
    journal::Rec rec(journal::Area::Sync, "intent");
    journal_in(rec, it);
    rec.out("queued here (%zu waiting)%s", s.held.size(), waiting ? ", in the place of an older one" : "");
}

void on_ack_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    State& s = st();
    const uint32_t seq = r.u32();
    const auto a = static_cast<Ack>(r.u8());
    const uint16_t records = r.u16();
    char why[kWhyMax + 1] = {};
    const uint8_t n = r.u8();
    r.bytes(reinterpret_cast<uint8_t*>(why), std::min<size_t>(n, kWhyMax));
    if (!r.ok() || link::is_authority()) {
        refuse::say(kMessageDropped, -1, "an IntentAck (seq %u) is ignored: %s", seq, !r.ok() ? "short body" : "this process is the authority");
        return;
    }
    for (size_t i = 0; i < s.out.size(); ++i) {
        Out& o = s.out[i];
        if (o.it.seq != seq) continue;
        if (a == Ack::Queued || a == Ack::Waits) {
            const bool told = a == Ack::Waits || (o.acked && *why && o.told != why);   // a resend's answer: logged when it changed
            o.acked = true;
            if (told) {
                o.told = why;
                journal::Rec rec(journal::Area::Sync, "intent wait");
                journal_in(rec, o.it);
                rec.out("the authority: waits: %s", *why ? why : "(no reason given)");
                rec.note("%.1f s after it was made", qpc::seconds() - o.made_at);
            }
            return;
        }
        journal::Rec rec(journal::Area::Sync, "intent done");
        journal_in(rec, o.it);
        if (a == Ack::Refused) {
            rec.refused("the authority refused it: %s", *why ? why : "(no reason given)");
            refuse::say(kAuthorityRefused, -1, "%s seq=%u: the authority refused it: %s", name_of(o.it.kind), seq, *why ? why : "(no reason given)");
        }
        else
            rec.out("%s on the authority%s%s%s", ack_name(a), a == Ack::Applied ? journal::fmt(", %u records ran", records).c_str() : "",
                    *why ? ": " : "", why);
        rec.note("%.1f s after it was made", qpc::seconds() - o.made_at);
        s.out.erase(s.out.begin() + static_cast<std::ptrdiff_t>(i));
        return;
    }
}

void on_session_change(bool joined) {
    State& s = st();
    // A join keeps the member's queue: a leave ended the last session's, so what is in it was made while Joining (or released in
    // the frames before this join's event was drained). Each is sent again from the start; the authority answers a sequence it holds.
    // A leave keeps those never released (the join's trip window holds the tick, so a channel that drops before this member's first
    // Member tick would lose them): end_other_side ends them with a refusal if the standing falls to Solo.
    std::vector<Out> keep;
    if (joined) {
        keep = std::move(s.out);
        s.out.clear();
        for (Out& o : keep) {
            o.sent_at = 0;
            o.acked = false;
            o.asked_end = false;
        }
    } else {
        for (const Out& o : s.out)
            if (o.joining) keep.push_back(o);
        std::erase_if(s.out, [](const Out& o) { return o.joining; });
    }
    if (!keep.empty())
        NXLOG_I(kTag, "Co-op intents: %s the session's channel; %zu intents made while Joining kept for the send", joined ? "joined" : "left",
                keep.size());
    end_unanswered("the session changed");
    s.out = std::move(keep);
    s.held.clear();
    s.seen.clear();
    s.entered_at = qpc::seconds();
}

void on_member_change(int node, bool joined) {
    State& s = st();
    // A member that leaves or joins starts its sequences over: its old ones are not answered, and are no resend of a new one.
    std::erase_if(s.seen, [node](const Seen& x) { return x.origin == node; });
    size_t orphaned = 0;
    for (Held& h : s.held)
        if (h.it.origin == node && !h.orphan) {
            h.orphan = true;
            h.orphan_at = qpc::seconds();
            ++orphaned;
        }
    if (orphaned)   // census B-W04: each still applies once its area comes, never answered (each given up 60 s after, R9)
        NXLOG_I(kTag, "Co-op intents: n%d %s: %zu of its held intents are orphans now", node, joined ? "joined again" : "left", orphaned);
}

void tick(::Ctx* c, bool in_game) {
    if (!c) return;
    const link::Standing standing = link::standing();
    end_other_side(standing);
    if (standing == link::Standing::Authority) authority_tick(c, in_game);
    else if (standing == link::Standing::Member) member_tick();
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::intents

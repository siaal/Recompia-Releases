// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's escorts, the asks and the leader's word (pkp_coop_follow_internal.h; the record is
// pkp_coop_follow.cpp). RE: modding-docs coop-v2/TANGROWTH-FOLLOW-RE.md section 6 (E, F), coop-v2/robustness/CENSUS-A.md A-211,
// A-214, A-218.
//   A member's asks of the authority: the story's follow (StoryFollow, with the record's content: the owner), the story's release
//   and its leader's dismiss (EscortRelease, op 1 / 2). Each is a claim (kind escort.ask, local on the member): sent, then again
//   every kAskTtl until the authority's record answers it (a follow: the creature is in the record; a release or a dismiss: it is
//   not), given up after kAskTries with a refusal line. A release or a dismiss ends a follow ask of the same creature still out, so
//   a follow sent again cannot make an escort the story has let go.
//   The leader's word (Part Ways, a talk's "stop following"; pkp_coop_follow_leave.cpp): any player who leads an escort can end it
//   when no live story step owns it (no owner: a legacy save mark; its quest not at 3). When its step is on, the player's line says
//   so. On the authority it is decided at once; a member decides by the authority's last check in the record, and the authority
//   checks again when the ask comes.
//   The authority's answers: a member's follow makes it that member's escort, owned by the content's quest; a release from the
//   escort's leader (its node, or a leader whose node is not known yet, which is learnt then) releases it.
#include "core/pkp_coop_follow_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_journal.h"

#include <algorithm>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::follow {

namespace {

constexpr double kAskTtl = 3.0;             // a member's ask is sent again this often while the record does not answer it
constexpr uint8_t kAskTries = 5;            // and given up after this many
constexpr size_t kAsksMost = 16;
constexpr unsigned kAskSlotShift = 1;       // StoryFollow's flag byte: bit 0 the attach's flag, bits 1..3 the asker's slot + 1

constexpr refuse::Reason kAskInvalid{"follow.ask_invalid", journal::Area::Quest, 10.0};
constexpr refuse::Reason kAskUnanswered{"follow.ask_unanswered", journal::Area::Quest, 10.0};
constexpr refuse::Reason kDismissNotLeader{"follow.dismiss_not_leader", journal::Area::Quest, 30.0};
constexpr refuse::Reason kDismissHeld{"follow.dismiss_held", journal::Area::Quest, 10.0};   // a member's, here: its own line was shown there
// The leader's own Part Ways or talk, of an escort whose story step is still on: the player's line, so the refusal is not silent.
constexpr refuse::Reason kStoryHolds{"follow.story_holds", journal::Area::Quest, 10.0, refuse::Tell::Player, strings::Str::CoopEscortStory};

const char* op_name(Op op) {
    switch (op) {
    case Op::Follow: return "story follow";
    case Op::Release: return "story release";
    case Op::Dismiss: return "leader's dismiss";
    }
    return "?";
}

uint64_t ask_key(uint16_t data, Op op) { return uint64_t{data} | uint64_t{static_cast<uint8_t>(op)} << 16; }

// A member's ask is answered when the record shows it: a follow by the creature in the record, a release or a dismiss by its absence.
bool answered(const Ask& a) { return (escort_of(a.data) != nullptr) == (a.op == Op::Follow); }

lease::Live check_ask(uint64_t key, int) {
    State& s = st();
    for (size_t i = 0; i < s.asks.size(); ++i) {
        Ask& a = s.asks[i];
        if (ask_key(a.data, a.op) != key) continue;
        if (answered(a)) {
            lease::end(a.claim, "the record answers it");
            s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
            return lease::Live::Yes;   // ended above: the lease finds no claim any more
        }
        // A dismiss the authority refused (its story step is on there, on_release_message): it answers nothing, but its PartyEscorts
        // copy says so (live, polled there). Ended with the leader's line; before, it was sent kAskTries times and given up silently.
        const Escort* e = a.op == Op::Dismiss ? escort_of(a.data) : nullptr;
        if (e && e->live == lease::Live::Yes) {
            refuse::say(kStoryHolds, link::self(), "character %u: Part Ways by its leader, refused by the authority: its story step is on "
                        "(owner %s)", a.data, owner::text(e->owner).c_str());
            lease::end(a.claim, "the authority refused it: the story step is on");
            s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
            return lease::Live::Yes;
        }
        a.sent = false;   // sent again at the next tick
        NXLOG_I(kTag, "Co-op follow: the %s of character %u is not in the authority's record yet; it is sent again", op_name(a.op), a.data);
        return lease::Live::Unknown;
    }
    return lease::Live::No;
}
void give_up_ask(uint64_t key, int, const char*) {
    State& s = st();
    std::erase_if(s.asks, [&](const Ask& a) {
        if (ask_key(a.data, a.op) != key) return false;
        refuse::say(kAskUnanswered, link::self(), "the %s of character %u: the authority's record never answered it (%u tries)",
                    op_name(a.op), a.data, kAskTries);
        return true;
    });
}
constexpr lease::Kind kAskKind{lease::KindId::EscortAsk, "escort.ask", kAskTtl, false, &check_ask, &give_up_ask, kAskTries, true};

}  // namespace

void ask(uint16_t data, Op op, uint8_t slot, uint16_t content) {
    State& s = st();
    if (op != Op::Follow)   // a release or a dismiss comes after the follow: a follow still out would make the escort again
        std::erase_if(s.asks, [&](const Ask& a) {
            if (a.data != data || a.op != Op::Follow) return false;
            lease::end(a.claim, journal::fmt("a %s came first", op_name(op)).c_str());
            return true;
        });
    for (const Ask& a : s.asks)
        if (a.data == data && a.op == op) return;
    if (s.asks.size() >= kAsksMost) {
        refuse::say(kAskInvalid, link::self(), "the %s of character %u: %zu asks are out already", op_name(op), data, s.asks.size());
        return;
    }
    Ask a{data, op, slot, content};
    a.claim = lease::take(kAskKind, ask_key(data, op), link::self());
    s.asks.push_back(a);
}

void send_asks() {
    State& s = st();
    // an ask whose claim the lease ended (a session's start) is not sent again
    std::erase_if(s.asks, [](const Ask& a) { return lease::find(kAskKind, ask_key(a.data, a.op)) != a.claim; });
    for (Ask& a : s.asks) {
        if (a.sent) continue;
        bool ok;
        if (a.op == Op::Follow) {
            const uint8_t flag = static_cast<uint8_t>(1 | (a.slot + 1) << kAskSlotShift);
            ok = link::to_authority(wire::Type::StoryFollow, wire::Writer(link::self()).u8(0).u16(a.data).u8(flag).u16(a.content).take());
        } else {
            ok = link::to_authority(wire::Type::EscortRelease, wire::Writer(link::self()).u16(a.data).u8(static_cast<uint8_t>(a.op)).take());
        }
        if (!ok) break;
        a.sent = true;
        NXLOG_I(kTag, "Co-op follow: the %s of character %u sent to the authority (this player's slot %u, content %u)", op_name(a.op),
                a.data, a.slot, a.content);
    }
}

void settle_asks() {
    std::erase_if(st().asks, [](const Ask& a) {
        if (!answered(a)) return false;
        lease::end(a.claim, "the record answers it");
        return true;
    });
}

bool dismissed(::Ctx* c, uint16_t data, const char* how) {
    const Escort* e = escort_of(data);
    if (!e) return true;
    if (!led_here(*e)) {
        refuse::say(kDismissNotLeader, link::self(), "character %u: %s by this player, but player %u (node %u) leads it", data, how,
                    e->slot, e->node);
        return false;
    }
    int state = -1;
    const lease::Live live = link::is_authority() ? owner::live(e->owner, &state) : e->live;
    if (live == lease::Live::Yes) {
        refuse::say(kStoryHolds, link::self(), "character %u: %s by its leader, refused: its story step is on (owner %s)", data, how,
                    owner::text(e->owner).c_str());
        return false;
    }
    if (!link::is_authority()) {
        NXLOG_I(kTag, "Co-op follow: character %u: %s by its leader (owner %s, %s on the authority); the authority is asked to release it",
                data, how, owner::text(e->owner).c_str(), live_name(live));
        ask(data, Op::Dismiss, own_slot(), 0);
        return false;
    }
    release(c, data, journal::fmt("its leader's %s; owner %s, %s", how, owner::text(e->owner).c_str(), live_name(live)).c_str());
    return true;
}

void on_ask_message(::Ctx* c, int, uint8_t origin, wire::Reader& r) {
    r.u8();   // the asker's stage: the record holds for every stage
    const uint16_t data = r.u16();
    const uint8_t flag = r.u8();
    const uint16_t content = r.u16();
    const uint8_t slot = static_cast<uint8_t>((flag >> kAskSlotShift) - 1);
    if (!link::is_authority()) return;
    if (!r.ok() || static_cast<uint16_t>(data - 1) >= kDataIdMax || slot >= kPlayerSlots) {   // census A-218
        refuse::say(kAskInvalid, origin, "a story follow ask (character %u, slot %u, content %u%s) is not one", data, slot, content,
                    r.ok() ? "" : ", cut short");
        return;
    }
    owner::learn(c);
    adopt(c, data, slot, origin, owner::of_content(content), false, journal::fmt("node %u's story (content %u)", origin, content));
}

void on_release_message(::Ctx* c, int, uint8_t origin, wire::Reader& r) {
    const uint16_t data = r.u16();
    const Op op = static_cast<Op>(r.u8());
    if (!link::is_authority() || !c) return;
    if (!r.ok() || (op != Op::Release && op != Op::Dismiss)) {
        refuse::say(kAskInvalid, origin, "an escort release (character %u, op %u) is not one", data, static_cast<unsigned>(op));
        return;
    }
    Escort* e = escort_of(data);
    if (!e) {
        NXLOG_I(kTag, "Co-op follow: node %u's %s of character %u: it is no escort (released already)", origin, op_name(op), data);
        return;
    }
    // TANGROWTH-FOLLOW-RE 6 E: a leader whose node the authority did not know (led here already by another slot) is told by its slot
    if (e->node != origin && e->node != wire::kNobody) {
        NXLOG_I(kTag, "Co-op follow: node %u's %s of character %u ignored: node %u leads it", origin, op_name(op), data, e->node);
        return;
    }
    if (e->node == wire::kNobody) e->node = origin;
    if (op == Op::Release) {
        release(c, data, journal::fmt("its leader's content (node %u)", origin).c_str());
        return;
    }
    int state = -1;
    if (owner::live(e->owner, &state) == lease::Live::Yes) {
        refuse::say(kDismissHeld, origin, "character %u: node %u's leader's dismiss refused: its story step is on (owner %s)", data,
                    origin, owner::text(e->owner).c_str());
        return;
    }
    release(c, data, journal::fmt("its leader's dismiss (node %u); owner %s", origin, owner::text(e->owner).c_str()).c_str());
}

}  // namespace nxrt::games::pkp::coop::follow

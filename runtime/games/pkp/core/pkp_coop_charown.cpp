// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, Link Play's character ownership answered from our claims (pkp_coop_charown.h).
#include "core/pkp_coop_charown.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::charown {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kActors = 0x3483bd0;    // main + : -> the actor manager
constexpr uint64_t kActorOf = 0x281360;    // (actors, &u16 actor id): the actor, or 0
constexpr uint64_t kOwnerOf = 0x468;       // actor vt: the owner byte (a member's Link Play index, 0xff free)
constexpr uint64_t kSetOwner = 0x470;      // actor vt: the setter (actor, &u8 index); on the host it broadcasts a change
constexpr uint64_t kRunEvent = 0x10, kRunActors = 0x1a88, kRunActorCount = 0x1a90, kRunSlot = 0x2000;   // runner +
constexpr uint64_t kMaxRunActors = 64;
constexpr uint64_t kSetupRole[] = {0x47720c, 0x477264};   // 0x476100's two IsHost rows (pkp_coop_role_table.inc)
constexpr uint64_t kApplyActor = 0x240;    // 0x2197a0 at 0x21b970: sp + : the entry's u16 actor id (0x2cb7ec's x0)
constexpr uint64_t kApplySender = 0x24;    // x29 - : the sender's u8 Link Play index (0x2cb7ec's x1)
constexpr uint32_t kApplyNoTest = 1u << 25;   // entry flag word: applied with no owner test
constexpr uint32_t kOtherKey = 0x80000000u;   // a lock key of an "other" talk target (pkp_coop_talk.cpp): its class has no owner byte
                                              // (vt+0x468 answers 0xff, VISITOR-SERVICES-RE.md 7c), so nothing is written for it
constexpr uint8_t kFree = 0xff;
constexpr uint8_t kIndexMax = 3;           // 0x2af34c refuses idx + 1 > 4
constexpr double kClearAfter = 8.0;        // a let-go frees the byte this late unless the host's apply of the member's talk-end
                                           // entry for it came first (it frees the byte itself): the entry travels on Link Play apart
                                           // from our end message, but a member sends TalkDone only once its record left its Link Play
                                           // queue (pkp_coop_talk.cpp kDoneFrames), so this covers a record on the way (was 30 s)
constexpr double kRetryEvery = 1.0;        // a byte that cannot be written yet (index unknown, the authority's own event holds it)
constexpr double kSetupLogEvery = 10.0;    // the same event's ready line, at most this often

constexpr refuse::Reason kBadIndex{"owner.bad_index", journal::Area::Session, 10.0};
constexpr refuse::Reason kSetupHeld{"owner.setup_held", journal::Area::Event, 2.0};
constexpr refuse::Reason kSetupAbsent{"owner.setup_absent", journal::Area::Event, 10.0};
constexpr refuse::Reason kEntryDropped{"owner.entry_dropped", journal::Area::Service, 0.0};

struct Hold {
    uint32_t key = 0;
    uint16_t actor = 0;
    uint8_t node = 0;
    uint8_t causes = 0;     // Cause bits
    bool written = false;   // the byte names the node (or there was nothing to write)
    bool waits = false;     // its wait line is written
    double next = 0.0;
};

struct Free {
    uint32_t key = 0;
    uint16_t actor = 0;
    uint8_t node = 0, index = kFree;
    double due = 0.0;
    std::string why;
};

struct SetupLine {
    uint16_t event = 0;
    bool ready = false, game = false;
    double at = -kSetupLogEvery;
};

struct State {
    std::unordered_map<int, uint8_t> index;   // the authority: node -> its Link Play index
    std::vector<Hold> holds;                  // the authority: one per character (key) a member holds
    std::vector<Free> frees;                  // the authority: bytes to free once due
    SetupLine setup;                          // a member: the last ready line
};
State& st() {
    static State s;
    return s;
}

// A member's index from its claim asks: the authority's own is never one (0xff when it cannot be read: nothing matches it).
bool own_holds(uint8_t byte) {
    const uint8_t own = own_index();
    return own != kFree && byte == own;
}

const char* cause_text(uint8_t causes) {
    switch (causes) {
    case static_cast<uint8_t>(Cause::Talk): return "talk";
    case static_cast<uint8_t>(Cause::Scene): return "event";
    case static_cast<uint8_t>(Cause::Talk) | static_cast<uint8_t>(Cause::Scene): return "talk and event";
    }
    return "nothing";
}

uint64_t actors() { return guest::deref(guest::deref(base() + kActors)); }

uint64_t checked(uint64_t actor) {
    return actor && guest::ok(actor, 8) && guest::ok(guest::rd<uint64_t>(actor) + kSetOwner, 8) ? actor : 0;
}

// The actor whose u16 id is at id (guest memory the call may read: a runner's list).
uint64_t actor_at(::Ctx* c, uint64_t id) {
    const uint64_t a = actors();
    return a && guest::ok(id, 2) ? checked(guest::call(c, base() + kActorOf, a, id)) : 0;
}

// The actor of an id held here: the id goes below the stack for the lookup (guest::scratch).
uint64_t actor_of(::Ctx* c, uint16_t id) {
    const uint64_t a = actors();
    if (!a) return 0;
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint16_t>(sp + 0x10, id);
    return checked(guest::call(c, base() + kActorOf, a, sp + 0x10, 0, 0, 0, sp));
}

uint8_t owner(::Ctx* c, uint64_t actor) {
    return static_cast<uint8_t>(guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kOwnerOf), actor));
}

void set_owner(::Ctx* c, uint64_t actor, uint8_t index) {
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint8_t>(sp + 0x10, index);
    guest::call(c, guest::rd<uint64_t>(guest::rd<uint64_t>(actor) + kSetOwner), actor, sp + 0x10, 0, 0, 0, sp);
}

int index_of(int node) {
    const auto it = st().index.find(node);
    return it == st().index.end() ? -1 : it->second;
}

int node_of_index(uint8_t index) {
    for (const auto& [node, i] : st().index)
        if (i == index) return node;
    return -1;
}

std::vector<Hold>::iterator find_hold(uint32_t key) {
    std::vector<Hold>& v = st().holds;
    return std::find_if(v.begin(), v.end(), [key](const Hold& h) { return h.key == key; });
}

void queue_free(const Hold& h, const char* why, double due) {
    const int index = index_of(h.node);
    if (index < 0) return;   // never written: nothing to free
    st().frees.push_back(Free{h.key, h.actor, h.node, static_cast<uint8_t>(index), due, why});
}

// The authority: the byte of one hold names its node (or the reason it cannot yet, retried each kRetryEvery).
void write(::Ctx* c, Hold& h, double now) {
    const int index = index_of(h.node);
    if (index < 0) {
        if (!h.waits) NXLOG_W(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) for n%u's %s: its Link Play index is not known "
                              "yet; the byte waits", h.key, h.actor, h.node, cause_text(h.causes));
        h.waits = true;
        h.next = now + kRetryEvery;
        return;
    }
    const uint64_t actor = actor_of(c, h.actor);
    if (!actor) {
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) for n%u's %s is not in this world: no byte to write", h.key,
                h.actor, h.node, cause_text(h.causes));
        h.written = true;
        return;
    }
    const uint64_t sp = guest::scratch(c);
    guest::wr<uint16_t>(sp + 0x10, h.actor);
    const uint32_t here = talk::character_key(c, sp + 0x10, sp);
    if (here != h.key) {
        NXLOG_W(kTag, "Co-op ownership: actor 0x%04x is character 0x%08x here, not n%u's 0x%08x: no byte written", h.actor, here,
                h.node, h.key);
        h.written = true;
        return;
    }
    const uint8_t before = owner(c, actor);
    if (before == index) {
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) for n%u's %s: byte 0x%02x names it already", h.key, h.actor,
                h.node, cause_text(h.causes), before);
        h.written = true;
        return;
    }
    if (own_holds(before)) {   // the authority's own event holds it: written once that is over (its end frees the byte)
        if (!h.waits) NXLOG_W(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) for n%u's %s: the authority's own event holds it "
                              "(byte 0x%02x); waits", h.key, h.actor, h.node, cause_text(h.causes), before);
        h.waits = true;
        h.next = now + kRetryEvery;
        return;
    }
    set_owner(c, actor, static_cast<uint8_t>(index));
    const uint8_t after = owner(c, actor);
    const int was = before == kFree ? -1 : node_of_index(before);
    if (after == index)
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) given to n%u (index %d) for its %s: byte 0x%02x -> 0x%02x%s",
                h.key, h.actor, h.node, index, cause_text(h.causes), before, after,
                before == kFree ? "" : was >= 0 ? " (was another member's, with no claim of ours: stale)" : " (was an unknown index)");
    else
        NXLOG_W(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) for n%u (index %d): the setter left byte 0x%02x (was 0x%02x)",
                h.key, h.actor, h.node, index, after, before);
    h.written = true;
}

// The authority: a let-go's byte goes back to 0xff, only while it still names that member.
void free_now(::Ctx* c, const Free& f) {
    const uint64_t actor = actor_of(c, f.actor);
    if (!actor) {
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) after n%u's %s: not in this world, nothing to free", f.key,
                f.actor, f.node, f.why.c_str());
        return;
    }
    const uint8_t before = owner(c, actor);
    if (before != f.index) {
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) after n%u's %s: byte 0x%02x, not its index %u: left as it is%s",
                f.key, f.actor, f.node, f.why.c_str(), before, f.index,
                before == kFree ? " (its talk-end entry freed it)" : " (another holder)");
        return;
    }
    set_owner(c, actor, kFree);
    NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) freed after n%u's %s: byte 0x%02x -> 0x%02x", f.key, f.actor,
            f.node, f.why.c_str(), before, owner(c, actor));
}

}  // namespace

uint8_t own_index() {
    const uint64_t nm = guest::deref(guest::deref(base() + layout::kOwnMemberIndexRef));
    uint8_t own = kFree;
    return nm && guest::read(nm + layout::kOwnMemberIndex, own) ? own : kFree;
}

int node_of(uint8_t index) { return node_of_index(index); }

int member_index(int node) { return index_of(node); }

void learn_index(int node, uint8_t index, const char* from) {
    if (!link::is_authority() || node == link::self()) return;
    State& s = st();
    const uint8_t own = own_index();
    if (index > kIndexMax || index == own) {
        refuse::say(kBadIndex, node, "Link Play index %u in its %s (the authority's is %u): not used; kept %d", index, from, own,
                    index_of(node));
        return;
    }
    const auto it = s.index.find(node);
    if (it != s.index.end() && it->second == index) return;
    NXLOG_I(kTag, "Co-op ownership: n%d is Link Play index %u (its %s)%s", node, index, from,
            it == s.index.end() ? "" : journal::fmt(", was %u", it->second).c_str());
    s.index[node] = index;
    for (Hold& h : s.holds)
        if (h.node == node) h.written = false;   // written again with the index it has now
}

void hold(int node, uint32_t key, uint16_t actor, Cause cause) {
    if (!link::is_authority() || node < 0 || node == link::self() || !key || !actor) return;
    State& s = st();
    const uint8_t bit = static_cast<uint8_t>(cause);
    if (key & kOtherKey) return;   // no owner byte in its class: the host's apply tests nothing it could pass
    for (size_t i = 0; i < s.frees.size();)
        if (s.frees[i].key == key) {
            NXLOG_I(kTag, "Co-op ownership: character 0x%08x: the free after n%u's %s called off: n%d holds it for its %s", key,
                    s.frees[i].node, s.frees[i].why.c_str(), node, cause_text(bit));
            s.frees.erase(s.frees.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    const auto it = find_hold(key);
    if (it == s.holds.end()) {
        s.holds.push_back(Hold{key, actor, static_cast<uint8_t>(node), bit});
        return;
    }
    if (it->node != node) {
        NXLOG_W(kTag, "Co-op ownership: character 0x%08x: n%u's hold (%s) replaced by n%d's (%s)", key, it->node,
                cause_text(it->causes), node, cause_text(bit));
        *it = Hold{key, actor, static_cast<uint8_t>(node), bit};
        return;
    }
    it->causes |= bit;
    if (it->actor != actor) {
        NXLOG_W(kTag, "Co-op ownership: character 0x%08x of n%d: actor 0x%04x now, was 0x%04x", key, node, actor, it->actor);
        it->actor = actor;
        it->written = false;
    }
}

void let_go(int node, uint32_t key, Cause cause, const char* why) {
    if (!link::is_authority()) return;
    State& s = st();
    const auto it = find_hold(key);
    if (it == s.holds.end() || it->node != node) return;
    it->causes &= static_cast<uint8_t>(~static_cast<uint8_t>(cause));
    if (it->causes) return;   // its other claim still holds it
    if (it->written) queue_free(*it, why, qpc::seconds() + kClearAfter);
    else NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) let go by n%d (%s) before its byte was written", key,
                 it->actor, node, why);
    s.holds.erase(it);
}

namespace {

// The authority's own event setup, refused by the game (w28 clear): the characters whose byte names a member with no live claim on
// them are taken for this event now, and the setup made ready, when that was the only reason (see the header).
void setup_stale(::Ctx* c) {
    if (c->x[28] & 1) return;   // ready: nothing held it
    const uint8_t own = own_index();
    const uint64_t runner = c->x[19];
    if (own == kFree || !guest::ok(runner + kRunActorCount, 8) || !guest::ok(runner + kRunSlot, 1)) return;
    const uint64_t list = guest::rd<uint64_t>(runner + kRunActors), count = guest::rd<uint64_t>(runner + kRunActorCount);
    if (!count || count > kMaxRunActors || !guest::ok(list, count * 2)) return;
    const uint16_t event = guest::rd<uint16_t>(runner + kRunEvent);
    struct Stale {
        uint64_t actor;
        uint32_t key;
        uint16_t id;
        uint8_t by;
        int node;
    };
    std::vector<Stale> stale;
    State& s = st();
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t id = list + i * 2;
        const uint16_t v = guest::rd<uint16_t>(id);
        const uint32_t kind = v >> 12;
        if ((v & 0x800) || kind < 1 || kind > 4) continue;   // as 0x476100 skips them
        const uint64_t actor = actor_at(c, id);
        if (!actor) return;   // not in this world: the game's answer stands
        const uint8_t by = owner(c, actor);
        if (by == kFree || by == own) continue;
        const uint32_t key = talk::character_key(c, id);
        const int node = node_of_index(by);
        const auto h = key ? find_hold(key) : s.holds.end();
        const bool live = h != s.holds.end() || (key && (talk::holder_elsewhere(key) >= 0 || scenes::holder_elsewhere(key) >= 0));
        if (!key || node < 0 || live) {   // no lock key (not ours to judge), an index we never gave, or a claim that still holds it
            journal::Rec(journal::Area::Event, "event setup")
                .in("event=%u, the authority's own: character 0x%04x (0x%08x) byte 0x%02x (n%d)", event, v, key, by, node)
                .out("not ready, as the game said: %s", !key ? "no lock key" : node < 0 ? "an index of no member" : "a live claim holds it");
            return;
        }
        stale.push_back(Stale{actor, key, v, by, node});
    }
    if (stale.empty()) return;   // refused for another reason: the game's answer stands
    for (const Stale& x : stale) {
        double due = 0.0;
        std::erase_if(s.frees, [&](const Free& f) { return f.key == x.key && (due = f.due, true); });
        set_owner(c, x.actor, own);
        NXLOG_I(kTag, "Co-op ownership: character 0x%08x (actor 0x%04x) taken for the authority's event %u: byte 0x%02x (n%d, no claim "
                "left%s) -> 0x%02x; a talk-end entry of n%d's for it after this is dropped", x.key, x.id, event, x.by, x.node,
                due > 0.0 ? journal::fmt(", its free was due in %.1f s", due - qpc::seconds()).c_str() : ", no free queued",
                owner(c, x.actor), x.node);
    }
    c->x[28] |= 1;
    journal::Rec(journal::Area::Event, "event setup")
        .in("event=%u, the authority's own: %zu character(s) still named a member with no claim on them", event, stale.size())
        .out("ready: taken for this event")
        .note("the game said not ready (it would show its busy line)");
}

}  // namespace

int on_setup_ready(::Ctx* c) {
    if (link::in_session() && link::is_authority()) {
        setup_stale(c);
        return 0;
    }
    // Only where both role rows answered: otherwise this setup ran the visitor branch (its asks), whose answer stands.
    if (!link::in_session() || !answers::answers_host(kSetupRole[0]) || !answers::answers_host(kSetupRole[1]))
        return 0;
    const uint64_t runner = c->x[19];
    if (!guest::ok(runner + kRunActorCount, 8) || !guest::ok(runner + kRunSlot, 1)) return 0;
    const uint64_t list = guest::rd<uint64_t>(runner + kRunActors), count = guest::rd<uint64_t>(runner + kRunActorCount);
    if (count > kMaxRunActors || (count && !guest::ok(list, count * 2))) return 0;   // the game's own answer
    const uint16_t event = guest::rd<uint16_t>(runner + kRunEvent);
    const uint8_t slot = guest::rd<uint8_t>(runner + kRunSlot);
    const bool game = c->x[28] & 1;
    uint32_t n = 0;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t id = list + i * 2;
        const uint16_t v = guest::rd<uint16_t>(id);
        const uint32_t kind = v >> 12;
        if ((v & 0x800) || kind < 1 || kind > 4) continue;   // as 0x476100 skips them
        ++n;
        const uint64_t actor = actor_at(c, id);
        if (!actor) {
            refuse::say(kSetupAbsent, -1, "event %u slot %u: character 0x%04x is not in this world (the game said %s): not ready", event,
                        slot, v, game ? "ready" : "not ready");
            c->x[28] &= ~uint64_t{1};
            return 0;
        }
        const uint32_t key = talk::character_key(c, id);
        int holder = key ? talk::holder_elsewhere(key) : -1;
        const char* what = "holds its talk";
        if (holder < 0 && key) {
            holder = scenes::holder_elsewhere(key);
            what = "plays an event with it";
        }
        if (!key) {   // no lock key (census C-65): the game's own byte, which the authority's broadcasts keep
            const uint8_t by = owner(c, actor), own = own_index();
            if (by != kFree && by != own) {
                refuse::say(kSetupHeld, -1, "event %u slot %u: character 0x%04x has no lock key; Link Play index %u holds it (own %u, "
                            "the game said %s): not ready", event, slot, v, by, own, game ? "ready" : "not ready");
                c->x[28] &= ~uint64_t{1};
                return 0;
            }
            continue;
        }
        if (holder >= 0) {
            refuse::say(kSetupHeld, holder, "event %u slot %u: character 0x%04x (0x%08x): n%d %s (the game said %s): not ready", event,
                        slot, v, key, holder, what, game ? "ready" : "not ready");
            c->x[28] &= ~uint64_t{1};
            return 0;
        }
    }
    c->x[28] |= 1;
    SetupLine& l = st().setup;
    const double now = qpc::seconds();
    if (l.event != event || !l.ready || l.game != game || now - l.at >= kSetupLogEvery) {
        journal::Rec rec(journal::Area::Event, "event setup");
        rec.in("event=%u slot=%u characters=%u, a member (host branch)", event, slot, n)
            .out("ready: none held by another player's talk or event")
            .note("the game said %s", game ? "ready" : "not ready");
        if (!game) rec.ok(false);
        l = SetupLine{event, true, game, now};
    }
    return 0;
}

int on_apply_test(::Ctx* c) {
    if (!link::in_session() || !link::is_authority()) return 0;
    const uint64_t at = c->x[31] + kApplyActor, from = c->x[29] - kApplySender;
    if (!guest::ok(at, 2) || !guest::ok(from, 1)) return 0;
    const uint16_t id = guest::rd<uint16_t>(at);
    const uint8_t sender = guest::rd<uint8_t>(from);
    const int node = node_of_index(sender);
    State& s = st();
    const auto it = std::find_if(s.holds.begin(), s.holds.end(), [id](const Hold& h) { return h.actor == id; });
    const std::string ours =
        it == s.holds.end() ? std::string("none") : journal::fmt("n%u's %s", it->node, cause_text(it->causes));
    if (c->x[0] & 1) {
        const size_t frees = s.frees.size();
        std::erase_if(s.frees, [id, node](const Free& f) { return f.actor == id && f.node == node; });
        journal::Rec(journal::Area::Service, "talk-end entry")
            .in("actor=0x%04x sender index %u (n%d), our claim: %s", id, sender, node, ours.c_str())
            .out("applied: the owner byte named the sender (now free)%s",
                 frees != s.frees.size() ? "; our pending free of it is done by this apply" : "");
        if (it != s.holds.end() && it->node == node) it->written = false;   // still held (a chained event): named again next frame
        return 0;
    }
    const uint64_t actor = actor_at(c, at);
    const uint8_t by = actor ? owner(c, actor) : kFree;
    if (actor && by == kFree && (talk::character_key(c, at) & kOtherKey)) {   // the game's own: no owner byte in this class
        journal::Rec(journal::Area::Service, "talk-end entry")
            .in("actor=0x%04x sender index %u (n%d)", id, sender, node)
            .out("skipped by the game: its class has no owner byte (an \"other\" talk target)");
        return 0;
    }
    refuse::say(kEntryDropped, node, "talk-end entry of actor 0x%04x from index %u dropped whole (job, item take, creature changes): "
                "the owner byte is 0x%02x; our claim: %s", id, sender, by, ours.c_str());
    return 0;
}

int on_apply_bypass(::Ctx* c) {
    if (!link::in_session() || !link::is_authority() || !(c->x[8] & kApplyNoTest)) return 0;
    const uint64_t at = c->x[31] + kApplyActor;
    journal::Rec(journal::Area::Service, "talk-end entry")
        .in("actor=0x%04x flags=0x%08x", guest::ok(at, 2) ? guest::rd<uint16_t>(at) : 0u, static_cast<uint32_t>(c->x[8]))
        .out("applied with no owner test (flag bit 25)");
    return 0;
}

void tick(::Ctx* c) {
    if (!c || !link::in_session() || !link::is_authority()) return;
    State& s = st();
    const double now = qpc::seconds();
    for (Hold& h : s.holds)
        if (!h.written && now >= h.next) write(c, h, now);
    for (size_t i = 0; i < s.frees.size();)
        if (now >= s.frees[i].due) {
            const Free f = s.frees[i];
            s.frees.erase(s.frees.begin() + static_cast<std::ptrdiff_t>(i));
            free_now(c, f);
        } else {
            ++i;
        }
}

void on_member(int node, bool joined, bool self) {
    State& s = st();
    if (self) {   // a new session, or none: nothing of the old one holds (the game resets its own bytes with its session)
        s = State{};
        return;
    }
    if (joined) return;
    const double now = qpc::seconds();
    // A leaver's frees queued before the leave are due now too: its talk ended or its claim was given up just before (the lease part
    // runs first on a leave: its talk claim's give-up let_go queued a free kClearAfter later), and no talk-end entry of it comes any
    // more. Before, the host's talk or event with that creature met the game's busy line for those 30 s, and the authority's setup
    // could not take the byte (an index of no member once the index below is erased).
    size_t early = 0;
    for (Free& f : s.frees)
        if (f.node == node && f.due > now) {
            f.due = now;
            f.why += ", due now: its member left";
            ++early;
        }
    if (early) NXLOG_I(kTag, "Co-op ownership: n%d left: %zu queued free(s) of its characters run now", node, early);
    for (const Hold& h : s.holds)
        if (h.node == node && h.written) queue_free(h, "leave", now);   // no entry of it comes any more
    std::erase_if(s.holds, [node](const Hold& h) { return h.node == node; });
    s.index.erase(node);
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::charown

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's actor (co-op robustness plan 1.1, slice R3): who caused what the authority runs now. The authority runs
// game code that knows only its own player (player 1 there), for every member: a member's notice posted in its scheduler, a quest ask,
// a request's close and world part. What that code queues and runs (the content records, their scenes, warps, pushes and releases) is
// the member's, and every part that decides "whose is this" asks here instead of keeping its own origin.
// RE: modding-docs coop-v2/robustness/RE-Q1-Q25.md (Q25 the run queue's six callers, Q1 the leaf table).
//
// The context (pkp_coop_actor.cpp):
//   - Scope: the authority, while it applies something a member caused (the intents' apply, pkp_coop_intents.cpp, one place for
//     every kind; a request's world part, pkp_coop_requests.cpp). Nestable; the innermost wins.
//   - Record tags: a record put into the contents scheduler's run queue (entry 0x1350c0; its six callers, all direct) gets a cause,
//     in this order:
//       1. a Scope is open: its cause;
//       2. the notifier queued it (returns 0x13552c / 0x13559c) while a tagged record runs: Chain, the running record's cause. A
//          record's own actions queue only through notices they post, inside its 0x131200 run (RE-Q1-Q25 25.3, verified static);
//          the run's end has no site yet (25.4: midhook 0x134be8 needs a re-lift), so the running record is let go once a frame
//          and a notice later in the same frame (a scene's end, a player's action) could be read as its chain: the parent must
//          still be queued (record + 0x2c bit 1, cleared by 0x134b80 when it finishes) and every chain line says so;
//       3. a poller queued it (returns 0x13491c / 0x134a1c / 0x134b1c): Credit, its condition's leaves against the ledger (below),
//          the newest credit within kCreditKeep;
//          and none: Check, a widened party leaf in its condition that a teammate meets now and the authority's own player does not
//          (pkp_coop_party_check.cpp; only the leaf kinds whose layout is read);
//       4. the resume 0x132a40 queued it (return 0x132ba0, a content entry's load re-queues a saved record at its pc): the
//          authority's own, no cause was ever saved; one Info line, no refusal;
//       5. none: the authority's own (its player is player 1 there), said once per record with its condition words (refuse
//          "actor.none").
//     A queue that is full (count u32 SC+0x119f74 >= capacity u32 SC+0x119f70: 0x1350c0's only refusal; the notifier then unlinks
//     the record) is refused with a line (refuse "queue.full"). A tag lives while its record is queued, kKeep at most; a full table
//     drops its oldest (refuse "actor.tags_full").
//   - now(): the open scope's cause, else the running record's tag. member_now(): that, and its node is a member.
//   - A record that runs for a member credits its own (entry, id) and its entry (Record, Content): the polled records of the same
//     content that test "record n has run" or the content's flags, vars and timers (leaves 0x1, 0xa, 0x1e, 0x14, 0x1f) are that
//     member's too.
// The ledger (pkp_coop_actor_ledger.cpp): shared writes the authority made for a member, keyed by domain and id (the leaf table
// pkp_coop_actor_leaves.inc says which leaf reads which). The ledger ends with the session.
//
// Consumers: the record claims (pkp_coop_claims_grant.cpp: a record a member caused through the ledger or a check waits for that
// member's own claim), the warps and push (pkp_coop_warp.cpp: sent to the member), the escorts' "released again" rule (pkp_coop_follow.cpp), the
// gate refusal's line (pkp_coop_travel.cpp). Every decision line names the cause with name().
//
// Lines (tag "Co-op actor:"): queued for <cause> (<source>), runs for <cause> (first run per record), resumed (no saved cause),
// queued with no actor (refuse actor.none), the queue full (refuse queue.full), credit <domain> <id> for <cause>, credit table
// full.
#pragma once
#include <cstdint>
#include <string>

#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::actor {

// Why the authority runs it for that player.
enum class Why : uint8_t {
    Notice,     // a member's notice posted here (talked to, event ended, object used, fed)
    Talk,       // a member's first talk (the newcomer's befriend)
    QuestAsk,   // a member's quest ask applied here
    Outcome,    // a member's finished request: its close and world part
    Shared,     // a member's shared state applied here (a move, an item, a story flag, a purchase)
    Chain,      // queued by a record that runs for that player
    Run,        // a record that ran for that player (its Record / Content credits)
    Credit,     // queued by a poller; its condition reads a write the ledger holds for that player
    Check,      // queued by a poller; its condition holds a leaf the party rows widen that this player met and the authority's did not
    RanHere,    // a record the authority itself ran for that player (its Record / Content credits): a poller's record that reads it is
                // that player's as a Chain, not a Credit, since that player's copy was spent there, not run, and asks for nothing
};

struct Cause {
    int node = -1;          // the player's node; -1: nobody (the authority's own)
    Why why = Why::Notice;
    uint32_t ref = 0;       // what it names: the intent's a (data id, quest id, request id), a credited id, a chain's record id
    uint32_t seq = 0;       // the intent's sequence (0: none)
};

// The authority, while it applies what a member caused: everything the game queues inside is that member's.
class Scope {
public:
    explicit Scope(const Cause& c);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

bool now(Cause* out);          // the open scope's cause, else the running record's tag; false: none
bool tag_of(uint64_t record, Cause* out);   // the cause a queued record was tagged with (on the authority); false: none
bool member_now(Cause* out);   // now(), and its node is a member (not this process)
std::string name(const Cause& c);   // "n2 (Name) notice 137 seq 37", for every line that names a cause
const char* why_name(Why w);

// The record whose actions run now (0x131200 named it this frame): its content entry index, content id (0: not readable), id.
struct Record {
    uint32_t entry = 0, id = 0;
    uint16_t content = 0;
};
bool running(Record* out);
uint64_t running_record();   // that record's address (on every process; 0: none since the frame's tick)

// The ledger's domains (RE-Q1-Q25 Q1: the leaves of the contents evaluator; a quest's state, an ability and a scene's played bit
// are read by no leaf, so nothing credits them).
enum class Domain : uint8_t { Request, StoryFlag, Skill, Item, Purchase, Resident, Follower, Record, Content, Counter };
const char* domain_name(Domain d);
// The authority wrote key of domain d for c's player (a member's cause only; the newest per (d, key) is kept). Record: entry << 32 |
// record id; Content: the entry index; the others: the id.
void credit(Domain d, uint64_t key, const Cause& c);
// The record's condition (record + layout::kContentsRecCond): the newest credit kCreditKeep or less old that one of its leaves
// reads; *out the cause (why Credit, ref the id), *what a line's text for it ("leaf 0x9c4 reads request 137, credited 37.2 s ago").
bool credit_of(uint64_t record, Cause* out, std::string* what);

// The hook sites (pkp_coop.cpp), each returns 0 but the first. Entry 0x1350c0: the queued record's cause, on the authority (the
// order above). Entry 0x131200: the record whose actions run from now.
int on_record_queued(::Ctx* c);
int on_record_run(::Ctx* c);

void tick();                              // once a frame: the running record is let go, spent tags and old credits are dropped
void on_member(int node, bool joined);    // a node left: its tags and credits go
void on_session_change(bool joined);      // the ledger and the tags end with the session
void reset();

// For pkp_coop_actor.cpp only: the ledger's side of the tick, a leaver and a session (pkp_coop_actor_ledger.cpp).
namespace detail {
void ledger_tick();
void ledger_drop(int node);
void ledger_reset();
void ledger_clear(Domain d, uint64_t key);   // the authority's own write of key: its credit (if any) ends
}  // namespace detail

}  // namespace nxrt::games::pkp::coop::actor

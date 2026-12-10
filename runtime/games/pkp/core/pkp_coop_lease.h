// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's claims (co-op robustness plan, module lease). Every hold one process keeps for a player (a talk lock
// and scene routes; later escorts, votes, object owners, asks) is a claim here: a kind, a key, an owner node, a ttl and a check
// against the real state, so no hold outlives the player, the message or the session it was for. Nothing ends only on a message.
//
// Rules (the model for every kind):
//   - Each ttl a claim is looked at, and a beaten claim also as soon as its owner has been silent for a ttl (so a lost owner is given
//     up one ttl after its last beat, not up to two). A beaten kind (cross-process: the owner says "I still hold it" in a ClaimBeat)
//     whose owner has not beaten it within the ttl is given up ("no beat") unless check() says Yes. Otherwise check(): Yes renews; No
//     gives up;
//     Unknown renews and is counted, and renew_max consecutive Unknowns give it up anyway (progress over safeguards; 0: Unknown
//     renews for ever, so a beaten kind with no real-state check lives exactly as long as its beats). Only Yes resets the count; a
//     beat is the owner's liveness, not the state's, so it does not.
//   - The owner node left the session: every claim it owns is given up at once ("owner left"), so a player who drops out ends all
//     of its claims in one step (drop-in / drop-out).
//   - This process joined or left a session: every claim ends ("session"), with no give-up action (the channel it would tell is
//     gone): no claim outlives its session.
//   - The clock stops while this process is in its own trip window (pkp_coop_entry.cpp: its save block reloads and it hears little)
//     and gives every claim kGrace after the window ends, so this process's own area move never gives up the others' claims. An
//     owner whose beat says it is in its own window has its claims kept up to kWindowMax, then the rules above decide.
//   - A full table (kMax) gives up its oldest claim: take() never fails, a claim never blocks.
//   - give_up() is the kind's own release path; the claim is out of the table before it runs, so it may take or end claims. A kind
//     whose give-up writes save memory sets trip_safe false: inside this process's trip window it waits for the window's end.
// Beats (pkp_coop_lease_beat.cpp): the owner calls beat_mine() while it holds a claim (once a frame is fine: it only marks); every
// kBeatEvery the marks go to the authority in one ClaimBeat, on a route the trip window does not hold. On the authority itself a
// mark beats its own claim at once. The cross-process claims live on the authority; a member keeps none of another's today.
//
// Lines (tag "Co-op lease:"): taken, taken again / replaced, ended, beaten late, check renewed (first and every 10th), given up (W),
// clock paused / resumed, an owner's window, and every kSummaryEvery while any claim is older than kSummaryAge a summary line and one
// line per such claim. A beat for a claim its sender does not own is refused (refuse "lease.beat_unheld").
#pragma once
#include <cstdint>
#include <vector>

#include "nxrt/abi.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop::lease {

// The kinds' ids on the wire (ClaimBeat): one per kind, never reused. A later slice adds its kind here.
enum class KindId : uint8_t {
    Talk = 1,   // the talk lock (pkp_coop_talk.cpp): key = the character key, owner = the node that holds its talk
    Vote = 2,   // the group's area vote (pkp_coop_vote.cpp): key = the vote's id, owner = the presser's node
    // 3 and 4 were the routed scenes' kinds (route, owed), gone with slice R14: never reused
    Escort = 5,     // an escort (pkp_coop_follow.cpp): key = the creature's data id, owner = the authority (local; checked against its
                    // owning story step)
    EscortAsk = 6,  // a member's ask about an escort (pkp_coop_follow.cpp): key = data id | op << 16, owner = that member (local; re-sent
                    // until the authority's record answers it)
    // a filed Save and Quit (pkp_coop_drop.cpp): leaving on the authority, key = the member's node, beaten by it while its leave is
    // filed; closing on a member (local), key 0, owner = the authority, ended by DropRevoke or the session's end
    DropLeaving = 20,
    DropClosing = 21,
    // a member's area entry pull (pkp_coop_entry.cpp, local): key = the entry's epoch, owner = this process; given up = synced anyway
    EntryPull = 22,
    // The bounded asks (pkp_coop_lease_ask.h; local on the asker, never beaten; ids 70..89): each sent again until it is answered,
    // given up after its family's tries. Key 0 unless said.
    StockAsk = 70,      // a member asks the authority's shop stock (pkp_coop_stock.cpp)
    BagsHello = 71,     // a member's first BagRecord, until the authority's BagRestore (pkp_coop_bags.cpp)
    SaveHello = 72,     // a member's SaveHave hello, until a SaveOffer (pkp_coop_savecopy.cpp)
    StageAsk = 73,      // a member's StageAsk, until a StageTable (pkp_coop_stage.cpp): key = the family's wire id
    // The reconcile's bounded asks (local, never beaten; ids 40.. kept apart from the other slices' kinds):
    DigestAsk = 40,   // a member asks the authority for a differing domain's entries (pkp_coop_digest.cpp): key = the domain id
    CatchUp = 41,     // the authority's catch-up chases a quest behind a member's state (pkp_coop_story_catchup.cpp): key = the quest id
    StepWrite = 42,   // a member's step writes a state the setter did not take (pkp_coop_story_steps.cpp): key = the quest id
    // drop-in / drop-out (ids 60..69): a joiner's sequence on the authority (pkp_coop_join.cpp, local): key = the joiner's node, owner
    // = that node; given up = the steps not reached by then fail with their line, its leave ends it at once
    Join = 60,
    // a member's content record claim (pkp_coop_claims.cpp): key = content << 48 | its sorted index << 32 | its id, owner = that
    // member, taken at the grant and beaten by it while the record runs there (ids 160.. this slice's)
    Record = 160,
};

enum class Live : uint8_t { Yes, No, Unknown };

struct Kind {
    KindId id;
    const char* name;                                             // "talk": the lines' word for it
    double ttl;                                                   // seconds between looks at a claim
    bool beaten;                                                  // its owner beats it (cross-process); false: local, renew()ed by code
    Live (*check)(uint64_t key, int owner);                       // the real state; null: Unknown
    void (*give_up)(uint64_t key, int owner, const char* why);   // the kind's release path (the claim is already out); may be null
    uint8_t renew_max;                                            // consecutive Unknowns before giving up; 0: none
    bool trip_safe;                                               // give_up may run inside this process's trip window
};

using Id = uint32_t;   // 0: none

// give_up()'s why when the owner node left the session (on_member): a kind tells a leave from a silence by it.
inline constexpr const char* kOwnerLeft = "owner left";

// A claim of kind k on key for owner (a node). An equal (kind, key) is replaced (its old owner logged). Never fails.
Id take(const Kind& k, uint64_t key, int owner);
// The owner's code says the claim is live (a local kind's renew; a beaten kind's local beat): its next look is a ttl from now.
void renew(Id id);
// A normal end (the hold was let go): logged with why and the age; false when there was no such claim. No give-up action runs.
bool end(Id id, const char* why);
// The claim of kind k on key (0: none), and its owner.
Id find(const Kind& k, uint64_t key);
bool held(const Kind& k, uint64_t key, int* owner = nullptr);
// The owner's word from its last beat (beat_mine's word, the kind's own meaning); 0 before any beat or for no such claim.
uint32_t word(Id id);
// A claim's generation: per (kind, key) a counter that goes up by one at every take() of it (a replace too) and never goes back, so a
// message made for an earlier claim of the same key is told from the current one. 0 for no such claim. gen_of: the counter of a
// (kind, key) whether or not a claim lives on it now (0: never taken).
uint32_t gen(Id id);
uint32_t gen_of(const Kind& k, uint64_t key);
// The authority: a message `what` from node about the claim of kind k on key says it holds generation gen. False (refuse
// "claim.stale_gen", flight claim op 4, both generations in the line) when that claim is node's and has another generation; true for
// gen 0 (the sender does not know it), no such claim here or another owner (the callers' own paths say that).
bool gen_ok(int node, const Kind& k, uint64_t key, uint32_t gen, const char* what);
// Gives one claim up by the authority's own call (its give-up action runs, the line says why); false when there was no such claim.
bool give_up_claim(Id id, const char* why);
// The consecutive Unknown looks of a claim (what renew_max counts; 0 also for no such claim): the bounded asks' try count.
uint32_t unknowns(Id id);
// The claims of one kind, for a newcomer's copy (key and owner, oldest first).
struct Entry {
    uint64_t key;
    int owner;
};
std::vector<Entry> list(const Kind& k);
// The claims one node owns, oldest first (a leaver's and a joiner's look, pkp_coop_join.cpp): its kind's id and name, the key.
struct Owned {
    KindId kind;
    const char* name;
    uint64_t key;
};
std::vector<Owned> owned(int node);
// Gives up every claim node owns (each with its own "given up" line and the kind's release path); how many. A leaver's
// ("owner left", on_member) and a joiner's that a node of the same number left behind.
size_t give_up_owned(int node, const char* why);

// The owner side: this process still holds (kind, key); it goes out in the next ClaimBeat (on the authority: beaten at once).
// word: what the kind tells the authority with each beat (a record claim: its run's pc + 1, 0 while it waits); the latest wins.
// gen: the generation of the claim the owner was granted (0: not known: the authority does not test it); it goes out with the beat.
void beat_mine(const Kind& k, uint64_t key, uint32_t word = 0, uint32_t gen = 0);
// ClaimBeat (pkp_coop_link.cpp).
void on_beat_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);

// Looks, give-ups, beats out, summaries (once a frame, in and out of the trip window; it works at 4 Hz).
void tick();
// The channel's member events (pkp_coop_link.cpp): a node that left gives up all it owns; this process's own join or leave ends all.
void on_member(int node, bool joined);
void on_session_change(bool joined);
void reset();
// The authority: node's last beat said it is in its own trip window (its load), and that window is not older than kWindowMax.
bool in_window(int node);

// For pkp_coop_lease_beat.cpp only: the registry's side of a beat.
namespace detail {
void beaten(int node, uint8_t kind, uint64_t key, uint32_t word, uint32_t gen = 0);   // a beat from node for (kind, key), with its word
                                                                                    // and the generation it holds (0: unknown)
void in_window(int node, bool in);                        // node's beat says whether it is in its own trip window
void beat_tick();                                         // the marks out, every kBeatEvery
void beat_reset();
}  // namespace detail

}  // namespace nxrt::games::pkp::coop::lease

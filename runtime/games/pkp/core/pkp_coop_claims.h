// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's record claims (co-op robustness plan, slice R14, stage V4): every process runs its own player's
// content records, and a record runs on one process only, the one the authority granted it to. RE: modding-docs
// coop-v2/robustness/RE-A4-A5.md (A5: the park at 0x1350c0), quests/QUEST-START-RE.md (the content entry and its sorted records).
//
// The contents scheduler SC (pkp_coop_actor.cpp header): a matched record sits in a run slot {+0 the record, +8 u32 pc, +0xc u32
// count, +0x10 the command} with its queued bit (record u16 +0x2c bit 1) set; 0x1350c0(SC, slot) puts it into the run queue, and
// x0 = 1 with nothing queued leaves it parked in its slot: the slot and the queued bit keep the matcher off it (no second run here)
// and nothing in the run loop waits on it (A5.2). So at 0x1350c0's entry (after the feed and the actor, which only count and tag):
//   - a record queued by the notifier for a per-player notice (the posters' kLocal rows: a stage entry, the input mode, a pane, the
//     own clock; its warps and pushes move this process's player) runs on every process as the game queues it, with no claim;
//   - a member parks every other record and asks the authority for it (RecordClaim: the key, how it was queued, its mode). Granted,
//     it inserts the record itself (the hook lets that one call through) and the record runs here; refused (another process holds
//     or ran it, or the authority gave the claim up), it is spent as 0x131200's end spends a record (rec u16 +0x22 + 1; mode 1 and
//     no u64 +0x30: done bit +0x2c bit 0 and progress +0xe bit 0; progress +0xc 0 / +0xd 0 for mode 1, +0xc 2 for mode 0; progress
//     +0xe bit 1, the "ran" bit 0x1266a0 reads, as the game's queue 0x133020 / 0x132a40 sets it), unlinked
//     from its trigger list (0x132f00(0x134e2c(SC, rec), rec, 0), which keeps a mode-1 record) and its slot cleared. It ends the
//     claim with RecordEnd once its run is over (ran: +0x22 went up; not run: the queue refused it or the slot was emptied, a
//     scheduler reset 0x134580 or an area load).
//   - on both sides a record its save resumes (0x132a40, inside its content's load 0x131da0) is parked unkeyed and keyed once its
//     entry is loaded (status 2) outside the trip window: the entry's sorted records are still filling at the resume, so a key
//     taken there may name another record. Then, on a member: with an open ask or claim of its own on that key it continues that
//     one (a run cut by a reset or a load goes on at its saved pc, no end is sent); a mode-0 run of its own that already ended
//     unfinished is asked again; any other resume is the authority's: spent here. On the authority: held or spent as its own
//     queued records are (below), else inserted and run here.
//   - a member's own mode-0 run that an area load or a scheduler reset cuts (its content went, or the flush 0x134580 took it out
//     of the queue and its trigger list) ends its claim (Lost / NotRun, so the key is free on the authority) and is kept with its
//     last pc for the visit: a visitor's save never loads STGDAT, so the game's own resume would never bring it back there (on
//     the authority it does). Once its content is loaded here again (a fresh record, listed, progress 0) the member resumes it at
//     that pc through 0x132a40 itself; the queue comes back as a resume and is asked again, so the authority picks one runner (a
//     key that ran or is held elsewhere is refused and spent here). A new queue of the key by the game starts it over instead.
//   - the authority answers each ask from its own state: a member's claim (lease kind "record", taken at the grant, beaten by its member while
//     the record waits or runs there, renewed by its re-asks until the grant reaches it), its own runs (from its own 0x1350c0 to the queued bit's clear), the keys that
//     ran this session (a mode-0 record ran once; a mode-1 one may run again kRepeatGap after another node's run), its own copies
//     it parked, and its own save: a mode-0 record this save has done (progress 2) is refused as ran, whichever session ran it. The
//     session's keys alone let a member run again a record the group finished before (its own save still has it open) and its
//     story talks were then made here over the authority's later ones (0.22.3: a creature's idle "what I can make" talk set back
//     over its finished job, so every press played that talk instead of the take; modding-docs coop-v2/RECYCLE-JOB-RE.md). Its
//     own record whose key a member holds is parked here ("held here") until that claim ends: ran there -> spent here;
//     not run there, or the claim given up (no beat, the member left) -> it runs here ("given up: the authority runs it"). Its own
//     record that the actor says a member caused through the ledger or a party check (Credit, Check: a poller matched it, so that
//     member's own poller can too) is parked for that member's ask for kCauseWait, then runs here: its scene plays where its player
//     is. A key a member ran is spent in the authority's copy too, queued or not (the authority's copy is the group's save).
// No record runs on two processes: the authority is the one arbiter. A member runs a record only with a live grant, and the
// authority grants a key only while no claim of its own or another member's lives on it and it did not run; it never runs (it
// parks) a record whose key a member's live claim holds, until that claim ends. A claim ends on its member's end report or its leave
// (the lease's "owner left"), never on a short silence: the record ttl is only a safety net for a member still connected but silent
// for kRecordTtl (its give-up line is an error). The one way left to a double run is that net (the member's beats lost that long
// while its record still runs: the authority gives up and runs its copy); its line says so on both sides.
// The authority's copy of a member's finished run ends through the game's own resume at pc = count (end_copy); a member that leaves
// mid-run has its run taken over here at its last beaten pc (the beat's word is pc + 1 while it runs: take_over). RE: modding-docs
// coop-v2/RECORD-RUN-RE.md.
// A member asks again every kResend while it waits; an ask with no answer for kAskMax: a notice's record runs here (no other
// process could have matched it: the notice was this player's), a polled one is spent (the authority's own poller has its copy).
// Joining (the game in the host's world, the channel not up) the asks wait; after kJoiningMax with no channel every parked record
// runs here and new ones are not parked until the channel is in (census B-W20).
// A member's run's story talks reach the authority as intents (pkp_coop_skits.cpp, last_run): the authority's copy is spent, so
// nothing else would make them there.
//
// Lines (tag "Co-op claims:"): parked (asked), claimed by node N, held here for node N, ran on N, not run on N, given up: the
// authority runs it, spent here (why), inserted after <ms>, per player (once per key and session), and the lease's own lines.
#pragma once
#include <cstdint>
#include <string>

#include "nxrt/abi.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop::claims {

// The entry hook at 0x1350c0 (pkp_coop.cpp, after feed and actor): 1 when the record is parked (x0 = 1: "queued", not queued).
int on_record_queued(::Ctx* c);
// This 0x1350c0 is the claims' own insert of a record they held (granted, or released here): it runs as the game's.
bool passing(const ::Ctx* c);

// RecordClaim, RecordVerdict, RecordEnd (pkp_coop_link.cpp; none is held by the trip window).
void on_claim_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_verdict_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);
void on_end_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);

void tick(::Ctx* c);                    // once a frame: asks, beats, inserts, spends (game memory only outside the trip window)
void on_member(int node, bool joined);  // the authority: a leaver's claims are given up by the lease registry; its runs are kept
void on_session_change(bool joined);    // both sides: the parked records are released at the next tick
void reset();
// A member: the last tick at which a record of its claims was running here (inserted, still queued, or found finished at that
// tick); 0: none. What changed in this save since a look at or before it may be that record's (pkp_coop_skits.cpp).
double last_run();
// A member: the key of a record of its claims that runs here now (granted or decided here); 0: none. For the flight recorder's attribution.
uint64_t running_key();
// A member: the claim generation of running_key()'s claim (RecordVerdict); 0: none runs or the grant carried none.
uint32_t running_gen();
// The authority: who holds the record claim on key and at which generation; false: none is held.
bool record_claim(uint64_t key, int* owner, uint32_t* gen);
// The authority, for a member's RecordEffects (pkp_coop_effects_apply.cpp): the progress writes spend() makes for a record that ran
// elsewhere, on the record of key here: ran_bit true sets progress +0xe bit 1; state >= 0 writes progress +0xc. Done: written;
// Same: already so; Refused: nothing written (*what says why: no record or progress here). *what holds the line's words.
enum class Apply : uint8_t { Done, Same, Refused };
Apply apply_progress(uint64_t key, bool ran_bit, int state, std::string* what);
// A member: rec is a record of this member's own claims that runs here now (inserted on the authority's grant, or run here when the
// authority did not answer): the authority's copy of it does not run, so what it orders the world's creatures to do must be made
// there (pkp_coop_orders.cpp). *key its key, *granted whether the authority granted it (false: decided here with no answer).
bool member_running(uint64_t rec, uint64_t* key, bool* granted);
// A member: why rec is not one of its running claims, for the orders' line (its ask waits, is being spent, or there is none).
std::string member_ask_text(uint64_t rec);
std::string record_name(uint64_t key);   // "content 151 record 9 (#3)"

// How a record came to the run queue (RecordClaim +10).
enum class Source : uint8_t { Notice = 1, Poll = 2, Resume = 3 };
// The authority's answer to an ask (RecordVerdict +10).
enum class Verdict : uint8_t { Granted = 1, Held = 2, Ran = 3, GivenUp = 4 };
// How a member's claim ended (RecordEnd +10).
enum class End : uint8_t { Ran = 1, NotRun = 2, Lost = 3, NotTaken = 4 };

// For pkp_coop_claims.cpp and pkp_coop_claims_grant.cpp only.
namespace detail {
// A record's key: content id << 48 | its index in the entry's sorted records (entry + 0x12f0) << 32 | its id (record + 4). The id
// alone repeats (0x7fffffff); the index is the same on every process (one LINKDATA file, sorted by the id).
bool key_of(uint64_t sc, uint64_t rec, uint64_t* key);
uint64_t record_of(uint64_t sc, uint64_t key);   // the record of a key in a live entry here, or 0
std::string name(uint64_t key);                  // "content 151 record 9 (#3)"
bool queued(uint64_t rec);
uint16_t runs(uint64_t rec);                     // record u16 +0x22: its finished runs
bool mode1(uint64_t rec);
// This save has the record done: its progress +0xc is 2 (a mode-0 run's end) or its done bit (+0x2c bit 0: a mode-1 record with no
// u64 +0x30, ended) is set. *state the progress byte (0xff: no progress). Read by resume() and by the authority's answer to an ask.
bool done_here(uint64_t rec, uint8_t* state);
// The slot still holds this record, still queued.
bool parked_in(uint64_t slot, uint64_t rec);
// The record's content entry is loaded and live (status 2: 0x131b40 writes it right after 0x131da0 returns, so the entry's sorted
// records, and with them the record's key, are final).
bool entry_loaded(uint64_t sc, uint64_t rec);
// The record spent as its run's end spends it, unlinked from its trigger list, and its slot (0: none) cleared.
void spend(::Ctx* c, uint64_t sc, uint64_t rec, uint64_t slot);
// The parked record into the run queue (the hook lets this call through): true when it is queued; false: refused (the queue is
// full) and the record is let go as the game's callers let go of one (unlinked, its slot cleared).
bool insert(::Ctx* c, uint64_t sc, uint64_t slot, uint64_t rec);
// The record is in its trigger list (0x134e2c(SC, rec)).
bool listed(::Ctx* c, uint64_t sc, uint64_t rec);
// A record re-queued at pc through the game's own resume 0x132a40(SC, rec, force 1), as a forced load re-queues one whose saved
// progress is 1: unlinked first (0x132a40 lists it again), progress +0xc = 1 / +0xd = pc. Its queue reaches the hook as a resume.
// Queued; Later (*why: not listed yet, the content was not loaded again; no free run slot); Never (*why: done in this save, ran
// since its load, no progress, pc past the progress byte).
// passed non-null: the queue is the claims' own (passing() lets it through, it is not parked or keyed), its run slot written there;
// at pc >= count the "ran since its load" test is skipped (0x131200 runs no action then, only its end writes).
enum class Requeue : uint8_t { Queued, Later, Never };
Requeue resume(::Ctx* c, uint64_t sc, uint64_t rec, uint32_t pc, const char** why, uint64_t* passed = nullptr);
// The record's action count (u8 +0x1e, which 0x132a40 reads signed into its run slot +0xc); 0 or less: no action.
int count_of(uint64_t rec);
// A parked record out of its slot without a run: its queued bit cleared, its slot emptied; it stays in its trigger list.
void let_go(uint64_t rec, uint64_t slot);
// The authority's copy of a record a member ran, ended (pkp_coop_claims_end.cpp): queued at pc = its count through the game's own
// resume, so 0x131200 does its end writes next tick; spend() when the resume cannot take it (no action, no progress, done here, not
// listed, no run slot). slot: its slot when it is parked here (0: not queued). Both paths are logged with why.
void end_copy(::Ctx* c, uint64_t sc, uint64_t key, uint64_t rec, uint64_t slot, const std::string& why);
// A left member's run taken over here at its last beaten pc through the same resume. Queued (*run its run slot); Refused (*why:
// nothing was touched, the caller runs it as before); Lost (*why: let out of its slot, but the game did not queue it).
enum class TakeOver : uint8_t { Queued, Refused, Lost };
TakeOver take_over(::Ctx* c, uint64_t sc, uint64_t key, uint64_t rec, uint64_t slot, uint32_t pc, int node, uint64_t* run,
                   const char** why);
void end_tick(::Ctx* c, uint64_t sc);   // the game's ends queued earlier: what they left, logged once they are done
void end_reset();
const lease::Kind& record_kind();   // "record": a member's claim, beaten by it
void ran_there(uint64_t key, int from, bool mode1);   // the authority: a member ran key (pkp_coop_claims_grant.cpp)

// The authority's side (pkp_coop_claims_grant.cpp).
int authority_queued(::Ctx* c, uint64_t sc, uint64_t slot, uint64_t rec, uint64_t key, Source src);
// Its own resumed record, keyed after its content's load (claims.cpp settle_resumed, outside the trip window): held or spent as
// authority_queued decides, else inserted here at its saved pc and run here.
void authority_resumed(::Ctx* c, uint64_t sc, uint64_t slot, uint64_t rec, uint64_t key);
void authority_tick(::Ctx* c, uint64_t sc);
void authority_session(bool joined);
void authority_reset();
}  // namespace detail

}  // namespace nxrt::games::pkp::coop::claims

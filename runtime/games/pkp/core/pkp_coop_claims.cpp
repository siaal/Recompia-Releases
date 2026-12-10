// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's record claims (pkp_coop_claims.h): the hook, the record helpers both sides use, a member's asks.
#include "core/pkp_coop_claims.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include "core/pkp_contents_lists.h"
#include "core/pkp_coop_effects.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_mut.h"
#include "core/pkp_coop_oob.h"
#include "core/pkp_coop_posters.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::claims {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kQueueInsert = 0x1350c0;   // (SC, &slot) -> 1 queued, 0 the node pool is full
constexpr uint64_t kListOf = 0x134e2c;        // (SC, record) -> the record's trigger list
constexpr uint64_t kUnlink = 0x132f00;        // (list, record, 0): out of its list, unless mode 1
constexpr uint64_t kResume = 0x132a40;        // (SC, record, force): list it (0x132dc0), then with force and progress +0xc 1 queue it at
                                              // progress +0xd in the first free run slot (0x1350c0, returning to kResumedFrom)
constexpr uint64_t kNotifiedFrom[] = {0x13552c, 0x13559c};           // the notifier 0x1353a0's returns from 0x1350c0
constexpr uint64_t kPolledFrom[] = {0x13491c, 0x134a1c, 0x134b1c};   // the three pollers'
constexpr uint64_t kResumedFrom = 0x132ba0;                          // the resume 0x132a40's
constexpr uint64_t kNoticeKind = 0x11aae0;    // SC + : u32 the notice kind the notifier evaluates now
constexpr uint64_t kEntrySortedCount = 0x12e8, kEntrySorted = 0x12f0;   // entry + : the content's records sorted by id (count, pointers)
constexpr uint32_t kSortedMax = 600;          // 0x131da0 loads 600 nodes at most
constexpr uint64_t kRecCount = 0x1e, kRecRuns = 0x22, kRecMask = 0x30, kRecProgress = 0x48, kRecSize = 0x50;
constexpr uint64_t kProgState = 0xc, kProgPc = 0xd, kProgFlags = 0xe;
constexpr uint32_t kProgPcMax = 0x7f;         // progress +0xd is a byte that 0x132a40 reads signed (0x131200 writes it as pc + 1)
constexpr uint64_t kSlotSize = 0x18, kSlotPc = 0x8;   // run slot {+0 record, +8 u32 pc, +0xc count, +0x10 command}
constexpr uint16_t kQueuedBit = 0x2, kDoneBit = 0x1;
constexpr uint8_t kProgRanBit = layout::kContentsProgRanBit;   // "record N ran" (0x1266a0); a member's run never sets it here
constexpr double kResend = 1.0;        // a member: an unanswered ask again after this long
constexpr double kAskMax = 10.0;       // a member: an ask unanswered this long (counted while Member) is decided here
constexpr double kJoiningMax = 60.0;   // a member: Joining this long with no channel: the records run here
constexpr double kLoadWaitMax = 10.0;  // a resumed record whose entry is not loaded after this long is keyed anyway
constexpr size_t kLocalSaidMax = 512;
constexpr size_t kCutMax = 64;         // a member: mode-0 runs of its own cut unfinished, kept for their resume

enum class Step : uint8_t { Waiting, Running, Spend };

struct Ask {
    uint64_t key = 0, slot = 0, rec = 0;
    Source src = Source::Poll;
    bool mode1 = false;
    Step step = Step::Waiting;
    double made = 0, sent = 0, waited = 0;   // waited: seconds as a Member with no answer
    uint16_t runs = 0;                       // Running: the record's finished runs before its insert
    bool answered = false;
    bool claimed = false;                    // the authority granted it (its lease lives there): beaten until the ask ends
    uint32_t gen = 0;                        // the generation of that claim (RecordVerdict): echoed in its beats and its end
    Verdict verdict = Verdict::Held;
    int node = -1;                           // the verdict's node (the holder, the one that ran it)
    const char* why = "";                    // Spend: why
    uint32_t pc = 0;                         // its slot's pc: at its queue, then at each tick outside the window while it runs
    Source origin = Source::Poll;            // how its run was first queued here (a resume that continues or re-asks it keeps it)
    bool tripped = false;                    // Running through a trip window, not seen queued since: a load may have reloaded its
                                             // content at the same node address (0x131da0 zeroes the queued bit and the run count)
};

// A mode-0 run of this member's own cut unfinished (note_cut): an area load took its content, or a scheduler reset emptied its slot.
// A visitor's save never loads STGDAT, so the game's own resume (0x132a40 from a forced load) does not bring it back there; kept for
// the visit until a resume of its key (the game's, or resume_cuts' own once its content is loaded here again) asks for it again, a
// new queue of its key starts it over, or this save shows it done.
struct Cut {
    uint64_t key;
    uint32_t pc;     // where it was cut (its slot's last pc): it goes on there
    Source origin;   // how it was first queued (a notice of this player's runs here when the authority does not answer)
    bool told;       // resume_cuts said why it waits
};

// A record its save resumed (0x132a40), held in its slot with no key yet: 0x131da0 fills the entry's sorted records as it goes and
// runs 0x132a40 for a record right after its sorted insert 0x132940, so a key taken at the resume may name another record (a later
// record of the file with a smaller id shifts it up). Keyed by settle_resumed() once the entry is loaded (0x131b40 writes its status
// 2 right after 0x131da0 returns) and outside the trip window, then handed to the authority's side or a member's.
struct Resumed {
    uint64_t slot, rec;
    uint64_t key;   // as taken at the resume (logged when the final one differs)
    double at;
};

struct State {
    std::vector<Ask> asks;                // a member's parked, granted and running records
    std::vector<Resumed> resumed;         // both sides: resumed records waiting for their content's load to be done
    std::vector<Cut> cut;                 // its mode-0 runs cut unfinished (note_cut): resumed and asked again (resume_cuts, member_resumed)
    uint64_t pass = 0;                    // our own insert of this slot: let through
    uint64_t pass_rec = 0;                // our own resume of this record (resume() with passed): let through, whichever slot
    uint64_t passed_slot = 0;             // the slot pass_rec's queue came through
    bool let_go = false;                  // Joining kJoiningMax with no channel: nothing is parked
    double joining_since = 0;
    double ticked = 0;
    double ran_at = 0;                    // last_run()
    std::vector<uint64_t> local_said;     // per-player keys said this session
};
State& st() {
    static State s;
    return s;
}

template <size_t N>
bool one_of(const uint64_t (&set)[N], uint64_t v) {
    return std::find(std::begin(set), std::end(set), v) != std::end(set);
}

const char* source_name(Source s) {
    switch (s) {
    case Source::Notice: return "a notice";
    case Source::Poll: return "a poller";
    case Source::Resume: return "its save's resume";
    }
    return "?";
}

const char* verdict_name(Verdict v) {
    switch (v) {
    case Verdict::Granted: return "granted";
    case Verdict::Held: return "held by another process";
    case Verdict::Ran: return "ran on another process";
    case Verdict::GivenUp: return "given up by the authority";
    }
    return "?";
}

void send_claim(Ask& a, double now) {
    a.sent = now;
    link::to_authority(wire::Type::RecordClaim, wire::Writer(static_cast<uint8_t>(link::self()))
                                                    .u64(a.key)
                                                    .u8(static_cast<uint8_t>(a.src))
                                                    .u8(a.mode1 ? 1 : 0)
                                                    .u8(stage_here())
                                                    .u32(epoch::world())
                                                    .take());
}

constexpr uint32_t kGenOfAsk = 0xffffffffu;   // send_end: the generation is the ask's own

// gen: the grant's generation, taken from the ask of that key unless the caller has it (a late grant has no ask).
void send_end(uint64_t key, End how, uint32_t pc = 0, uint32_t gen = kGenOfAsk) {
    if (gen == kGenOfAsk) {
        gen = 0;
        for (const Ask& a : st().asks)
            if (a.key == key) gen = a.gen;
    }
    effects::flush(key, gen, how == End::Ran ? "its run ended" : "its claim ended without a run");
    link::to_authority(wire::Type::RecordEnd, wire::Writer(static_cast<uint8_t>(link::self()))
                                                  .u64(key)
                                                  .u8(static_cast<uint8_t>(how))
                                                  .u8(static_cast<uint8_t>(std::min<uint32_t>(pc, 0xff)))
                                                  .u32(epoch::world())
                                                  .u32(gen)
                                                  .take());
}

// A per-player record (the notice's poster row says so): runs here as the game queued it, said once per key and session.
void say_local(uint64_t key, uint32_t kind) {
    State& s = st();
    if (std::find(s.local_said.begin(), s.local_said.end(), key) != s.local_said.end()) return;
    if (s.local_said.size() >= kLocalSaidMax) s.local_said.clear();
    s.local_said.push_back(key);
    NXLOG_I(kTag, "Co-op claims: record %s (notice kind %u) is per player: it runs on every process with no claim (logged once per "
            "record and session)", detail::name(key).c_str(), kind);
}

// An ask whose record is still the key's and still queued (parked in its slot, or running).
bool live_ask(uint64_t sc, const Ask& a) {
    if (a.step == Step::Spend) return false;
    if (detail::record_of(sc, a.key) != a.rec || !detail::queued(a.rec)) return false;
    return a.step == Step::Running || detail::parked_in(a.slot, a.rec);
}

// A record of this player's that an area load or a scheduler reset took before its run finished (its claim already ended Lost or
// NotRun, so the authority's table frees the key): kept for its resume here (resume_cuts, member_resumed). Mode 1 is not kept: the
// authority holds a mode-1 repeat back only for a poller's copy, so a later ask could replay a record its own copy already ran.
void note_cut(State& s, const Ask& a, const char* how) {
    if (a.mode1) {
        NXLOG_I(kTag, "Co-op claims: record %s (mode 1) %s at pc %u: not kept for a resume (a mode-1 repeat is not held back)",
                detail::name(a.key).c_str(), how, a.pc);
        return;
    }
    s.cut.erase(std::remove_if(s.cut.begin(), s.cut.end(), [&a](const Cut& k) { return k.key == a.key; }), s.cut.end());
    if (s.cut.size() >= kCutMax) {
        NXLOG_W(kTag, "Co-op claims: %zu cut runs kept: the oldest (%s) is forgotten", s.cut.size(),
                detail::name(s.cut.front().key).c_str());
        s.cut.erase(s.cut.begin());
    }
    s.cut.push_back(Cut{a.key, a.pc, a.origin, false});
    NXLOG_I(kTag, "Co-op claims: record %s %s at pc %u (queued by %s): kept, it goes on there once its content is loaded here again "
            "(%zu cut run(s) kept)", detail::name(a.key).c_str(), how, a.pc, source_name(a.origin), s.cut.size());
}

uint32_t slot_pc(uint64_t slot) { return slot && guest::ok(slot, kSlotSize) ? guest::rd<uint32_t>(slot + kSlotPc) : 0; }

// The record's progress +0xc state and +0xd pc (left as they are when it has none).
void progress_of(uint64_t rec, uint8_t* state, uint8_t* pc) {
    if (!guest::ok(rec, kRecSize)) return;
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    if (!prog || !guest::ok(prog, kProgFlags + 1)) return;
    *state = guest::rd<uint8_t>(prog + kProgState);
    *pc = guest::rd<uint8_t>(prog + kProgPc);
}

// A running record that left the queue unfinished: a scheduler reset's flush (0x134580 unlinks every slot's record from its trigger
// list) rather than the game's own early leave (0x131200 x0 = 0: the run loop 0x134b80 keeps the record listed, unless it is a
// 0x7fffffff record, which leaves that way only at pc 0 when its condition re-test fails).
bool flushed(::Ctx* c, uint64_t sc, const Ask& a) {
    if (detail::listed(c, sc, a.rec)) return false;
    return a.pc > 0 || !guest::ok(a.rec, kRecSize) || guest::rd<uint32_t>(a.rec + layout::kContentsRecId) != 0x7fffffffu;
}

// Both sides: a record its save resumed is held in its slot unkeyed; settle_resumed() keys and decides it after its content's load.
int park_resumed(::Ctx* c, uint64_t slot, uint64_t rec, uint64_t key, bool authority) {
    State& s = st();
    if (!authority && s.let_go) return 0;   // Joining long with no channel: this game's own records run here
    s.resumed.push_back(Resumed{slot, rec, key, qpc::seconds()});
    NXLOG_I(kTag, "Co-op claims: record %s parked (queued by its save's resume at pc %u, mode %u, on the %s): keyed and decided "
            "after its content's load", detail::name(key).c_str(), slot_pc(slot), detail::mode1(rec) ? 1 : 0,
            authority ? "authority" : "member");
    c->x[0] = 1;   // "queued": the record stays in its slot
    return 1;
}

// A member: the record waits in its slot for the authority's answer.
int member_queued(::Ctx* c, uint64_t slot, uint64_t rec, uint64_t key, Source src) {
    State& s = st();
    if (s.let_go) return 0;   // Joining long with no channel: this game's own records run here
    const double now = qpc::seconds();
    Ask a;
    a.key = key;
    a.slot = slot;
    a.rec = rec;
    a.src = src;
    a.mode1 = detail::mode1(rec);
    a.made = now;
    a.pc = slot_pc(slot);
    a.origin = src;
    const auto cut = std::find_if(s.cut.begin(), s.cut.end(), [key](const Cut& k) { return k.key == key; });
    if (cut != s.cut.end()) {   // the game queued it again itself (its notice or poll again): this run replaces the cut one
        NXLOG_I(kTag, "Co-op claims: record %s queued again by %s at pc %u: its cut run (pc %u) is not resumed, this run replaces it",
                detail::name(key).c_str(), source_name(src), a.pc, cut->pc);
        s.cut.erase(cut);
    }
    const uint64_t sc = c->x[0];
    bool twice = false;
    for (size_t i = 0; i < s.asks.size();) {   // an ask of the same key: still live (this one is a second queue), or stale (dropped)
        Ask& o = s.asks[i];
        if (o.key != key) {
            ++i;
            continue;
        }
        if (live_ask(sc, o)) {
            twice = true;
            ++i;
            continue;
        }
        if (o.sent && o.step != Step::Spend) send_end(o.key, End::Lost);
        NXLOG_I(kTag, "Co-op claims: record %s: its earlier ask is stale (its record or slot went, an area load or a scheduler "
                "reset): dropped for this new queue", detail::name(key).c_str());
        s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (twice) {   // the matcher skips a queued record, so never the live record itself
        a.step = Step::Spend;
        a.why = "queued again while its claim is open";
    }
    NXLOG_I(kTag, "Co-op claims: record %s parked (queued by %s, mode %u)%s", detail::name(key).c_str(), source_name(src),
            a.mode1 ? 1 : 0, a.step == Step::Spend ? ": spent here, not asked" : ": asked of the authority");
    orders::log_near(c, a.rec, detail::name(key), "matched here by its queue");
    const std::string flags = cstate::leaves_line(a.rec);   // this member's own copy of the content's flags matched it
    if (!flags.empty()) NXLOG_I(kTag, "Co-op claims: record %s matched here: %s", detail::name(key).c_str(), flags.c_str());
    s.asks.push_back(a);
    c->x[0] = 1;   // "queued": the caller goes on, the record stays in its slot
    return 1;
}

// A member: the answer for one ask (in the tick, outside the trip window): Running, or Spend with why.
void member_decide(::Ctx* c, uint64_t sc, Ask& a) {
    if (a.verdict != Verdict::Granted) {
        a.step = Step::Spend;
        a.why = verdict_name(a.verdict);
        return;
    }
    if (detail::record_of(sc, a.key) != a.rec) {   // its content went or was reloaded (A5.2 point 2): not inserted
        send_end(a.key, End::Lost);
        note_cut(st(), a, "claimed, but its content went before its insert");
        a.step = Step::Spend;
        a.slot = 0;
        a.why = "claimed, but its content is gone or reloaded here";
        return;
    }
    a.runs = detail::runs(a.rec);
    if (detail::insert(c, sc, a.slot, a.rec)) {
        a.step = Step::Running;
        st().ran_at = qpc::seconds();
        NXLOG_I(kTag, "Co-op claims: record %s claimed: inserted here after %.0f ms; it runs on this player",
                detail::name(a.key).c_str(), (qpc::seconds() - a.made) * 1000.0);
        return;
    }
    send_end(a.key, End::NotRun);
    a.step = Step::Spend;
    a.slot = 0;   // let go by insert()
    a.why = "claimed, but the run queue refused it here (full): the authority runs its copy";
}

// Joining with no channel for kJoiningMax lets go (every parked record runs here); the channel in holds again.
void joining_edge(State& s, bool member, double now) {
    if (member) {
        if (s.let_go) NXLOG_I(kTag, "Co-op claims: the channel is in: records are claimed again");
        s.let_go = false;
        s.joining_since = 0;
        return;
    }
    if (!s.joining_since) s.joining_since = now;
    if (s.let_go || now - s.joining_since < kJoiningMax) return;
    s.let_go = true;
    NXLOG_W(kTag, "Co-op claims: in the host's world %.0f s with no co-op channel: %zu parked record(s) and every new one run here "
            "until the channel is in", now - s.joining_since, s.asks.size());
    for (Ask& a : s.asks)
        if (a.step == Step::Waiting && !a.answered) {
            a.answered = true;
            a.verdict = Verdict::Granted;
        }
}

// A member's waiting ask: lost from its slot, timed out, answered, or asked (again).
void member_wait(::Ctx* c, uint64_t sc, Ask& a, bool member, double now, double dt) {
    if (!detail::parked_in(a.slot, a.rec)) {
        if (a.sent) send_end(a.key, End::Lost);
        note_cut(st(), a, "lost from its slot while it waited");
        a.step = Step::Spend;
        a.slot = 0;
        a.why = "lost from its slot before it ran (a scheduler reset or an area load)";
        return;
    }
    if (!a.answered && member) {
        a.waited += dt;
        if (a.waited >= kAskMax) {
            a.answered = true;
            const bool notice = a.origin == Source::Notice;   // a cut run resumed here keeps how it was first queued
            a.verdict = notice ? Verdict::Granted : Verdict::Held;
            NXLOG_W(kTag, "Co-op claims: record %s: no answer from the authority in %.0f s: %s", detail::name(a.key).c_str(), kAskMax,
                    notice ? "its notice was this player's, so it runs here"
                           : a.src == Source::Resume ? "resumed, spent here (the authority's own copy or resume has it)"
                                                     : "polled, spent here (the authority's own poller has its copy)");
        } else if (!a.sent || now - a.sent >= kResend) {
            send_claim(a, now);
        }
    }
    if (a.answered) member_decide(c, sc, a);
}

// A member's resumed record, keyed after its load: matched with this member's own open ask on that key. A run of its own that a
// scheduler reset or an area load cut (the flush 0x134580 leaves progress +0xc at 1, the next forced load's 0x132a40 re-queues it at
// its pc: RE-A4-A5 A5.2 point 1) continues that ask: its grant and lease are kept (beaten through the load), no end is sent, and
// member_decide inserts it at its saved pc. A mode-0 run of its own already ended unfinished (note_cut; resumed by the game's own
// forced load or by resume_cuts) is asked again: the authority grants it only when no claim, run or park holds the key and it did
// not run (pkp_coop_claims_grant.cpp on_claim_message), so one runner goes on with it. Let go (joining with no channel) it runs here
// like every other record. Any other resume is the authority's, spent here: the authority knows only this session, so a stale
// save's progress could be granted and replayed.
void member_resumed(::Ctx* c, uint64_t sc, const Resumed& p, uint64_t key) {
    State& s = st();
    const uint32_t pc = slot_pc(p.slot);
    if (s.let_go) {
        const bool in = detail::insert(c, sc, p.slot, p.rec);
        NXLOG_I(kTag, "Co-op claims: resumed record %s at pc %u: let go (no co-op channel): %s", detail::name(key).c_str(), pc,
                in ? "it runs here" : "the run queue refused it (full), let go");
        return;
    }
    Ask r;
    r.key = key;
    r.slot = p.slot;
    r.rec = p.rec;
    r.src = Source::Resume;
    r.origin = Source::Resume;
    r.mode1 = detail::mode1(p.rec);
    r.made = qpc::seconds();
    r.pc = pc;
    const auto own = std::find_if(s.asks.begin(), s.asks.end(), [key](const Ask& o) { return o.key == key && o.step != Step::Spend; });
    if (own == s.asks.end()) {
        const auto cut = std::find_if(s.cut.begin(), s.cut.end(), [key](const Cut& k) { return k.key == key; });
        if (cut != s.cut.end()) {   // this player's own run of it, cut unfinished: the authority decides whether it goes on here
            NXLOG_I(kTag, "Co-op claims: resumed record %s at pc %u: this player's run of it was cut unfinished at pc %u (queued by "
                    "%s, mode 0): asked of the authority again", detail::name(key).c_str(), pc, cut->pc, source_name(cut->origin));
            r.origin = cut->origin;
            s.cut.erase(cut);
        } else {
            r.step = Step::Spend;   // the authority knows only this session: a stale save's resume could be granted and replayed
            r.why = "resumed from this save with no open ask or cut run of this player's on it: the authority's own copy or resume "
                    "runs it";
            NXLOG_I(kTag, "Co-op claims: resumed record %s at pc %u (mode %u): no open ask or cut run of this player's on its key (%zu "
                    "cut run(s) kept)", detail::name(key).c_str(), pc, r.mode1 ? 1 : 0, s.cut.size());
        }
        s.asks.push_back(r);
        return;
    }
    const Ask o = *own;
    const bool ran_here = o.step == Step::Running;
    r.made = o.made;
    r.sent = o.sent;
    r.waited = o.waited;
    r.answered = ran_here || o.answered;
    r.verdict = ran_here ? Verdict::Granted : o.verdict;
    r.claimed = o.claimed;
    r.node = o.node;
    r.origin = o.origin;
    NXLOG_I(kTag, "Co-op claims: resumed record %s at pc %u continues this player's %s (%s, %s, asked %.1f s ago): no end is sent; "
            "%s", detail::name(key).c_str(), pc, ran_here ? "run (a scheduler reset or an area load cut it)" : "ask",
            o.claimed ? "its claim held" : "no claim held", o.rec == r.rec ? "the same record" : "reloaded at another address",
            qpc::seconds() - o.made,
            !r.answered ? "its ask goes on" : r.verdict == Verdict::Granted ? "it is inserted here next" : "its verdict stands");
    s.asks.erase(own);
    s.asks.push_back(r);
}

// Both sides: the resumed records whose content is loaded now (outside the trip window), keyed with the entry's sorted records
// complete and handed to the side this process plays now: the authority's (detail::authority_resumed: held for a member's claim,
// spent when it ran elsewhere, else run here) or a member's (member_resumed). Out of co-op by then, it runs here as the game's own.
// Every way out inserts or spends the record or finds its slot gone: none is left parked.
void settle_resumed(::Ctx* c, uint64_t sc, bool authority) {
    State& s = st();
    const double now = qpc::seconds();
    for (size_t i = 0; i < s.resumed.size();) {
        const Resumed p = s.resumed[i];
        const std::string was = detail::name(p.key);
        if (!detail::parked_in(p.slot, p.rec)) {
            NXLOG_I(kTag, "Co-op claims: resumed record %s lost from its slot before its load was done (another reset or load): "
                    "dropped, nothing was asked", was.c_str());
            s.resumed.erase(s.resumed.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        const bool loaded = detail::entry_loaded(sc, p.rec);
        if (!loaded && now - p.at < kLoadWaitMax) {
            ++i;
            continue;
        }
        s.resumed.erase(s.resumed.begin() + static_cast<std::ptrdiff_t>(i));
        const uint32_t pc = slot_pc(p.slot);
        if (!loaded)
            NXLOG_W(kTag, "Co-op claims: resumed record %s: its content entry is still not loaded %.0f s after the resume: keyed now",
                    was.c_str(), now - p.at);
        uint64_t key = 0;
        if (!detail::key_of(sc, p.rec, &key)) {   // as on_record_queued: a record we cannot name is the game's own
            const bool in = detail::insert(c, sc, p.slot, p.rec);
            NXLOG_W(kTag, "Co-op claims: resumed record %s at pc %u cannot be named after its load (not in its entry's sorted "
                    "records): %s", was.c_str(), pc, in ? "it runs here as the game's own" : "the run queue refused it (full), let go");
            continue;
        }
        NXLOG_I(kTag, "Co-op claims: resumed record %s keyed after its load (%.0f ms after the resume, at pc %u)%s%s", was.c_str(),
                (now - p.at) * 1000.0, pc, key != p.key ? ": it is " : ": the key held", key != p.key ? detail::name(key).c_str() : "");
        if (authority) {
            detail::authority_resumed(c, sc, p.slot, p.rec, key);
        } else if (link::visiting()) {
            member_resumed(c, sc, p, key);
        } else {
            const bool in = detail::insert(c, sc, p.slot, p.rec);
            NXLOG_I(kTag, "Co-op claims: resumed record %s at pc %u: no longer in co-op: %s", detail::name(key).c_str(), pc,
                    in ? "it runs here as the game's own" : "the run queue refused it (full), let go");
        }
    }
}

// A member's cut runs whose content is loaded here again (outside the trip window): resumed at their pc through the game's own
// resume, as a forced load resumes a record whose saved progress is 1 (on the authority, whose save holds STGDAT, that load does
// it; a visitor's never does). The resume's queue comes back through the hook as Source::Resume: parked, keyed after the load,
// and member_resumed finds the cut and asks the authority, which lets one runner go on with it (granted only while nothing holds
// the key and it did not run). A key the game queued itself again is left to that queue (member_queued drops the cut).
void resume_cuts(::Ctx* c, uint64_t sc) {
    State& s = st();
    for (size_t i = 0; i < s.cut.size();) {
        Cut& k = s.cut[i];
        const uint64_t rec = detail::record_of(sc, k.key);
        if (!rec || !detail::entry_loaded(sc, rec) || detail::queued(rec)) {   // not loaded here, or queued (resumed or asked already)
            ++i;
            continue;
        }
        const char* why = "";
        const detail::Requeue r = detail::resume(c, sc, rec, k.pc, &why);
        if (r == detail::Requeue::Later) {
            if (!k.told)
                NXLOG_I(kTag, "Co-op claims: cut run of record %s (pc %u) waits: %s", detail::name(k.key).c_str(), k.pc, why);
            k.told = true;
            ++i;
            continue;
        }
        if (r == detail::Requeue::Queued) {   // the cut stays until member_resumed asks with it
            NXLOG_I(kTag, "Co-op claims: cut run of record %s resumed here at pc %u (queued by %s first): asked of the authority "
                    "after its load", detail::name(k.key).c_str(), k.pc, source_name(k.origin));
            ++i;
            continue;
        }
        NXLOG_I(kTag, "Co-op claims: cut run of record %s (pc %u) is not resumed: %s", detail::name(k.key).c_str(), k.pc, why);
        s.cut.erase(s.cut.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void member_tick(::Ctx* c, uint64_t sc, double dt) {
    State& s = st();
    if (!link::visiting()) {
        if (!s.asks.empty())
            NXLOG_I(kTag, "Co-op claims: out of the host's world: %zu parked record(s) dropped (the area load empties their slots)",
                    s.asks.size());
        if (!s.cut.empty())
            NXLOG_I(kTag, "Co-op claims: out of the host's world: %zu cut run(s) forgotten (their keys are free on the authority)",
                    s.cut.size());
        s.asks.clear();
        s.cut.clear();
        s.let_go = false;
        s.joining_since = 0;
        return;
    }
    const double now = qpc::seconds();
    const bool member = link::standing() == link::Standing::Member;
    joining_edge(s, member, now);
    const bool trip = entry::in_trip();   // the save block reloads: nothing is inserted or spent, a lost slot is seen after
    for (size_t i = 0; i < s.asks.size();) {
        Ask& a = s.asks[i];
        // A held claim is beaten while it waits too (a grant that came inside a trip window waits there for the whole window). The
        // word is the run's pc + 1 while it runs here (0 while it waits): where the authority takes the run over if this player leaves.
        if (a.claimed && a.step != Step::Spend)
            lease::beat_mine(detail::record_kind(), a.key, a.step == Step::Running ? a.pc + 1 : 0, a.gen);
        if (trip) {
            if (a.step == Step::Running) a.tripped = true;
            ++i;
            continue;
        }
        if (a.step == Step::Running) {
            s.ran_at = now;   // running, or finished since the last tick: what this save shows now may be its write
            if (detail::record_of(sc, a.key) != a.rec) {   // an area load or a scheduler reset took it: no run is claimed
                send_end(a.key, End::Lost, a.pc);
                NXLOG_I(kTag, "Co-op claims: record %s lost here while it ran at pc %u (its content went: an area load or a scheduler "
                        "reset)", detail::name(a.key).c_str(), a.pc);
                note_cut(s, a, "lost while it ran");
                s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (detail::queued(a.rec)) {
                if (detail::parked_in(a.slot, a.rec)) a.pc = slot_pc(a.slot);   // where a cut would leave it (0x131200 steps it)
                a.tripped = false;                                              // it lived through the window
                ++i;
                continue;
            }
            const bool ran = detail::runs(a.rec) != a.runs;
            oob::sync_now(c);   // the run's end writes are in this save now: its effects go before the end
            send_end(a.key, ran ? End::Ran : End::NotRun, a.pc);
            const bool listed = detail::listed(c, sc, a.rec);
            const bool reset = !ran && (a.tripped || flushed(c, sc, a));
            uint8_t state = 0xff, at = 0xff;
            progress_of(a.rec, &state, &at);
            NXLOG_I(kTag, "Co-op claims: record %s %s (%.1f s after its queue, last pc %u; %s a trip window, %s its trigger list, "
                    "progress %u / pc %u)", detail::name(a.key).c_str(),
                    ran       ? journal::fmt("ran on %d", link::self()).c_str()
                    : a.tripped ? "left the queue here unfinished across a load (its content reloaded at the same address)"
                    : reset     ? "left the queue here unfinished: a scheduler reset took it"
                                : "left the queue here without a finished run (the game's own leave)",
                    now - a.made, a.pc, a.tripped ? "after" : "outside", listed ? "in" : "out of", state, at);
            if (reset) note_cut(s, a, a.tripped ? "cut by a load" : "cut by a scheduler reset");
            s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (a.step == Step::Waiting) member_wait(c, sc, a, member, now, dt);
        if (a.step != Step::Spend) {
            ++i;
            continue;
        }
        if (detail::parked_in(a.slot, a.rec)) detail::spend(c, sc, a.rec, a.slot);
        if (a.node >= 0)
            NXLOG_I(kTag, "Co-op claims: record %s spent here, not run: %s (n%d)", detail::name(a.key).c_str(), a.why, a.node);
        else
            NXLOG_I(kTag, "Co-op claims: record %s spent here, not run: %s", detail::name(a.key).c_str(), a.why);
        s.asks.erase(s.asks.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!trip) resume_cuts(c, sc);
}

}  // namespace

namespace detail {

bool key_of(uint64_t sc, uint64_t rec, uint64_t* key) {
    if (!sc || !guest::ok(rec, kRecSize)) return false;
    const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
    if (index >= layout::kContentsEntryCount) return false;
    const uint64_t entry = sc + layout::kContentsEntries + index * layout::kContentsEntrySize;
    if (!guest::ok(entry, kEntrySorted + 8)) return false;
    const uint32_t n = guest::rd<uint32_t>(entry + kEntrySortedCount);
    if (n > kSortedMax || !guest::ok(entry + kEntrySorted, n * 8ull + 8)) return false;
    for (uint32_t i = 0; i < n; ++i)
        if (guest::rd<uint64_t>(entry + kEntrySorted + i * 8ull) == rec) {
            const uint64_t content = guest::rd<uint16_t>(entry + layout::kContentsEntryId);
            *key = content << 48 | uint64_t{i} << 32 | guest::rd<uint32_t>(rec + layout::kContentsRecId);
            return true;
        }
    return false;
}

uint64_t record_of(uint64_t sc, uint64_t key) {
    if (!sc) return 0;
    const uint16_t content = static_cast<uint16_t>(key >> 48);
    const uint32_t ordinal = static_cast<uint32_t>(key >> 32) & 0xffff, id = static_cast<uint32_t>(key);
    for (uint32_t i = 0; i < layout::kContentsEntryCount; ++i) {
        const uint64_t entry = sc + layout::kContentsEntries + i * layout::kContentsEntrySize;
        if (!guest::ok(entry, kEntrySorted + 8) || guest::rd<uint16_t>(entry + layout::kContentsEntryId) != content) continue;
        if (guest::rd<uint32_t>(entry + layout::kContentsEntryStatus) >= layout::kContentsEntryAlive) continue;
        const uint32_t n = guest::rd<uint32_t>(entry + kEntrySortedCount);
        if (ordinal >= n || n > kSortedMax || !guest::ok(entry + kEntrySorted + ordinal * 8ull, 8)) continue;
        const uint64_t rec = guest::rd<uint64_t>(entry + kEntrySorted + ordinal * 8ull);
        if (guest::ok(rec, kRecSize) && guest::rd<uint32_t>(rec + layout::kContentsRecId) == id) return rec;
    }
    return 0;
}

std::string name(uint64_t key) {
    return journal::fmt("%u/%u (#%u)", static_cast<unsigned>(key >> 48), static_cast<uint32_t>(key),
                        static_cast<unsigned>(key >> 32 & 0xffff));
}

bool queued(uint64_t rec) {
    return guest::ok(rec, kRecSize) && (guest::rd<uint16_t>(rec + layout::kContentsRecState) & kQueuedBit);
}

uint16_t runs(uint64_t rec) { return guest::ok(rec, kRecSize) ? guest::rd<uint16_t>(rec + kRecRuns) : 0; }

bool mode1(uint64_t rec) { return guest::ok(rec, kRecSize) && guest::rd<uint32_t>(rec + layout::kContentsRecMode) == 1; }

bool done_here(uint64_t rec, uint8_t* state) {
    *state = 0xff;
    if (!guest::ok(rec, kRecSize)) return false;
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    if (prog && guest::ok(prog, kProgFlags + 1)) *state = guest::rd<uint8_t>(prog + kProgState);
    return *state == 2 || (guest::rd<uint16_t>(rec + layout::kContentsRecState) & kDoneBit);
}

bool parked_in(uint64_t slot, uint64_t rec) {
    return slot && guest::ok(slot, kSlotSize) && guest::rd<uint64_t>(slot) == rec && queued(rec);
}

bool entry_loaded(uint64_t sc, uint64_t rec) {
    if (!sc || !guest::ok(rec, kRecSize)) return false;
    const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
    if (index >= layout::kContentsEntryCount) return false;
    const uint64_t entry = sc + layout::kContentsEntries + index * layout::kContentsEntrySize;
    if (!guest::ok(entry, layout::kContentsEntryStatus + 4)) return false;
    const uint32_t status = guest::rd<uint32_t>(entry + layout::kContentsEntryStatus);
    return status >= layout::kContentsEntryLoaded && status < layout::kContentsEntryAlive;
}


namespace {

// The record is in the trigger list at list (absolute): 0x132f00 is only called for a listed record.
bool listed_in(uint64_t sc, uint64_t list, uint64_t rec) {
    if (!list || list < sc) return false;
    return contentslists::each_record(sc, list - sc, [rec](uint64_t r) { return r == rec; }) == contentslists::Walk::Stopped;
}

void unlink(::Ctx* c, uint64_t sc, uint64_t rec) {
    const uint64_t list = guest::call(c, base() + kListOf, sc, rec);
    if (listed_in(sc, list, rec)) guest::call(c, base() + kUnlink, list, rec, 0);
}

void clear_slot(uint64_t slot) {
    if (!slot || !guest::ok(slot, kSlotSize)) return;
    guest::wr<uint64_t>(slot, 0);
    guest::wr<uint64_t>(slot + 8, 0);
    guest::wr<uint64_t>(slot + 0x10, 0);
}

// The "ran" bit of a record that ran elsewhere, set as the game's queue sets it (prog: the record's readable progress); false when it
// was set already. `by` names the writer in the line.
bool set_ran_bit(uint64_t sc, uint64_t rec, uint64_t prog, const char* by) {
    const uint8_t flags = guest::rd<uint8_t>(prog + kProgFlags);
    if ((flags & kProgRanBit) || COOP_MUT_IF("ran_bit")) return false;
    guest::wr<uint8_t>(prog + kProgFlags, static_cast<uint8_t>(flags | kProgRanBit));
    uint64_t key = 0;
    const std::string n = key_of(sc, rec, &key) ? name(key) : journal::fmt("record 0x%llx", static_cast<unsigned long long>(rec));
    NXLOG_I(kTag, "Co-op claims: record %s %s: its progress +0xe ran bit set (flags 0x%02x -> 0x%02x, progress state %u, runs %u, mode %u)",
            n.c_str(), by, flags, flags | kProgRanBit, guest::rd<uint8_t>(prog + kProgState), runs(rec), mode1(rec) ? 1u : 0u);
    return true;
}

}  // namespace

void spend(::Ctx* c, uint64_t sc, uint64_t rec, uint64_t slot) {
    if (!guest::ok(rec, kRecSize)) return;
    guest::wr<uint16_t>(rec + kRecRuns, static_cast<uint16_t>(guest::rd<uint16_t>(rec + kRecRuns) + 1));
    const bool one = mode1(rec);
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    const bool prog_ok = prog && guest::ok(prog, kProgFlags + 1);
    if (one && guest::rd<uint64_t>(rec + kRecMask) == 0) {
        guest::wr<uint16_t>(rec + layout::kContentsRecState, guest::rd<uint16_t>(rec + layout::kContentsRecState) | kDoneBit);
        if (prog_ok) guest::wr<uint8_t>(prog + kProgFlags, guest::rd<uint8_t>(prog + kProgFlags) | 1);
    }
    if (prog_ok) {
        // A record spent here ran on another process (or is given up for one): the game here never queued it, so its "ran" bit is
        // set as its queue would set it, or a later record's 0x1266a0 test of it stays false (content 694 record 29 on record 31).
        set_ran_bit(sc, rec, prog, "spent");
        guest::wr<uint8_t>(prog + kProgState, one ? 0 : 2);
        if (one) guest::wr<uint8_t>(prog + kProgPc, 0);
    }
    unlink(c, sc, rec);
    guest::wr<uint16_t>(rec + layout::kContentsRecState, guest::rd<uint16_t>(rec + layout::kContentsRecState) & ~kQueuedBit);
    clear_slot(slot);
}

bool insert(::Ctx* c, uint64_t sc, uint64_t slot, uint64_t rec) {
    State& s = st();
    s.pass = slot;
    const bool in = guest::call(c, base() + kQueueInsert, sc, slot) & 1;
    s.pass = 0;
    if (in) return true;
    guest::wr<uint16_t>(rec + layout::kContentsRecState, guest::rd<uint16_t>(rec + layout::kContentsRecState) & ~kQueuedBit);
    unlink(c, sc, rec);
    clear_slot(slot);
    return false;
}

bool listed(::Ctx* c, uint64_t sc, uint64_t rec) { return listed_in(sc, guest::call(c, base() + kListOf, sc, rec), rec); }

int count_of(uint64_t rec) { return guest::ok(rec, kRecSize) ? static_cast<int8_t>(guest::rd<uint8_t>(rec + kRecCount)) : 0; }

void let_go(uint64_t rec, uint64_t slot) {
    if (guest::ok(rec, kRecSize))
        guest::wr<uint16_t>(rec + layout::kContentsRecState, guest::rd<uint16_t>(rec + layout::kContentsRecState) & ~kQueuedBit);
    clear_slot(slot);
}

Requeue resume(::Ctx* c, uint64_t sc, uint64_t rec, uint32_t pc, const char** why, uint64_t* passed) {
    if (!guest::ok(rec, kRecSize)) {
        *why = "its record is unreadable";
        return Requeue::Never;
    }
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    if (!prog || !guest::ok(prog, kProgFlags + 1)) {
        *why = "its record has no progress (0x132a40 resumes only through it)";
        return Requeue::Never;
    }
    uint8_t done_state = 0;
    if (done_here(rec, &done_state)) {
        *why = "this save has it done";
        return Requeue::Never;
    }
    if (pc > kProgPcMax) {
        *why = "its pc is past what the progress byte holds";
        return Requeue::Never;
    }
    const uint64_t list = guest::call(c, base() + kListOf, sc, rec);
    if (!listed_in(sc, list, rec)) {   // a reset's flush unlinked it; its content's next load lists a fresh record
        *why = "not in its trigger list (its content was not loaded again yet)";
        return Requeue::Later;
    }
    const bool at_end = passed && static_cast<int64_t>(pc) >= count_of(rec);
    if (runs(rec) && !at_end) {
        *why = "it ran since its content's load";
        return Requeue::Never;
    }
    const uint8_t state = guest::rd<uint8_t>(prog + kProgState), at = guest::rd<uint8_t>(prog + kProgPc);
    guest::call(c, base() + kUnlink, list, rec, 0);   // 0x132a40 lists it first and 0x132dc0 has no "already listed" test
    guest::wr<uint8_t>(prog + kProgState, 1);
    guest::wr<uint8_t>(prog + kProgPc, static_cast<uint8_t>(pc));
    State& s = st();
    if (passed) {
        s.pass_rec = rec;
        s.passed_slot = 0;
    }
    guest::call(c, base() + kResume, sc, rec, 1);
    if (passed) {
        *passed = s.passed_slot;
        s.pass_rec = 0;
        s.passed_slot = 0;
    }
    if (queued(rec)) return Requeue::Queued;
    guest::wr<uint8_t>(prog + kProgState, state);   // no free run slot: listed again as it was, its progress as its load left it
    guest::wr<uint8_t>(prog + kProgPc, at);
    *why = "no free run slot (tried again next tick)";
    return Requeue::Later;
}

}  // namespace detail

bool passing(const ::Ctx* c) {
    State& s = st();
    if (!c->x[1]) return false;
    if (c->x[1] == s.pass) return true;
    uint64_t rec = 0;
    if (!s.pass_rec || !guest::read(c->x[1], rec) || rec != s.pass_rec) return false;
    s.passed_slot = c->x[1];   // our resume's queue (0x132a40 picked the slot)
    return true;
}

int on_record_queued(::Ctx* c) {
    const uint64_t slot = c->x[1];
    if (passing(c)) return 0;   // our own insert of a granted or released record
    const bool authority = link::in_session() && link::is_authority();
    if (!authority && !link::visiting()) return 0;   // single player, a host before its channel: the game's own
    const uint64_t sc = c->x[0];
    uint64_t rec = 0, key = 0;
    if (!guest::read(slot, rec) || !detail::key_of(sc, rec, &key)) return 0;   // not a record we can name: the game's own
    const uint64_t from = c->x[30] - base();
    const Source src = one_of(kNotifiedFrom, from) ? Source::Notice : from == kResumedFrom ? Source::Resume : Source::Poll;
    if (src == Source::Notice) {
        uint32_t kind = 0;
        if (guest::read(sc + kNoticeKind, kind) && posters::local_kind(kind)) {
            say_local(key, kind);
            return 0;
        }
    }
    (void)kPolledFrom;   // every other caller (the pollers, ours) is read as a poller's
    if (src == Source::Resume) return park_resumed(c, slot, rec, key, authority);   // keyed after its content's load
    if (authority) return detail::authority_queued(c, sc, slot, rec, key, src);
    return member_queued(c, slot, rec, key, src);
}

void on_verdict_message(::Ctx*, int, uint8_t, wire::Reader& r) {
    const uint64_t key = r.u64();
    const auto v = static_cast<Verdict>(r.u8());
    const uint8_t node = r.u8();
    const uint32_t gen = r.u32();
    if (!r.ok() || static_cast<uint8_t>(v) < 1 || static_cast<uint8_t>(v) > 4) return;
    State& s = st();
    for (Ask& a : s.asks) {
        if (a.key != key) continue;
        const double now = qpc::seconds();
        if (v == Verdict::Granted && a.gen != gen) {
            if (a.gen) NXLOG_W(kTag, "Co-op claims: record %s: the grant's generation is %u now (was %u)", detail::name(key).c_str(), gen, a.gen);
            a.gen = gen;
        }
        if (a.step == Step::Waiting && !a.answered) {
            a.answered = true;
            a.verdict = v;
            a.claimed = v == Verdict::Granted;
            a.node = node == wire::kNobody ? -1 : node;
            // The authority's claim clock runs from its grant; an answer that is slow here is what a "given up" there follows.
            NXLOG_I(kTag, "Co-op claims: record %s: the authority's answer: %s (n%d, claim gen %u), %.1f s after its queue here, %.1f s "
                    "after the last ask", detail::name(key).c_str(), verdict_name(v), a.node, gen, now - a.made, now - a.sent);
            return;
        }
        if (a.step == Step::Running && v == Verdict::GivenUp)
            NXLOG_W(kTag, "Co-op claims: record %s runs here and the authority gave its claim up (no beat or re-ask reached it in "
                    "time; %.1f s after its queue here): its copy there runs only if it was parked there, and this run's end still "
                    "counts there", detail::name(key).c_str(), now - a.made);
        else if (v != Verdict::Granted)   // a grant again answers a re-ask that crossed the first
            NXLOG_I(kTag, "Co-op claims: record %s: a later answer %s (n%d) ignored, %.1f s after its queue here (its ask is %s)",
                    detail::name(key).c_str(), verdict_name(v), node == wire::kNobody ? -1 : node, now - a.made,
                    a.step == Step::Running ? "running" : a.step == Step::Waiting ? "answered" : "being spent");
        return;
    }
    if (v == Verdict::Granted) {   // a late grant for a record decided here already: never run, the claim ends
        send_end(key, End::NotTaken, 0, gen);
        NXLOG_I(kTag, "Co-op claims: record %s granted (gen %u) after it was decided here: not taken", detail::name(key).c_str(), gen);
    }
}

void tick(::Ctx* c) {
    State& s = st();
    const double now = qpc::seconds();
    const double dt = s.ticked ? std::min(now - s.ticked, 1.0) : 0.0;
    s.ticked = now;
    const uint64_t sc = contentslists::scheduler(base());
    const bool authority = link::in_session() && link::is_authority();
    if (!entry::in_trip()) settle_resumed(c, sc, authority);   // before both sides' passes: what it parks or asks is seen this tick
    if (authority) {   // a member's tables: nothing of them lives on while this process is the authority
        s.asks.clear();
        s.cut.clear();
    } else {
        member_tick(c, sc, dt);
    }
    detail::authority_tick(c, sc);
}

void on_member(int node, bool joined) {
    if (!joined && link::in_session() && link::is_authority())
        NXLOG_I(kTag, "Co-op claims: node %d left: its record claims are given up by the lease registry (its parked records run "
                "here)", node);
}

void on_session_change(bool joined) {
    State& s = st();
    s.local_said.clear();
    detail::authority_session(joined);
}

void reset() {
    st() = State{};
    detail::authority_reset();
    detail::end_reset();
}

double last_run() { return st().ran_at; }

uint64_t running_key() {
    if (link::is_authority()) return 0;
    for (const Ask& a : st().asks)
        if (a.step == Step::Running) return a.key;
    return 0;
}

uint32_t running_gen() {
    if (link::is_authority()) return 0;
    for (const Ask& a : st().asks)
        if (a.step == Step::Running) return a.gen;
    return 0;
}

Apply apply_progress(uint64_t key, bool ran_bit, int state, std::string* what) {
    const uint64_t sc = contentslists::scheduler(base());
    const uint64_t rec = detail::record_of(sc, key);
    if (!rec) {
        *what = "its content is not loaded here";
        return Apply::Refused;
    }
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    if (!prog || !guest::ok(prog, kProgFlags + 1)) {
        *what = "its record has no progress here";
        return Apply::Refused;
    }
    const bool bit = ran_bit && detail::set_ran_bit(sc, rec, prog, "ran on a member (its effects)");
    const uint8_t was = guest::rd<uint8_t>(prog + kProgState);
    const bool moved = state >= 0 && was != state;
    if (moved) guest::wr<uint8_t>(prog + kProgState, static_cast<uint8_t>(state));
    what->clear();
    if (ran_bit) *what += bit ? "ran bit set" : "ran bit already set";
    if (state >= 0) *what += journal::fmt("%sprogress state %s%u%s", ran_bit ? "; " : "", moved ? "" : "already ", static_cast<unsigned>(moved ? was : state),
                                          moved ? journal::fmt(" -> %d", state).c_str() : "");
    return bit || moved ? Apply::Done : Apply::Same;
}

bool member_running(uint64_t rec, uint64_t* key, bool* granted) {
    if (!rec || link::is_authority()) return false;
    for (const Ask& a : st().asks) {
        if (a.step != Step::Running || a.rec != rec) continue;
        if (key) *key = a.key;
        if (granted) *granted = a.claimed;
        return true;
    }
    return false;
}

std::string member_ask_text(uint64_t rec) {
    if (!rec) return "no record runs";
    if (link::is_authority()) return "this process is the authority";
    for (const Ask& a : st().asks) {
        if (a.rec != rec) continue;
        const double age = qpc::seconds() - a.made;
        if (a.step == Step::Waiting)
            return journal::fmt("its ask %s waits (%s, %.1f s after its queue)", detail::name(a.key).c_str(),
                                a.answered ? verdict_name(a.verdict) : "no answer yet", age);
        if (a.step == Step::Spend)
            return journal::fmt("its ask %s is being spent (%s, %.1f s after its queue)", detail::name(a.key).c_str(), a.why, age);
    }
    return journal::fmt("no ask of this player's on record 0x%llx", static_cast<unsigned long long>(rec));
}

std::string record_name(uint64_t key) { return detail::name(key); }

}  // namespace nxrt::games::pkp::coop::claims

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's record claims, the authority's copy of a member's run (pkp_coop_claims.h): ended through the game's
// own path, or taken over at a left member's pc. RE: modding-docs coop-v2/RECORD-RUN-RE.md.
//
// A member's run ended (RecordEnd Ran): the authority's copy is queued at pc = its action count through the game's own resume
// 0x132a40 (force 1, progress +0xc 1 / +0xd count), let through the claims' hook (passing()), so the game's queue does its writes
// (listed, queued bit, progress +0xe ran bit, the run slot). The next tick 0x131200 finds pc >= count and does only its end writes
// (runs + 1; mode 0: progress +0xc 2 with +0xd = count; mode 1: its done bits, +0xc / +0xd 0), with no action and no wait; 0x134b80
// then unlinks it. spend() copies those writes by hand (all but mode 0's +0xd = count) and stays for what the resume cannot take: a
// record with no action (count 0: a 0x7fffffff record takes 0x131200's pc-0 condition retest there, not its end), no progress, done
// in this save, not in its trigger list, or no free run slot.
// A member that left mid-run (the lease's owner left, its last beat's word pc + 1): its run is resumed here at that pc through the
// same 0x132a40, the cursor rebuilt by 0x1309a4's length skip; the rest of the record runs on this process, so its scenes play on
// the authority's own player (no presentation mute: RECORD-RUN-RE Q6's id class list is open). The beat is up to 2 s old, so the
// actions the member made since can run again here.
//
// Lines (tag "Co-op claims:"): the copy's end path (game's / spent by hand, why) with its progress before, and once the game's end
// ran its runs, progress and done bit after; a take-over's pc, count and outcome.
#include "core/pkp_coop_claims.h"

#include <vector>

#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::claims::detail {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kRecProgress = 0x48, kRecSize = 0x50;
constexpr uint64_t kProgState = 0xc, kProgPc = 0xd, kProgFlags = 0xe;
constexpr double kEndWaitMax = 5.0;   // a copy queued for the game's end still queued this long is reported and forgotten

struct Ending {   // a copy queued at its end, waiting for 0x131200
    uint64_t key, rec, slot;
    uint16_t runs;
    int count;
    double at;
};
struct State {
    std::vector<Ending> ending;
};
State& st() {
    static State s;
    return s;
}

std::string progress_text(uint64_t rec) {
    if (!guest::ok(rec, kRecSize)) return "unreadable";
    const uint64_t prog = guest::rd<uint64_t>(rec + kRecProgress);
    const uint16_t bits = guest::rd<uint16_t>(rec + layout::kContentsRecState);
    if (!prog || !guest::ok(prog, kProgFlags + 1))
        return journal::fmt("runs %u, no progress, state bits 0x%x", runs(rec), bits);
    return journal::fmt("runs %u, progress %u / pc %u / flags 0x%02x, state bits 0x%x", runs(rec), guest::rd<uint8_t>(prog + kProgState),
                        guest::rd<uint8_t>(prog + kProgPc), guest::rd<uint8_t>(prog + kProgFlags), bits);
}

}  // namespace

void end_copy(::Ctx* c, uint64_t sc, uint64_t key, uint64_t rec, uint64_t slot, const std::string& why) {
    const std::string n = name(key);
    const int count = count_of(rec);
    const std::string before = progress_text(rec);
    const char* refused = "";
    if (count > 0) {
        if (slot) let_go(rec, slot);   // parked here: out of its slot, still listed, so 0x132a40 queues it again
        uint64_t run = 0;
        const uint16_t was = runs(rec);
        if (resume(c, sc, rec, static_cast<uint32_t>(count), &refused, &run) == Requeue::Queued) {
            st().ending.push_back(Ending{key, rec, run, was, count, qpc::seconds()});
            NXLOG_I(kTag, "Co-op claims: record %s: its copy here ends through the game's own path (%s): queued at pc %d = its count "
                    "through 0x132a40 (run slot 0x%llx, %s before, %s); 0x131200 ends it next tick", n.c_str(), why.c_str(), count,
                    static_cast<unsigned long long>(run), before.c_str(), slot ? "was parked here" : "was not queued here");
            return;
        }
    } else {
        refused = "it has no action (0x131200 would retest its condition at pc 0, not end it)";
    }
    spend(c, sc, rec, slot);
    NXLOG_I(kTag, "Co-op claims: record %s spent here by hand, not run (%s): the game's own end refused it (%s; count %d); %s before, %s "
            "after", n.c_str(), why.c_str(), refused, count, before.c_str(), progress_text(rec).c_str());
}

TakeOver take_over(::Ctx* c, uint64_t sc, uint64_t key, uint64_t rec, uint64_t slot, uint32_t pc, int node, uint64_t* run,
                   const char** why) {
    const std::string n = name(key);
    const int count = count_of(rec);
    uint8_t state = 0xff;
    // What resume() would refuse, tested before the copy leaves its slot, so a refusal leaves it as it was.
    if (count <= 0) *why = "it has no action";
    else if (done_here(rec, &state)) *why = "this save has it done";
    else if (state == 0xff) *why = "it has no progress (0x132a40 resumes only through it)";
    else if (pc > static_cast<uint32_t>(count)) *why = "its pc is past its count";
    else if (runs(rec) && pc < static_cast<uint32_t>(count)) *why = "it ran here since its content's load";
    else if (!listed(c, sc, rec)) *why = "not in its trigger list";
    else *why = nullptr;
    if (*why) {
        NXLOG_W(kTag, "Co-op claims: record %s: n%d left at pc %u of %d: not taken over here (%s; %s)", n.c_str(), node, pc, count, *why,
                progress_text(rec).c_str());
        return TakeOver::Refused;
    }
    if (slot) let_go(rec, slot);
    *why = "";
    const std::string before = progress_text(rec);
    // The actions before pc ran on the member only: its content-state steps are made here first, as this copy's run would have.
    cstate::taken_over(c, sc, rec, n, node, pc);
    if (resume(c, sc, rec, pc, why, run) == Requeue::Queued) {
        NXLOG_I(kTag, "Co-op claims: record %s: n%d left mid-run: taken over here at pc %u of %d through 0x132a40 (run slot 0x%llx, %s "
                "before); its %d remaining action(s) run on this player", n.c_str(), node, pc, count,
                static_cast<unsigned long long>(*run), before.c_str(), count - static_cast<int>(pc));
        return TakeOver::Queued;
    }
    NXLOG_E(kTag, "Co-op claims: record %s: n%d left at pc %u of %d: its take-over was not queued (%s): it is out of its slot and "
            "stays listed (its trigger may queue it again); %s", n.c_str(), node, pc, count, *why, progress_text(rec).c_str());
    return TakeOver::Lost;
}

void end_tick(::Ctx* c, uint64_t sc) {
    State& s = st();
    const double now = qpc::seconds();
    for (size_t i = 0; i < s.ending.size();) {
        const Ending e = s.ending[i];
        const std::string n = name(e.key);
        if (record_of(sc, e.key) != e.rec) {
            NXLOG_W(kTag, "Co-op claims: record %s: its content went before the game's end of its copy was seen (an area load or a "
                    "scheduler reset)", n.c_str());
        } else if (queued(e.rec)) {
            if (now - e.at < kEndWaitMax) {
                ++i;
                continue;
            }
            NXLOG_W(kTag, "Co-op claims: record %s: its copy, queued at pc %d for the game's end, is still queued after %.0f s (%s, slot "
                    "0x%llx): the run queue did not reach it", n.c_str(), e.count, kEndWaitMax, progress_text(e.rec).c_str(),
                    static_cast<unsigned long long>(e.slot));
        } else {
            uint8_t state = 0xff;
            const bool done = done_here(e.rec, &state);
            NXLOG_I(kTag, "Co-op claims: record %s: its copy here ended through the game's own path after %.0f ms (runs %u -> %u, %s, "
                    "done %u, %s its trigger list)", n.c_str(), (now - e.at) * 1000.0, e.runs, runs(e.rec),
                    progress_text(e.rec).c_str(), done ? 1u : 0u, listed(c, sc, e.rec) ? "still in" : "out of");
        }
        s.ending.erase(s.ending.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void end_reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::claims::detail

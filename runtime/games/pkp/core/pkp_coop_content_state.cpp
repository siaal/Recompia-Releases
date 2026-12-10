// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's content state (pkp_coop_internal.h, pkp_contents_state.h): a member's run of a content record makes
// that record's content-state steps (its counters, flags and timers) on the authority too.
//
// Since slice R14 a record runs on one process only (pkp_coop_claims.h); when a member runs it, the authority's copy is spent and
// never runs. A content's counters, flags and timers live in the save of whoever runs the step (the six handlers write the entry's
// save block, no role test), so a member's step stayed in the member's memory and the group's save (the authority's) kept the old
// value. The content's records that wait on it then never matched on the authority, its records that wait on the old value matched
// there instead, and the member's own copies are the claims' to refuse as done: the content stalls, or goes back. Chef Dente's
// hamburger steak (content 497) is the case seen: a member whose own bag held the frying pan or the steak ran rec 7 / rec 8 (set
// flag 0 / flag 1); the host kept both clear, so its rec 11 played "ask the professor how to make a pan" (scene 1216) at every
// talk and rec 13 (scene 1227, which closes quest 388) never ran.
// The story talks of such a run are made here by pkp_coop_skits.cpp; the rest of a member's run (world actions) is not made here:
// see pkp_coop_orders.cpp and the open items of ESCORT-WALK-RE.md section 6.
//
// member_ran (from the claims, next to the story talks): every content-state step of the record, in its order, through the game's
// own handler, as the record's run here would have made them. A take-over (a member left mid-run: the rest runs here from its pc)
// makes the steps before that pc. An action list that does not read to the end (an id with no known length) makes nothing past
// the last action read (a later step could undo an earlier one): a full replay then makes none, and says so.
// Stuck saves (0.24.0 and older) are repaired for flags by the reconcile's shape F (pkp_coop_reconcile.cpp); a counter or a timer
// cannot be told from the save (an add has no target value), so those are logged there, not repaired.
// leaves_line: a record's flag leaves against this process's flags (the claims' ask and grant lines), so a log shows whether a
// member's poller matched a record on flags the authority does not hold (a member's own content state is never sent to it).
#include "core/pkp_contents_actions.h"
#include "core/pkp_contents_lists.h"
#include "core/pkp_contents_state.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstdint>
#include <string>
#include <vector>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::cstate {

namespace {

constexpr const char* kTag = "pkp";

void replay(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from, uint32_t upto, const char* why) {
    if (!c || !link::is_authority()) return;
    const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
    std::vector<uint64_t> steps;
    uint32_t stop = 0, pc = 0;
    const contentsactions::Walk w = contentsactions::each_action(sc, rec, [&](uint64_t at, uint32_t id, uint32_t) {
        if (pc++ >= upto) return true;
        if (contentsstate::handler_of(id)) steps.push_back(at);
        return false;
    }, &stop);
    const bool whole = w == contentsactions::Walk::Ended || (w == contentsactions::Walk::Stopped && upto != UINT32_MAX);
    if (!whole) {
        NXLOG_W(kTag, "Co-op content state: record %s %s n%d: its action list %s after %u action(s); its %zu content-state step(s) read "
                "so far are not made here (a later one could undo them)", name.c_str(), why, from,
                w == contentsactions::Walk::Unknown ? journal::fmt("stops at 0x%x (no known length)", stop).c_str() : "could not be read", pc,
                steps.size());
        return;
    }
    if (steps.empty()) {
        NXLOG_I(kTag, "Co-op content state: record %s %s n%d: no content-state step%s", name.c_str(), why, from,
                upto != UINT32_MAX ? journal::fmt(" before pc %u", upto).c_str() : "");
        return;
    }
    uint32_t before = 0, after = 0;
    const bool had = contentsstate::flags(base(), sc, index, &before);
    for (const uint64_t at : steps) {
        const std::string was = contentsstate::slot_text(base(), sc, index, at);
        const bool ok = contentsstate::run(c, base(), sc, at, index);
        NXLOG_I(kTag, "Co-op content state: record %s %s n%d: its step \"%s\" made here too (entry %u): %s -> %s%s", name.c_str(), why,
                from, contentsstate::step_text(at).c_str(), index, was.c_str(), contentsstate::slot_text(base(), sc, index, at).c_str(),
                ok ? "" : " (not run: the entry has no save block here)");
    }
    const bool has = contentsstate::flags(base(), sc, index, &after);
    NXLOG_I(kTag, "Co-op content state: record %s: %zu step(s) made; content flags here %s -> %s", name.c_str(), steps.size(),
            had ? journal::fmt("0x%08x", before).c_str() : "(not read)", has ? journal::fmt("0x%08x", after).c_str() : "(not read)");
}

}  // namespace

void member_ran(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from) {
    replay(c, sc, rec, name, from, UINT32_MAX, "ran on");
}

void taken_over(::Ctx* c, uint64_t sc, uint64_t rec, const std::string& name, int from, uint32_t pc) {
    if (pc) replay(c, sc, rec, name, from, pc, "taken over from");
}

std::string leaves_line(uint64_t rec) {
    const uint64_t sc = contentslists::scheduler(base());
    bool all = true;
    const std::string t = contentsstate::flag_leaves_text(base(), sc, rec, &all);
    if (t.empty()) return t;
    uint32_t w = 0;
    const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
    const std::string word = contentsstate::flags(base(), sc, index, &w) ? journal::fmt("0x%08x", w) : std::string("(not read)");
    return journal::fmt("its flag leaves: %s; content flags here %s%s", t.c_str(), word.c_str(),
                        all ? "" : ": the record would not match here on its flags");
}

}  // namespace nxrt::games::pkp::coop::cstate

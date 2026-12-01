// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's one way to say no (co-op robustness plan, module refuse). A co-op part that refuses something (a press,
// a message, a claim, a step) says so through say(): one journal line per refusal in the reason's area, rate-limited per reason, with
// the count of what the limit left out, and the player's line when the refusal answers that player's own input. Every reason seen is
// counted, and summary lines list them every kSummaryEvery and at the end of a session, so a tester log answers "what was refused,
// how often" without a grep per part.
//
// Each part declares its reasons beside the code that refuses, as constexpr Reason (there is no central list to edit). The id is
// stable and greppable ("talk.held", "lease.beat_unheld"): "<part>.<why>". A Reason's identity is its address, so declare each once.
//
//   j.talk: talk.held n1 member | in: character 0x00120003 (data id 18, idx 3) slot 0 | REFUSED talk.held for n2 (Name) | +3 since 9.1 s
//   Co-op refusals (5 min): talk.held x4, lease.beat_unheld x1
//
// Player lines go only with refusals of a player's own input (a press, a talk, a menu, a travel); everything else is Log. A player
// line is shown on every call (it answers that press), the journal line only within the reason's rate.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"
#include "core/pkp_journal.h"
#include "core/pkp_strings.h"

namespace nxrt::games::pkp::coop::refuse {

enum class Tell : uint8_t {
    Log,      // the journal line and the counts
    Player,   // those and the player's line (Reason::line)
};

struct Reason {
    const char* id;              // "<part>.<why>": stable, greppable
    journal::Area area;          // the journal area the line goes to (the refusing part's own, so its greps keep finding it)
    double every;                // the first line at once, then at most one per `every` s with "(+k since <t> s)"; 0: every one
    Tell tell = Tell::Log;
    strings::Str line = {};      // the player's line (Tell::Player only); {0} is the name of the refusal's node
};

// A refusal: the journal line (rate-limited per reason) and the counts; node is the player it is about (its name goes in the line),
// or -1. With Tell::Player the player's line is queued for when this player can walk (notice::post).
void say(const Reason& r, int node, const char* fmt, ...) PKP_JOURNAL_PRINTF(3, 4);
// The same for a refusal answering a press from inside the game's own call: the player's line goes to the game's message log at once,
// on the player's event slot (notice::line).
void say_now(::Ctx* c, uint8_t slot, const Reason& r, int node, const char* fmt, ...) PKP_JOURNAL_PRINTF(5, 6);

// The summary every kSummaryEvery while any reason was seen since the last one (once a frame).
void tick();
// This process joined or left a session (pkp_coop_link.cpp): a summary of the session that ended, the counts start again.
void on_session_change(bool joined);
void reset();

}  // namespace nxrt::games::pkp::coop::refuse

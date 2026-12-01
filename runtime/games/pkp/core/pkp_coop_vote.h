// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's own group vote on an area change (co-op robustness plan, slice R7c; modding-docs coop-v2/
// TRAVEL-OWN-VOTE-RE.md section 6). It replaces the game's kind-1 area poll, whose readiness test (0x5815bc) reads the vanilla member
// records and refused every area change of a group with one member whose record it did not trust (POLL-BUSY-RE.md): a game system that
// fights the co-op model (PROJECT.md 6.7). What a move is and how the host departs stays in pkp_coop_travel.cpp; this file is the vote.
//
// The vote lives on the authority. One runs at a time: a press for the same stage while one runs joins it, a press for another stage
// is refused (VoteResult id 0 to that presser, "travel.vote_busy").
//   - It is a claim (pkp_coop_lease.h kind vote, key = the vote's id, owner = the presser's node), beaten by the presser while the vote
//     runs: the presser leaving the session or going silent for the beat ttl gives it up, and the vote ends "the presser left".
//   - Voters are the session's players now (this process and link::members()), read again every frame: a member who joins mid-vote is
//     asked at once (VoteOpen to it), a member who leaves drops out of the count.
//   - Each voter answers once (VoteAnswer; the authority's own player locally). A voter who has not answered kSilentYes after it was
//     asked counts as yes; the presser is yes. Any No ends the vote; every voter yes passes it.
//   - Every end, pass or called off, reaches travel::on_vote_decided on every process (the authority directly, the members by
//     VoteResult), so a script StartPoll held for the vote is always answered and never hangs.
// The prompt: the game's own yes / no box (ui/MESSAGE-CHOICE-RE.md) is mapped but has never been run, and a new key to say No would
// need a binding with a Settings row; so a voter gets a countdown line ("<name> wants to change areas: going with the group in N s")
// and answers yes when it runs out, or No when the game would refuse it a trip now (in a minigame, 0x16918). The presser gets
// "waiting for the group (N of M ready)"; everyone gets the result line.
//
// Lines (tag "Co-op vote:", PROJECT.md 6.8): opened (id, presser, source, stage, voters), each answer (node, yes / no, why), each
// silent yes, voters added / removed with the count, joined or refused presses, passed / called off with the reason and the node it
// names, each member's countdown and answer, and every result received.
#pragma once
#include <cstdint>
#include <string>

#include "nxrt/abi.h"
#include "core/pkp_coop_wire.h"

namespace nxrt::games::pkp::coop::vote {

// What the presser did: a script's StartPoll held for the vote (the map, the return home, an event's own poll), a move by
// destination index (0xbda20) or an area gate's entry (0x7b0d80) held for it.
enum class Source : uint8_t { Script = 1, Index = 2, Gate = 3 };
// Why a vote, or the departure after it, ended without a move.
enum class Why : uint8_t {
    None = 0,
    SaidNo = 1,        // a voter (node) said no
    PresserLeft = 2,   // the presser (node) left the session or stopped beating its claim
    Loading = 3,       // a voter (node) stayed in its own trip window past the departure's wait
    NotReady = 4,      // a departure test failed on the host (online, record, stage, minigame)
    Busy = 5,          // another vote or move runs
    NoStart = 6,       // the departure was made but no stage change began
    Session = 7,       // the session ended under it
    NoAnswer = 8,      // a member's press had no answer from the authority in time
};
const char* source_name(Source s);
const char* why_name(Why w);

// An end, on every process.
struct Decision {
    uint32_t id = 0;   // 0: a press refused before any vote opened
    bool passed = false;
    Why why = Why::None;
    int node = -1;     // the node the why names, or -1
    int presser = -1;
    Source source = Source::Script;
    uint8_t stage = 0;
};

// The authority: a vote for this press. Returns the vote's id (a new one, or the running one for the same stage, which the press
// joins), or 0 when another stage's vote runs (refused, the line said).
uint32_t open(::Ctx* c, int presser, Source source, uint8_t stage, uint8_t from);
// A member: its press goes to the authority (VoteAsk). False when it could not be sent.
bool ask(Source source, uint8_t stage, uint8_t from);
// This player is in a minigame (0x16918 on its own member index): the test cb 0x7c makes before a departure (TRAVEL-OWN-VOTE-RE 2,
// row 1a). A voter answers no then; the host's departure is refused then. Game thread.
bool own_minigame(::Ctx* c);
// The stage of the vote this process knows to run (the authority's own, a member's from VoteOpen), 0 when none.
uint8_t running_stage();
// The authority: node's part in the running vote, for a leaver's line (pkp_coop_join.cpp): "none", "presser of <id> (it ends)", or
// "voter of <id>, <answer> (<n> -> <n-1> voters)". The vote's own tick takes the leaver out (its claim, its count) with its lines.
std::string part_of(int node);
// The authority: the departure after a passed vote was called off (travel); the members hear it as a second VoteResult.
void departure_off(::Ctx* c, uint32_t id, Why why, int node, uint8_t stage);
// The messages (pkp_coop_link.cpp).
void on_ask_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);      // the authority: a member's press
void on_open_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);     // a member: a vote runs (or its count changed)
void on_answer_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // the authority: a member's answer
void on_result_message(::Ctx* c, int from, uint8_t origin, wire::Reader& r);   // a member: a vote ended
// The voters, the answers, the countdowns and the lines (once a frame, game thread).
void tick(::Ctx* c);
void on_session_change(bool joined);
void reset();

}  // namespace nxrt::games::pkp::coop::vote

namespace nxrt::games::pkp::coop::travel {
// Defined in pkp_coop_travel.cpp: a vote ended (on the authority from vote::tick or a refused press, on a member from VoteResult).
// The authority departs on a pass; every process answers a script StartPoll it holds for the vote.
void on_vote_decided(::Ctx* c, const vote::Decision& d);
}  // namespace nxrt::games::pkp::coop::travel

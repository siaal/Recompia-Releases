// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's story, what its files share (pkp_coop_story.cpp has the whole account): the quest words and lists,
// the targets, and the authority's catch-up (pkp_coop_story_catchup.cpp). For pkp_coop_story*.cpp only; every other module uses
// the story namespace of pkp_coop_internal.h.
#pragma once
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_layout.h"

#include <cstdint>

namespace nxrt::games::pkp::coop::story {

inline constexpr uint32_t kQuestMax = layout::kQuestWordCount;   // ids 1..1000; word of id at save root + layout::quest_word(id)
inline constexpr uint8_t kListed = 1;                            // a quest no one has started: not sent
inline constexpr uint8_t kStarted = 2, kComplete = 3, kClosed = 4;   // the states a quest can be shared at; a received state past
                                                                     // kClosed is one no pump step reaches
// The quest lists QL = GM+0x3b9328 (C, state 1: count +0, u16 ids +4; A, state 2: count +0x60, {u32 id, f32 timer} at +0x64; B,
// state 3: count +0x1b8, u16 ids +0x1bc; 40 at most each).
inline constexpr uint64_t kListC = 0x0, kListCIds = 0x4, kListA = 0x60, kListAEntries = 0x64, kListB = 0x1b8, kListBIds = 0x1bc;
inline constexpr uint64_t kListAEntry = 8, kListATimer = 4;   // A's entry {u32 id (low u16), f32 timer} (0x11b600, 0x119640 timer 0)
inline constexpr uint32_t kListCap = 0x28;
inline constexpr uint64_t kStoryBusy = 0x1186ec;   // 0x1186ec(0): the pump is busy

// pkp_coop_story.cpp. save_root: R when m_story is readable; story(): S = R + 0x4a26a0 (0: none); quest_words(): R when every quest
// word is readable; state_at: quest (index + 1)'s state; quest_flag: its flag (0x5d86e4). story_shared_here: the game's own session is
// up, on a member in the host's world. quest_lists: QL (0: not there); area_stage: GM+0x18. stage_listing_open: 0x119640's own gate;
// rebuild_lists: the stage start's rebuild 0x11933c + 0x119640 (the lists put back when it left all of them empty: false).
// targets(): per quest (index) the state this process catches up to.
uint64_t save_root();
uint64_t story();
uint64_t quest_words();
uint8_t state_at(uint64_t words, uint32_t i);
bool quest_flag(::Ctx* c, uint64_t s, uint32_t id);
bool story_shared_here();
uint64_t quest_lists();
uint8_t area_stage();
bool stage_listing_open(::Ctx* c);
bool rebuild_lists(::Ctx* c, uint64_t ql);
uint8_t* targets();

namespace catchup {
// The authority's catch-up (pkp_coop_story_catchup.cpp). tick: our flags left to clear, then one catch-up pass (once a frame, from
// story::tick); run: one pass (after a StoryStates or a StoryDigest); replaying: a pump step running now is one the catch-up replays
// (its music is not played); on_session_change: our flags go to the next tick's clear, the chase starts over; on_area_entry: given-up
// quests are chased again.
void tick(::Ctx* c);
void run(::Ctx* c);
bool replaying(::Ctx* c);
void on_session_change();
void on_area_entry();
void reset();
}  // namespace catchup

}  // namespace nxrt::games::pkp::coop::story

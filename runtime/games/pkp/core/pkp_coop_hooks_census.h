// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's hook census (logs only; PROJECT.md 6.8). Co-op registers a few hundred hook sites (pkp_coop.cpp); a site
// that is missing or never reached would otherwise show only as a feature that quietly does nothing. The census says, in the log:
//   - at install: how many of the wanted sites got a hook, and each one that did not (its main offset and the name co-op gives it);
//   - at the site check (first frame): every site that is not as expected, with the word found (the check itself stops at the first
//     and turns co-op off; this names them all);
//   - every 5 minutes and at each session's end: how many sites fired since the last such line, and how many never fired since
//     install; at the end also the sites that never fired (main offsets and names, the first kMaxListed).
// The count of a site is one relaxed atomic increment in the hook's entry path (pkp_coop.cpp's hook): no lock, no allocation.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/pkp_site_check.h"
#include "nxrt/abi.h"

namespace nxrt::games::pkp::coop::hooks_census {

constexpr size_t kMaxSites = 512;   // sites the census counts; install() keeps no more (and says so)

struct Row {
    HookSite at;
    std::string_view name;   // what co-op calls the site
    bool installed;          // the hook add gave an id
};

// Co-op's install (main thread): the wanted sites in the order of their indexes (the index fired() takes) and what each add gave.
// Counts start at zero. Logs the install line and a warning for each site without a hook.
void install(uint64_t base, const Row* rows, size_t n);
// The site check found a site that is not as expected (co-op turns itself off): a warning for every such site.
void report_bad_sites();
// The check passed and the hooks are armed: the windows start.
void armed();
// A hook of site `index` was entered (any thread).
void fired(size_t index);

// The 5-minute line, once a frame (the registry's tick).
void tick(::Ctx* c, bool in_game);
// This process joined or left the session's channel; leaving writes the end lines.
void on_session_change(bool joined, bool authority);
// Co-op's hooks are removed: the end lines when a session or the run has not had them, then the state is cleared.
void reset();

}  // namespace nxrt::games::pkp::coop::hooks_census

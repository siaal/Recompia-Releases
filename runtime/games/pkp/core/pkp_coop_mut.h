// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: co-op mutation twins for the test kit. COOP_MUT_IF("name") is true when the twin `name` is requested ([test] coop_mut =
// "a,b" or env NXRT_TEST_COOP_MUT, substring match) and then the code takes its OLD (buggy) path, so a test run shows what the fix
// does. Compiled to false unless COOP_RUNTIME_MUT is defined or the build is NXRT_TESTTOOLS. Put the macro where the fix would act
// (after its own condition holds): each time it is taken it logs (first hit at once, then at most every 10 s per twin, with a count).
// Names: fade_lift, talk_cap, escort_caps, depart_cap, ran_bit.
#pragma once

#if defined(COOP_RUNTIME_MUT) || NXRT_TESTTOOLS
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include "nxrt/config.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::mut {

inline bool taken(const char* name) {
    static const std::string list = [] {
        std::string s = config_get_str("test", "coop_mut", "");
        NXLOG_W("pkp", "Co-op mut: twins requested ([test] coop_mut): \"%s\"; each one restores its fix's OLD behaviour", s.c_str());
        return s;
    }();
    if (list.empty() || !std::strstr(list.c_str(), name)) return false;
    struct Slot {
        std::string name;
        double logged = -1e9;
        uint64_t hits = 0, skipped = 0;
    };
    static std::mutex mu;
    static Slot slots[8];
    std::lock_guard<std::mutex> lk(mu);
    for (Slot& s : slots) {
        if (!s.name.empty() && s.name != name) continue;
        const bool fresh = s.name.empty();
        if (fresh) s.name = name;
        ++s.hits;
        const double now = qpc::seconds();
        if (fresh || now - s.logged >= 10.0) {
            NXLOG_W("pkp", "Co-op mut: twin \"%s\" %s: the old behaviour is taken (hit %llu, %llu since the last line)", name,
                    fresh ? "ACTIVE" : "taken again", static_cast<unsigned long long>(s.hits), static_cast<unsigned long long>(s.skipped));
            s.logged = now;
            s.skipped = 0;
        } else {
            ++s.skipped;
        }
        break;
    }
    return true;
}

}  // namespace nxrt::games::pkp::coop::mut

#define COOP_MUT_IF(name) (::nxrt::games::pkp::coop::mut::taken(name))
#else
#define COOP_MUT_IF(name) false
#endif

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's bounded asks (pkp_coop_lease_ask.h): the look that asks again, the give-up.
#include "core/pkp_coop_lease_ask.h"

#include "core/pkp_coop_internal.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::lease::ask::detail {

namespace {
constexpr const char* kTag = "pkp";
}

Live look(const Family& f, const Kind& k, uint64_t key) {
    const Id id = find(k, key);
    if (f.answered && f.answered(key)) {
        end(id, "answered");
        return Live::Yes;   // ended above: the lease finds no claim any more
    }
    // The tries made: the first send, then one per Unknown look so far. The look after the last try sends nothing: the lease gives
    // the claim up on it (renew_max = tries).
    const uint32_t made = unknowns(id) + 1;
    if (made < f.tries) {
        NXLOG_I(kTag, "Co-op ask: %s 0x%llx asked again (%u/%u)", f.name, static_cast<unsigned long long>(key), made + 1, f.tries);
        f.again(key);
    }
    return Live::Unknown;
}

void give_up(const Family& f, uint64_t key, const char* why) {
    refuse::say(f.reason, -1, "%s 0x%llx given up: %u tries %.0f s apart went unanswered (%s)", f.name,
                static_cast<unsigned long long>(key), f.tries, f.every, why);
    if (f.given_up) f.given_up(key, why);
}

Id start(const Kind& k, uint64_t key) {
    const Id open = find(k, key);
    return open ? open : take(k, key, link::self());
}

}  // namespace nxrt::games::pkp::coop::lease::ask::detail

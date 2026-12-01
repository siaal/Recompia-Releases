// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's bounded asks (co-op robustness plan R9, on module lease). One process asks another for something
// until the answer comes (a hello, a first state): the ask is a local claim of its family on the asker. The first send is the
// asker's own (then start()); every `every` seconds the claim's look sends it again (try 2, 3, ... up to `tries`), and the look
// after the last try gives it up: the lease's "given up" line names the claim, the family's refuse line says what went unanswered,
// and the family's given_up runs. The last try is sent one `every` before the give-up, and nothing is sent after it.
// Giving up stops the asking, never the listening: an answer that comes later is still taken by the family (done() then ends
// nothing). A family asks again only with start() on an event of its own (a session, an area entry), never on a timer.
// The lease's rules hold: the clock stops in this process's own trip window (no try is made or counted there), and every claim
// ends at a session change (a family starts its ask after its own session start, or asking() says it is not out).
// Lines (tag "Co-op ask:"): "<name> 0x<key> asked again (<n>/<tries>)" for each try after the first; the lease's taken, ended and
// given up; the family's refuse line at the give-up.
#pragma once
#include <cstdint>

#include "core/pkp_coop_lease.h"
#include "core/pkp_coop_refuse.h"

namespace nxrt::games::pkp::coop::lease::ask {

struct Family {
    KindId id;
    const char* name;                                  // "stock.ask": the claim's name in the lease lines
    double every;                                      // seconds between two tries (the claim's ttl)
    uint8_t tries;                                     // in all, the first send included (at least 2)
    bool (*answered)(uint64_t key);                    // the answer is in: the claim ends at its next look (null: done() only)
    void (*again)(uint64_t key);                       // the next try: the family sends the ask again
    void (*given_up)(uint64_t key, const char* why);   // after the give-up line (null: nothing more)
    refuse::Reason reason;                             // the give-up line ("<part>.<why>")
};

namespace detail {
Live look(const Family& f, const Kind& k, uint64_t key);
void give_up(const Family& f, uint64_t key, const char* why);
Id start(const Kind& k, uint64_t key);
template <const Family& F> Live check(uint64_t key, int);
template <const Family& F> void gave_up(uint64_t key, int, const char* why) { give_up(F, key, why); }
template <const Family& F> inline constexpr Kind kKind{F.id, F.name, F.every, false, &check<F>, &gave_up<F>, F.tries, true};
template <const Family& F> Live check(uint64_t key, int) { return look(F, kKind<F>, key); }
}  // namespace detail

// The first try of the ask on key was sent: its claim (one already out is kept as it is, with its count).
template <const Family& F> Id start(uint64_t key = 0) {
    static_assert(F.tries >= 2, "a bounded ask is sent at least twice");
    return detail::start(detail::kKind<F>, key);
}
// The answer came: the claim ends (false when none was out: given up, or never asked).
template <const Family& F> bool done(uint64_t key, const char* why) { return end(find(detail::kKind<F>, key), why); }
// The ask on key is out (asked, not answered, not given up).
template <const Family& F> bool asking(uint64_t key = 0) { return find(detail::kKind<F>, key) != 0; }

}  // namespace nxrt::games::pkp::coop::lease::ask

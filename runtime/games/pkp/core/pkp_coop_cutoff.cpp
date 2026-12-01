// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: when a session's process is cut off is OUR decision, not the Link Play session's (pkp_coop_internal.h; co-op robustness
// plan 0.5 stage V5a; RE: modding-docs coop-v2/robustness/RE-A1-A2-A6-A7.md 5, coop/online/SESSION-RE.md 4).
//
// What the game did. Its network manager (NM, *(main + layout::kNetManager)) ends this process's own part in the session, the
// "self-disconnect": every one of its ten reasons arms the leave through 0x5373b8(NM, reason) (0x5373a4(reason) is the same with the
// NM loaded), and the NM's per-frame step 0x53c8f0 then leaves the session (0x532590) with an error shown. The reasons that judge the
// link:
//   0 COMMUNICATION_QUALITY   0x53ca60: the worst member's ping stays over 1499 ms for 20 s (a mean of round trips measured on the
//                             game thread, so a long frame or a load raises it: #936); called every frame from then
//   1 RESEND_DATA             0x53be50: 0x200 or more reliable messages are pending (NM+0x28), called every frame from then
//   2 RESEND_COUNT            0x5618a0: one message was resent 255 times (its byte at entry+0x43 wraps; it is called again 256 resends later)
//   6 RETURN_FROM_BG          0x231df8: the game resumes from the background while online (one call)
// and the ones that guard the game's own memory or identity, which are not a judgment of the link: 3 STAGE_MOVE (0xbe5f0 files no
// move after it: a lost StageMove; pkp_coop_travel.cpp holds the area moves, kind 2, before it), 4 BLOCK_REPLICATION (0x20d240: an
// apply failed, or the change list at W+0x920da30 is full: its array of 10000 entries ends where the next field starts), 5 UGC_CHANGE,
// 7 UGC_STAGE_UPLOAD_PERMISSION_DENIED, 8 EXIST_SAME_USER_ID_USER, 9 FAILED_TO_GET_NPLN_USER_ID.
//
// Why it fights our model. The leave is this process's own, whole: on a member it leaves the group's world, on the authority it ends the
// session for every member. Its judgments are the game's own counters (the pending queue, the resend count, a ping measured on the game
// thread), which only the game's visitor model needs: our channel (nxrt/coop_channel.h) already knows who is alive, from its own
// keepalives and acknowledgements, and the drop path (pkp_coop_drop.cpp) already decides what the group does about a member that is
// not. So one slow player, one long load or one lost block could end a session for everyone with no line of ours (the reasons 1, 2
// and 4 were counters nobody could see), by a rule that is not ours.
//
// What replaces it. In a session of the channel (a member or the authority) the reasons that judge the link, 0, 1, 2 and 6, are held:
// the funnel is not run, so nothing is armed. Liveness is the channel's: a member silent for kPeerTimeoutMs, or one that acknowledges
// nothing for kTxStallMs, is dropped by the channel (the R11 watchdog), every claim it held ends, and pkp_coop_drop.cpp waits for it,
// lets the group play on, or closes the member's game. The channel's own session (its node and the authority's, set from the virtual
// network's addresses) outlives a dropped peer, so the hold does not lapse while a member is being dropped and met again; it ends
// only when the session's network is really gone, and then there is no judge of ours. Reasons 3, 4, 5, 7, 8 and 9 are allowed (the
// game's leave runs, the drop path takes what follows) and logged: each guards something the game cannot go on without (3 and 4 would
// lose a move or overrun a full array, which is worse than the cut) or an identity (5, 7, 8, 9); their raisers are read in the RE
// note, and 3 and 4 move into our own rules when the travel hold and the terrain counts (R12) cover them. Outside a session of the
// channel (this process is alone or still joining) every reason is allowed: nothing here changes a game that is not in one.
// Which game path is switched off: 0x5373b8's arming for reasons 0, 1, 2 and 6 in a session (only the arming; the callers go on,
// and each raises again at its next check, which is counted here, never acted on). The quality timer clear of pkp_coop_drop.cpp's
// pause and the "level 3 stays" of pkp_coop_quality.cpp existed only for the leave and are gone with it.
//
// Lines (tag "Co-op cut-off:"): every time the game would have cut (the first raise of a reason's episode: reason, the game's rule, the
// NM's counters, the caller, our standing, what we did), a repeat every kRepeat s of an episode, the episode's end, a line on an
// allowed reason, and a health line every kHealth s in a session (queue depth, the game's quality figures, the channel's members and
// what was held and allowed so far).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_standing.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "nxrt/coop_channel.h"
#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::cutoff {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kGap = 3.0;       // a reason not raised for this long ended its episode
constexpr double kRepeat = 10.0;   // a line in a running episode, at most this often
constexpr double kHealth = 60.0;   // the health line in a session
constexpr int kStallSeconds = 15;  // the channel drops a member that acknowledges nothing for this long (net/coop_stream.h kTxStallMs)

enum class Rule : uint8_t {
    Hold,    // a judgment of the link: ours replaces it while the channel has a session
    Allow,   // guards the game's own memory, a move or an identity: the game's leave runs
};

struct Reason {
    const char* name;   // the game's name (KTGL_ONLINE_E_APPLICATION_SELF_DISCONNECT_*)
    const char* rule;   // what the game decides on
    Rule what;
};

constexpr Reason kReasons[] = {
    {"COMMUNICATION_QUALITY", "the worst member's ping over 1499 ms for 20 s", Rule::Hold},
    {"RESEND_DATA", "more than 511 reliable messages pending", Rule::Hold},
    {"RESEND_COUNT", "one message resent 255 times", Rule::Hold},
    {"STAGE_MOVE", "a StageMove arrived while the trip record was busy", Rule::Allow},
    {"BLOCK_REPLICATION", "a block replication's apply failed or its change list is full", Rule::Allow},
    {"UGC_CHANGE", "the shared island data's owner changed", Rule::Allow},
    {"RETURN_FROM_BG", "the game came back from the background while online", Rule::Hold},
    {"UGC_STAGE_UPLOAD_PERMISSION_DENIED", "the island data's upload was denied", Rule::Allow},
    {"EXIST_SAME_USER_ID_USER", "another member reported this player's user id", Rule::Allow},
    {"FAILED_TO_GET_NPLN_USER_ID", "the account's user id was not available", Rule::Allow},
};
constexpr uint32_t kReasonCount = sizeof kReasons / sizeof kReasons[0];

struct Episode {
    bool on = false;
    double first = 0, last = 0, logged = 0;
    uint32_t calls = 0;         // raises in this episode
    uint32_t since_log = 0;     // ... since its last line
    uint64_t depth_max = 0;     // NM+0x28 at the raises
    uint64_t lr = 0;
};

struct State {
    std::mutex lock;
    Episode ep[kReasonCount];
    uint32_t held[kReasonCount] = {};      // raises held since this process joined its session
    uint32_t allowed[kReasonCount] = {};   // raises allowed since then
    uint32_t unknown = 0;                  // a reason the table does not know (allowed)
    double health = 0;
    std::atomic<double> joining_since{0.0};   // when the standing last became Joining (0: not Joining), set by the game-thread tick
};
State& st() {
    static State s;
    return s;
}

// The NM's figures a line names. All reads are of guest memory and safe from any thread the game's code runs on.
struct Figures {
    uint64_t nm = 0, depth = 0;
    uint32_t level = 0, state = 0, reason = 0, fsm = 0;
    int32_t ping = 0, loss = 0;
    float timer = 0;
    uint8_t host = 0, own = 0;
    bool ok = false;
};
Figures read_nm(uint64_t nm) {
    Figures f;
    f.nm = nm;
    if (!nm || !guest::ok(nm, layout::kNetOwnIndex + 1)) return f;
    f.ok = true;
    f.depth = guest::rd<uint64_t>(nm + layout::kNetPending);
    f.level = guest::rd<uint32_t>(nm + layout::kNetQualityLevel);
    f.ping = guest::rd<int32_t>(nm + layout::kNetQualityPing);
    f.loss = guest::rd<int32_t>(nm + layout::kNetQualityLoss);
    f.timer = guest::rd<float>(nm + layout::kNetQualityTimer);
    f.state = guest::rd<uint32_t>(nm + layout::kNetCutState);
    f.reason = guest::rd<uint32_t>(nm + layout::kNetCutReason);
    f.fsm = guest::rd<uint32_t>(nm + layout::kNetStartFsm);
    f.host = guest::rd<uint8_t>(nm + layout::kNetHostIndex);
    f.own = guest::rd<uint8_t>(nm + layout::kNetOwnIndex);
    return f;
}

std::string figures_text(const Figures& f) {
    if (!f.ok) return "NM not readable";
    char b[200];
    snprintf(b, sizeof b, "pending %llu, quality level %u (ping %d ms, loss %d/10000, timer %.1f s), host index %u, own index %u, leave state %d",
             static_cast<unsigned long long>(f.depth), f.level, f.ping, f.loss, static_cast<double>(f.timer), f.host, f.own,
             static_cast<int32_t>(f.state));
    return b;
}

std::string reason_text(uint32_t r) {
    char b[48];
    if (r < kReasonCount) snprintf(b, sizeof b, "%u %s", r, kReasons[r].name);
    else snprintf(b, sizeof b, "%u (unknown)", r);
    return b;
}

// Our judge: in a session of the channel the link-health reasons are held. Standing is the channel's and the game's session bits, read
// live on any thread (pkp_coop_standing.h).
// Joining (the game in the host's world, the channel not up yet or back again) is ours too, for kJoinHold: the joiner's 10-20 s world
// load raises reason 0's ping (#936) and cut it off mid-join, and a channel blip of a member in the world is the drop path's to take.
// Past kJoinHold with no channel the game's rule is the only exit left, so it applies again.
constexpr double kJoinHold = 60.0;
bool judges(link::Standing s) {
    if (s == link::Standing::Member || s == link::Standing::Authority) return true;
    const double since = st().joining_since.load();
    return s == link::Standing::Joining && since > 0 && qpc::seconds() - since < kJoinHold;
}

std::string members_text() {
    std::string out;
    for (const int n : link::members()) {
        if (!out.empty()) out += ' ';
        out += "n" + std::to_string(n);
    }
    return out.empty() ? "none" : out;
}

}  // namespace

int on_self_disconnect(::Ctx* c) {
    const uint32_t reason = static_cast<uint32_t>(c->x[1]);
    const bool known = reason < kReasonCount;
    const link::Standing standing = link::standing();
    const bool judge = judges(standing);
    const bool hold = judge && known && kReasons[reason].what == Rule::Hold;
    const Figures f = read_nm(c->x[0]);
    const uint64_t lr = c->x[30];
    const double now = qpc::seconds();
    State& s = st();
    bool say = false;
    uint32_t calls = 0, since = 0;
    double episode_s = 0;
    {
        std::lock_guard<std::mutex> g(s.lock);
        if (!known) ++s.unknown;
        else if (hold) ++s.held[reason];
        else if (judge) ++s.allowed[reason];
        if (known) {
            Episode& e = s.ep[reason];
            if (!e.on || now - e.last > kGap) {
                e = Episode{};
                e.on = true;
                e.first = e.logged = now;
                say = true;
            } else if (now - e.logged >= kRepeat) {
                e.logged = now;
                say = true;
            }
            e.last = now;
            ++e.calls;
            ++e.since_log;
            e.lr = lr;
            if (f.depth > e.depth_max) e.depth_max = f.depth;
            if (say) {
                calls = e.calls;
                since = e.since_log;
                episode_s = now - e.first;
                e.since_log = 0;
            }
        } else {
            say = true;
            calls = since = 1;
        }
    }
    if (hold) {
        if (say) {
            NXLOG_W(kTag,
                    "Co-op cut-off: the game would have cut this process off (reason %s: %s); held, the session stays and the channel's watchdog "
                    "decides who is cut (a member silent for %d s, or acknowledging nothing for %d s, is dropped; the drop path takes it from "
                    "there). %s: raised %u times in %.0f s (%u since the last line); %s; standing %s, node %u, authority n%d; caller 0x%llx",
                    reason_text(reason).c_str(), kReasons[reason].rule, coop_channel::kPeerTimeoutMs / 1000, kStallSeconds,
                    calls > 1 ? "still raised" : "first raise", calls, episode_s, since, figures_text(f).c_str(),
                    link::standing_name(standing), static_cast<unsigned>(link::self()), link::authority(), static_cast<unsigned long long>(lr));
        }
        return 1;
    }
    if (say) {
        NXLOG_W(kTag,
                "Co-op cut-off: the game's cut-off runs (reason %s%s%s): %s; %s; standing %s; caller 0x%llx",
                reason_text(reason).c_str(), known ? ": " : "", known ? kReasons[reason].rule : "",
                !judge ? "no session of the channel to judge it (alone or still joining)"
                       : known ? "it guards the game's own memory, a move or an identity, not a judgment of the link"
                               : "a reason this build does not know",
                figures_text(f).c_str(), link::standing_name(standing), static_cast<unsigned long long>(lr));
    }
    return 0;
}

void tick(::Ctx*, bool) {
    State& s = st();
    const double now = qpc::seconds();
    const bool joining = link::standing() == link::Standing::Joining;
    if (joining != (s.joining_since.load() > 0)) {
        s.joining_since = joining ? now : 0.0;
        NXLOG_I(kTag, "Co-op cut-off: standing %s: the link-health cuts are %s", joining ? "Joining" : link::standing_name(link::standing()),
                joining ? "held for up to 60 s (the join's load)" : judges(link::standing()) ? "held" : "the game's");
    }
    // an episode that was not raised again ended: one line each
    struct End {
        uint32_t reason;
        double secs;
        uint32_t calls;
        uint64_t depth_max;
        bool held;
    } ends[kReasonCount];
    size_t n_ends = 0;
    {
        std::lock_guard<std::mutex> g(s.lock);
        for (uint32_t r = 0; r < kReasonCount; ++r) {
            Episode& e = s.ep[r];
            if (!e.on || now - e.last <= kGap) continue;
            ends[n_ends++] = {r, e.last - e.first, e.calls, e.depth_max, kReasons[r].what == Rule::Hold};
            e = Episode{};
        }
    }
    for (size_t i = 0; i < n_ends; ++i)
        NXLOG_I(kTag, "Co-op cut-off: reason %s is no longer raised after %.0f s (%u raises, most pending %llu); %s", reason_text(ends[i].reason).c_str(),
                ends[i].secs, ends[i].calls, static_cast<unsigned long long>(ends[i].depth_max),
                ends[i].held ? "the session stayed" : "the game's cut-off ran when it was allowed");
    if (!judges(link::standing())) return;
    if (s.health == 0) s.health = now;
    if (now - s.health < kHealth) return;
    s.health = now;
    const Figures f = read_nm(guest::rd<uint64_t>(base() + layout::kNetManager));
    std::string held, allowed;
    {
        std::lock_guard<std::mutex> g(s.lock);
        for (uint32_t r = 0; r < kReasonCount; ++r) {
            char b[24];
            if (s.held[r]) {
                snprintf(b, sizeof b, " %u:%u", r, s.held[r]);
                held += b;
            }
            if (s.allowed[r]) {
                snprintf(b, sizeof b, " %u:%u", r, s.allowed[r]);
                allowed += b;
            }
        }
    }
    NXLOG_I(kTag, "Co-op cut-off: link health: %s; members %s; the game's cuts held this session (reason:raises):%s; allowed:%s",
            figures_text(f).c_str(), members_text().c_str(), held.empty() ? " none" : held.c_str(), allowed.empty() ? " none" : allowed.c_str());
}

void on_session_change(bool joined, bool authority) {
    State& s = st();
    std::lock_guard<std::mutex> g(s.lock);
    for (Episode& e : s.ep) e = Episode{};
    std::memset(s.held, 0, sizeof s.held);
    std::memset(s.allowed, 0, sizeof s.allowed);
    s.unknown = 0;
    s.health = 0;
    (void)joined;
    (void)authority;
}

void reset() { on_session_change(false, false); }

}  // namespace nxrt::games::pkp::coop::cutoff

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, what each node's build can do (pkp_coop_internal.h, caps). A new co-op path that needs the other side
// to know it (a member's world actions, pkp_coop_worldaction.cpp) is used only with a node that advertised its bit; with an older
// build (no Caps message: its channel drops the type with a line) both sides keep the path they had.
//
// Each process shares its own bits (wire::Type::Caps, a shared route: the authority keeps them and passes them on, so every node
// learns every node's) when it joins a session, and the authority shares its own again at each other node's join, so a joiner
// learns them. A send the channel did not take is tried again next frame. A node's bits are forgotten when it leaves.
// Lines (tag "Co-op caps:"): every send, every node's bits heard (and what they enable), a leaver's bits forgotten.
#include "core/pkp_coop_internal.h"

#include <array>
#include <cstdint>
#include <string>

#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::caps {

namespace {

constexpr const char* kTag = "pkp";
constexpr size_t kNodes = 256;

struct State {
    std::array<uint32_t, kNodes> bits{};
    std::array<bool, kNodes> heard{};
    bool due = false;   // this process's own bits are to be shared
};
State& st() {
    static State s;
    return s;
}

std::string names(uint32_t bits) {
    std::string s;
    if (bits & kWorldAction) s += " world-actions";
    if (bits & ~kWorldAction) s += " (and bits this build does not know)";
    return s.empty() ? " none" : s;
}

}  // namespace

uint32_t self_bits() { return kWorldAction; }

uint32_t of(int node) {
    if (node < 0 || static_cast<size_t>(node) >= kNodes) return 0;
    if (node == link::self()) return self_bits();
    return st().bits[static_cast<size_t>(node)];
}

uint32_t authority() { return link::in_session() ? of(link::authority()) : 0; }

void on_message(::Ctx*, int, uint8_t origin, wire::Reader& r) {
    const uint32_t bits = r.u32();
    if (!r.ok()) {
        NXLOG_W(kTag, "Co-op caps: a Caps message from node %u is too short: ignored", origin);
        return;
    }
    State& s = st();
    const bool first = !s.heard[origin];
    const uint32_t was = s.bits[origin];
    s.bits[origin] = bits;
    s.heard[origin] = true;
    if (first || was != bits)
        NXLOG_I(kTag, "Co-op caps: node %u%s advertises 0x%x:%s%s", origin, origin == link::authority() ? " (the authority)" : "", bits,
                names(bits).c_str(),
                origin == link::authority() && !link::is_authority()
                    ? (bits & kWorldAction ? "; this member's world actions go to it as intents"
                                           : "; this member's world actions run as the game's own")
                    : "");
}

void on_session_change(bool joined) {
    st() = State{};
    st().due = joined;
    if (joined) NXLOG_I(kTag, "Co-op caps: in a session; this build's bits 0x%x:%s, shared next", self_bits(), names(self_bits()).c_str());
}

void on_member(int node, bool joined) {
    State& s = st();
    if (node < 0 || static_cast<size_t>(node) >= kNodes) return;
    if (joined) {
        if (link::is_authority()) s.due = true;   // the joiner learns the authority's bits
        NXLOG_I(kTag, "Co-op caps: node %d joined; it has no bits until it shares them (an older build never does)%s", node,
                link::is_authority() ? "; this authority shares its own again" : "");
        return;
    }
    if (s.heard[static_cast<size_t>(node)])
        NXLOG_I(kTag, "Co-op caps: node %d left; its bits 0x%x forgotten", node, s.bits[static_cast<size_t>(node)]);
    s.bits[static_cast<size_t>(node)] = 0;
    s.heard[static_cast<size_t>(node)] = false;
}

void tick() {
    State& s = st();
    if (!s.due || !link::in_session()) return;
    if (!link::share(wire::Type::Caps, wire::Writer(link::self()).u32(self_bits()).take())) return;   // tried again next frame
    s.due = false;
    NXLOG_I(kTag, "Co-op caps: shared this build's bits 0x%x:%s as node %u%s", self_bits(), names(self_bits()).c_str(), link::self(),
            link::is_authority() ? " (the authority)" : "");
}

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::caps

// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's one answer to "what is this process in the group right now" (co-op robustness plan 1.4, slice R2).
// Defined in pkp_coop_link.cpp beside acting_authority(): the channel is link's, and every part asks here instead of keeping its own
// copy of "a member in the host's world" (nine private copies, census B-S01) or reading the launch role as "the authority" (role()
// stays for what the launcher asked: host a world or join one; C-22, B-S03, A-006).
//
// Two inputs, read live on any thread (the game's session bits GM+0x90 and the channel's own nodes; memberhold's hooks ask from the
// GmSetupSub thread, in a load, where no per-frame copy would be fresh):
//   - the channel: in its session (the authority known) and whether this process is the authority (link::in_session, is_authority);
//   - the game's visitor bit (layout::kSessionVisitor). The game sets online and its role bit together (the GM reset 0xb0d74 builds
//     GM+0x90 as online + visitor on a visitor, online + host on the host; ARRIVAL-RE.md step 2) and clears them together at the
//     teardown 0xbcbb0, so the visitor bit alone says "this game is in the host's world".
//
//   Authority   the channel's authority (exactly link::is_authority()).
//   Member      in the channel's session, not its authority, and the game is in the host's world.
//   Joining     the game is in the host's world, the channel is not in its session yet (or has left it): a member-to-be. Intents
//               made now wait here and go once Member (pkp_coop_intents.cpp).
//   Solo        anything else: no session, a host whose channel is not up yet (acting_authority() covers that host), or a member
//               whose game has left the host's world while its channel still lists it (the game's trip home).
//
// The launch role is not an input: a process is the authority or a member by the channel and the game, not by how it was started.
// pkp_coop_link.cpp logs every change once a frame (game thread): "Co-op standing: <old> -> <new> (visitor bit, channel, node,
// authority node)".
#pragma once
#include <cstdint>

namespace nxrt::games::pkp::coop::link {

enum class Standing : uint8_t { Solo, Joining, Member, Authority };

Standing standing();
const char* standing_name(Standing s);

// The game is in the host's world as a visitor (Joining or Member): the game's own visitor paths run here.
bool visiting();
// This process's game holds or shows the group's world: acting_authority() (the authority, or the launch host before its channel
// is up) or visiting().
bool in_group_world();

// The session's node range. A node is its virtual address's last byte minus 1 (nxrt/coop_channel.h), and the game's session
// network has 8 stations, so nodes are 0..7 (players are at most the game's 4 slots, census A-256). Every per-node array and bit set
// of the co-op parts is sized by it (census A-182, B-L30, B-R21: three private 8s and a 32). A node outside it is cut with a line.
constexpr int kNodes = 8;
// node is inside the range; false, with a refusal line naming where it was cut ("link.node_range", rate-limited), when it is not.
bool node_in_range(int node, const char* where);

}  // namespace nxrt::games::pkp::coop::link

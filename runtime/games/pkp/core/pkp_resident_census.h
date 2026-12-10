// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only creature actor census used by the resident cap feature.
#pragma once
#include <cstddef>
#include <cstdint>
namespace nxrt::games::pkp::resident_census {
// Game thread, memory reads only (no census state): the world positions (x, y, z) of the characters (the CharacterStatus records,
// layout::kCharaStatus) within radius of x, z horizontally and not parked off the map, up to max.
std::size_t positions(std::uint64_t main_base, float x, float z, float radius, float (*out)[3], std::size_t max);
// Any thread, memory reads only (no census state): the creature actors in the 64-slot pool now, 0 when the pool is not readable.
std::uint32_t live(std::uint64_t main_base);
void start(std::uint64_t main_base);
void tick();
void stop();
}

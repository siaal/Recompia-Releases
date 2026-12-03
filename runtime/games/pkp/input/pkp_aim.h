// SPDX-License-Identifier: GPL-3.0-or-later
// Camera aim (pkp_aim.cpp): ability and tool targets are aimed where the camera looks, not where the character faces. [pkp] camera_aim,
// on by default.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kAimFeature;

namespace aim {

// Native touch (input/pkp_touch.cpp): a finger held on the world aims instead of the camera. Every aim hook takes this ray (origin,
// direction; render/pkp_view_projection.h picture_ray) until clear_pointer, also the aim held for an action that starts meanwhile
// (logged: "camera aim: action N starts aimed by the pointer at cell x,y,z"). Any thread. Only where the hooks aim at all: camera_aim
// on and the follow camera active (outdoors).
void set_pointer(const float origin[3], const float dir[3]);
void clear_pointer();
// Any thread: the local player is loaded (indoors too, where no follow camera runs), not the title or a loading screen.
bool player_live();

}  // namespace aim

}  // namespace nxrt::games::pkp

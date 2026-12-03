// SPDX-License-Identifier: GPL-3.0-or-later
// os_app_message.h: a message from the runtime to the app that hosts it. On Android it goes to the activity's UI thread with
// SDL_SendAndroidMessage (thread-safe, does not wait; GameActivity.onUnhandledMessage hands it on, e.g. TouchOverlay.onRuntimeMessage).
// Desktop: nothing (no host app).
#pragma once

#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#endif

namespace nxrt::os::app {

inline void message(int command, int value) {
#if defined(__ANDROID__)
    SDL_SendAndroidMessage(static_cast<Uint32>(command), value);
#else
    (void)command;
    (void)value;
#endif
}

}  // namespace nxrt::os::app

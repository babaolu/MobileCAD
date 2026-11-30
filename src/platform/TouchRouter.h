#pragma once

// Per-gesture touch ownership between the ImGui menu and the 3D canvas (TouchRouter.cpp)

#include <android/input.h>

#include <cstdint>

namespace app
{
class CADApp;
}

namespace platform
{

// Routes one motion event: the gesture owner (UI or canvas) is decided on ACTION_DOWN and held
// until UP/CANCEL. Returns the value handleInput() should return.
int32_t routeMotionEvent(AInputEvent* event, app::CADApp* cadApp);

}  // namespace platform

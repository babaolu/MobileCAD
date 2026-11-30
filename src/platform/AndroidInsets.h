#pragma once

// System-bar + display-cutout insets read through JNI (AndroidInsets.cpp)

#include "app/CADApp.h"

struct android_app;

namespace platform
{

// Ask for a fresh insets query (window init/resize, config and content-rect changes)
void requestSafeInsets();
// Retries a pending query (call once per frame) and passes the result to cadApp
void updateSafeInsets(android_app* app, app::CADApp* cadApp);
// Last insets read successfully (valid == false until the first success)
const app::CADApp::SafeInsets& lastSafeInsets();

}  // namespace platform

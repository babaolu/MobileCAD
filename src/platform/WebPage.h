#pragma once

struct android_app;

namespace platform
{

// Opens an address in the phone's browser. False if no app can show it.
bool openWebPage(android_app* app, const char* url);

}  // namespace platform

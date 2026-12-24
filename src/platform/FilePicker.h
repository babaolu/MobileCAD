#pragma once

#include <string>

struct android_app;

// Android's document picker (com.mobilecad.MainActivity). The picker sends the app to the
// background, so the window, and even the activity or process, may be recreated before the result
// arrives.
namespace platform
{

struct PickedFile
{
    std::string path;         // app-private copy of the chosen file; delete it after use
    std::string displayName;  // the file's own name
    std::string error;        // non-empty: nothing was copied
};

void openFilePicker(android_app* app);

// Next result, if any. Render thread, once the session has been restored.
bool takePickedFile(PickedFile& out);

// Explicit exit: a file still being copied must not open in the next session
void discardPickedFiles();

}  // namespace platform

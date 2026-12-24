#pragma once

// Icons from assets/fonts/MaterialIcons-Regular.ttf, merged into the UI font. Without that file the
// buttons show their text label only.

#include "imgui.h"

namespace app::ui
{

enum class Icon : ImWchar
{
    None = 0,
    Parts = 0xE53B,  // layers
    Add = 0xE145,    // add
    Edit = 0xE429,   // tune
    View = 0xE8F4,   // visibility
    File = 0xE2C7,   // folder
    Undo = 0xE166,
    Redo = 0xE15A,
    Save = 0xE161
};

void setIconsAvailable(bool available);
bool iconsAvailable();
// Draws the icon centred on `center`; `size` is the height of its 24-unit grid in px
void drawIcon(ImDrawList* drawList, Icon icon, ImVec2 center, float size, ImU32 color);

}  // namespace app::ui

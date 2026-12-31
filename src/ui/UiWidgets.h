#pragma once

// Touch-friendly ImGui layout helpers shared by the CADApp panels and controls (UiWidgets.cpp)

#include <initializer_list>
#include <string>

#include "imgui.h"
#include "ui/UiIcons.h"

namespace app::ui
{

// SameLine() if an item of width nextW still fits on the current line, else a new line
void sameLineOrWrap(float nextW);
// Checkbox whose label wraps when wider than the window
bool wrapCheckbox(const char* label, bool* v);
// Combo at least as wide as its longest option; label on its own line if it doesn't fit
void nameLastCombo(const char* id);  // after a closed ImGui::BeginCombo
bool fittedCombo(const char* label, int* current, const char* const items[], int count);
// Full-width button whose label breaks onto more lines when needed
bool fillButton(const char* label);
// Button for the one main action (accent) or for Delete, Discard and Exit (danger)
bool accentButton(const char* label, ImVec2 size = ImVec2(0.0f, 0.0f));
bool dangerButton(const char* label, ImVec2 size = ImVec2(0.0f, 0.0f));
// Icon above a small caption (the caption alone without the icon font); `active` marks a tab
bool iconButton(const char* id, Icon icon, const char* label, ImVec2 size, bool enabled = true,
                bool active = false);
float buttonWidth(const char* label);
float checkboxWidth(const char* label);
// Scrolls the current window by dragging its content. Call before End() or EndChild().
void applyTouchDragScroll();
// Heading of a group of controls
void groupTitle(const char* title);
// Result of the last action: red if it reports a problem, else green
void statusText(const std::string& text);
void statusText(const std::string& text, bool problem);
// Equal-width choices of which one is active; returns true when `current` changed
bool segmentedTabs(const char* const labels[], int count, int* current, float height,
                   float endMargin);

// Buttons of equal width, `perRow` to a line, or one per line if a label would not fit
class ButtonRow
{
   public:
    explicit ButtonRow(std::initializer_list<const char*> labels, int perRow = 2);
    bool button(const char* label);

   private:
    int m_perRow;
    int m_index{0};
    float m_width;
};

// Width of a value box that can show any of `texts` without clipping
float valueBoxWidth(std::initializer_list<const char*> texts);

}  // namespace app::ui

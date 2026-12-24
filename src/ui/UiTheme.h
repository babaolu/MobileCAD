#pragma once

// Every colour of the user interface. applyUiScale() puts them into the ImGui style; panels use the
// names below and never literal colours. Colours of the 3D scene and of the overlays drawn on it
// (compass, caliper, blueprint) are not part of the theme.

#include "imgui.h"

namespace app::theme
{

constexpr ImVec4 rgb(unsigned int hex, float alpha = 1.0f)
{
    return ImVec4(static_cast<float>((hex >> 16) & 0xFF) / 255.0f,
                  static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
                  static_cast<float>(hex & 0xFF) / 255.0f, alpha);
}

inline constexpr ImVec4 kBackground = rgb(0x1B1D21);  // top and bottom bars
inline constexpr ImVec4 kSurface = rgb(0x24272D);     // sheet, popups, Help
inline constexpr ImVec4 kControl = rgb(0x32363E);     // buttons and fields
inline constexpr ImVec4 kPressed = rgb(0x3E434D);
inline constexpr ImVec4 kText = rgb(0xECEEF2);
inline constexpr ImVec4 kMutedText = rgb(0xA3A9B4);
inline constexpr ImVec4 kAccent = rgb(0x2563EB);  // main action, active tab, selected row only
inline constexpr ImVec4 kAccentText = rgb(0x7FB2FF);
inline constexpr ImVec4 kDanger = rgb(0xC0362C);  // Delete, Discard and Exit only
inline constexpr ImVec4 kErrorText = rgb(0xFF8A80);
inline constexpr ImVec4 kWarning = rgb(0xF2B84B);
inline constexpr ImVec4 kSuccess = rgb(0x6CCB8B);
inline constexpr ImVec4 kOnColor = rgb(0xFFFFFF);  // text on accent and danger
inline constexpr ImVec4 kClear = rgb(0x000000, 0.0f);

inline ImU32 u32(const ImVec4& c)
{
    return ImGui::ColorConvertFloat4ToU32(c);
}

inline void applyColors(ImGuiStyle& style)
{
    auto set = [&style](ImGuiCol idx, const ImVec4& c) { style.Colors[idx] = c; };
    set(ImGuiCol_Text, kText);
    set(ImGuiCol_TextDisabled, kMutedText);
    set(ImGuiCol_WindowBg, kSurface);
    set(ImGuiCol_ChildBg, kClear);
    set(ImGuiCol_PopupBg, kSurface);
    set(ImGuiCol_Border, kPressed);
    set(ImGuiCol_FrameBg, kControl);
    set(ImGuiCol_FrameBgHovered, kControl);
    set(ImGuiCol_FrameBgActive, kPressed);
    set(ImGuiCol_TitleBg, kSurface);
    set(ImGuiCol_TitleBgActive, kSurface);
    set(ImGuiCol_TitleBgCollapsed, kSurface);
    set(ImGuiCol_ScrollbarBg, kClear);
    set(ImGuiCol_ScrollbarGrab, kPressed);
    set(ImGuiCol_ScrollbarGrabHovered, kPressed);
    set(ImGuiCol_ScrollbarGrabActive, kMutedText);
    set(ImGuiCol_CheckMark, kAccentText);
    set(ImGuiCol_SliderGrab, kMutedText);
    set(ImGuiCol_SliderGrabActive, kText);
    set(ImGuiCol_Button, kControl);
    set(ImGuiCol_ButtonHovered, kControl);  // a finger never hovers
    set(ImGuiCol_ButtonActive, kPressed);
    set(ImGuiCol_Header, kPressed);  // selected entry of a list
    set(ImGuiCol_HeaderHovered, kControl);
    set(ImGuiCol_HeaderActive, kPressed);
    set(ImGuiCol_Separator, kControl);
    set(ImGuiCol_SeparatorHovered, kPressed);
    set(ImGuiCol_SeparatorActive, kPressed);
    set(ImGuiCol_ResizeGrip, kClear);
    set(ImGuiCol_ResizeGripHovered, kPressed);
    set(ImGuiCol_ResizeGripActive, kPressed);
    set(ImGuiCol_TextSelectedBg, kAccent);
    set(ImGuiCol_NavCursor, kClear);  // no keyboard focus ring on a touch screen
    set(ImGuiCol_ModalWindowDimBg, rgb(0x000000, 0.55f));
}

// Colours of the next buttons; each push needs one popButtonColors()
inline void pushButtonColors(const ImVec4& fill, const ImVec4& text)
{
    ImGui::PushStyleColor(ImGuiCol_Button, fill);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, fill);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kPressed);
    ImGui::PushStyleColor(ImGuiCol_Text, text);
}
inline void pushAccentButton()
{
    pushButtonColors(kAccent, kOnColor);
}
inline void pushDangerButton()
{
    pushButtonColors(kDanger, kOnColor);
}
inline void popButtonColors()
{
    ImGui::PopStyleColor(4);
}

}  // namespace app::theme

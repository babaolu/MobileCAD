#include "ui/UiWidgets.h"

#include <algorithm>
#include <string>

#include "imgui_internal.h"
#include "ui/UiIcons.h"
#include "ui/UiTheme.h"

namespace app::ui
{

// SameLine() if an item of width `nextW` still fits on the current line, else start a new line
void sameLineOrWrap(float nextW)
{
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < nextW)
        ImGui::NewLine();
}

// CollapsingHeader whose title wraps inside the header when it is wider than the window (a long
// title at a large UI size would otherwise widen the window content). Same ID as
// ImGui::CollapsingHeader(label), so the open state is shared.
bool sectionHeader(const char* label, ImGuiTreeNodeFlags flags)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float textX = ImGui::GetFontSize() + st.FramePadding.x * 3.0f;  // arrow + spacing
    const float avail = ImGui::GetContentRegionAvail().x;
    if (textX + ImGui::CalcTextSize(label, nullptr, true).x + st.FramePadding.x <= avail)
        return ImGui::CollapsingHeader(label, flags);

    const ImGuiID id = ImGui::GetID(label);
    const bool open =
        ImGui::TreeNodeBehavior(id, flags | ImGuiTreeNodeFlags_CollapsingHeader, "##");
    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    const float wrapW = std::max(1.0f, (rmax.x - rmin.x) - textX - st.FramePadding.x);
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, labelEnd, false, wrapW);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                                        ImVec2(rmin.x + textX, (rmin.y + rmax.y - ts.y) * 0.5f),
                                        ImGui::GetColorU32(ImGuiCol_Text), label, labelEnd, wrapW);
    return open;
}

// Checkbox whose label wraps when it is wider than the window; tapping the text still toggles it
bool wrapCheckbox(const char* label, bool* v)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float boxW = ImGui::GetFrameHeight() + st.ItemInnerSpacing.x;
    if (boxW + ImGui::CalcTextSize(label, nullptr, true).x <= ImGui::GetContentRegionAvail().x)
        return ImGui::Checkbox(label, v);

    ImGui::PushID(label);
    bool changed = ImGui::Checkbox("##box", v);
    ImGui::PopID();
    ImGui::SameLine(0.0f, st.ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    ImGui::PopTextWrapPos();
    if (ImGui::IsItemClicked())
    {
        *v = !*v;
        changed = true;
    }
    return changed;
}

// Combo wide enough for its longest option; the label goes on its own line when it doesn't fit
// beside the combo
bool fittedCombo(const char* label, int* current, const char* const items[], int count)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    float itemsW = 0.0f;
    for (int i = 0; i < count; ++i)
        itemsW = std::max(itemsW, ImGui::CalcTextSize(items[i]).x);
    const float comboW = itemsW + st.FramePadding.x * 2.0f + ImGui::GetFrameHeight();
    const float labelW = ImGui::CalcTextSize(label, nullptr, true).x;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (std::max(comboW, avail * 0.6f) + st.ItemInnerSpacing.x + labelW <= avail)
    {
        ImGui::SetNextItemWidth(avail - st.ItemInnerSpacing.x - labelW);
        return ImGui::Combo(label, current, items, count);
    }
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(label);
    bool changed = ImGui::Combo("##combo", current, items, count);
    ImGui::PopID();
    return changed;
}

// Full-width button whose label breaks onto more lines when it is wider than the button. The
// "###" suffix keeps the widget ID equal to the original label.
bool fillButton(const char* label)
{
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    const float maxW = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x * 2.0f;
    if (ImGui::CalcTextSize(label, labelEnd).x <= maxW)
        return ImGui::Button(label, ImVec2(-1.0f, 0.0f));

    std::string wrapped;
    std::string line;
    const std::string text(label, labelEnd);
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t next = text.find(' ', pos);
        std::string word =
            text.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && ImGui::CalcTextSize(candidate.c_str()).x > maxW)
        {
            wrapped += line + "\n";
            line = word;
        }
        else
        {
            line = candidate;
        }
        pos = next == std::string::npos ? text.size() : next + 1;
    }
    wrapped += line;
    wrapped += "###";
    wrapped += label;
    return ImGui::Button(wrapped.c_str(), ImVec2(-1.0f, 0.0f));
}

bool accentButton(const char* label, ImVec2 size)
{
    theme::pushAccentButton();
    const bool pressed = ImGui::Button(label, size);
    theme::popButtonColors();
    return pressed;
}

bool dangerButton(const char* label, ImVec2 size)
{
    theme::pushDangerButton();
    const bool pressed = ImGui::Button(label, size);
    theme::popButtonColors();
    return pressed;
}

static bool g_iconsAvailable = false;

void setIconsAvailable(bool available)
{
    g_iconsAvailable = available;
}

bool iconsAvailable()
{
    return g_iconsAvailable;
}

void drawIcon(ImDrawList* drawList, Icon icon, ImVec2 center, float size, ImU32 color)
{
    if (!g_iconsAvailable || icon == Icon::None)
        return;
    ImFont* font = ImGui::GetFont();
    const ImWchar c = static_cast<ImWchar>(icon);
    // Centre the drawn shape itself: the icon font's baseline differs from the text font's
    const ImFontGlyph* g = font->GetFontBaked(size)->FindGlyph(c);
    if (!g)
        return;
    const ImVec2 pos(center.x - (g->X0 + g->X1) * 0.5f, center.y - (g->Y0 + g->Y1) * 0.5f);
    font->RenderChar(drawList, size, pos, color, c);
}

bool iconButton(const char* id, Icon icon, const char* label, ImVec2 size, bool enabled,
                bool active)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::InvisibleButton(id, size);
    const bool held = ImGui::IsItemActive();
    ImGui::EndDisabled();

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float unit = ImGui::GetFontSize() / 15.0f;  // 1 dp: the text size is 15 dp
    const ImVec2 mid(p.x + size.x * 0.5f, p.y + size.y * 0.5f);
    ImVec4 textColor = active ? theme::kText : theme::kMutedText;
    if (!enabled)
        textColor.w = 0.4f;
    if (held)
        draw->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), theme::u32(theme::kPressed),
                            8.0f * unit);

    float captionSize = ImGui::GetFontSize();
    float captionY = mid.y - captionSize * 0.5f;
    if (iconsAvailable() && icon != Icon::None)
    {
        const float iconY = mid.y - 8.0f * unit;
        const ImVec2 half(std::min(size.x * 0.5f - 2.0f * unit, 28.0f * unit), 14.0f * unit);
        if (active)
            draw->AddRectFilled(ImVec2(mid.x - half.x, iconY - half.y),
                                ImVec2(mid.x + half.x, iconY + half.y), theme::u32(theme::kAccent),
                                half.y);
        ImVec4 iconColor = active ? theme::kOnColor : theme::kText;
        if (!enabled)
            iconColor.w = 0.4f;
        drawIcon(draw, icon, ImVec2(mid.x, iconY), 24.0f * unit, theme::u32(iconColor));
        captionSize = 11.5f * unit;
        captionY = mid.y + 9.0f * unit;
    }
    else if (active)
    {
        draw->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), theme::u32(theme::kAccent),
                            8.0f * unit);
        textColor = theme::kOnColor;
    }
    ImFont* font = ImGui::GetFont();
    const float w = font->CalcTextSizeA(captionSize, FLT_MAX, 0.0f, label).x;
    draw->AddText(font, captionSize, ImVec2(mid.x - w * 0.5f, captionY), theme::u32(textColor),
                  label);
    return pressed;
}

float buttonWidth(const char* label)
{
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

float checkboxWidth(const char* label)
{
    return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
           ImGui::CalcTextSize(label, nullptr, true).x;
}

// Width of a value box that can show any of `texts` without clipping
float valueBoxWidth(std::initializer_list<const char*> texts)
{
    float w = 0.0f;
    for (const char* t : texts)
        w = std::max(w, ImGui::CalcTextSize(t).x);
    return w + ImGui::GetStyle().FramePadding.x * 2.0f;
}

}  // namespace app::ui

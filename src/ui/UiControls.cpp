#include <android/asset_manager.h>
#include <android/input.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_vulkan.h"
#include "imgui_internal.h"
#include "io/MeshImporter.h"
#include "io/SceneSerializer.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"
#include "utils/math/Mat4.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

// Lengths (kSizeFormat): 3 decimals below 1 m, 2 above
static std::string formatValue(const char* format, float value)
{
    char buf[64];
    if (format == kSizeFormat)
        format = std::abs(value) < 0.9995f && value != 0.0f ? "%.3f" : "%.2f";
    snprintf(buf, sizeof(buf), format, static_cast<double>(value));
    return buf;
}

// Next value for a length: steps of about a tenth below 0.5 m, so that small parts can be stepped
static float stepLength(float value, float step, bool up)
{
    const float size = std::abs(value) + (up == (value >= 0.0f) ? 1e-5f : -1e-5f);
    const float fine = size < 0.05f ? 0.001f : size < 0.5f ? 0.01f : step;
    const float s = std::min(step, fine);
    return std::round((value + (up ? s : -s)) / s) * s;
}

void CADApp::openNumpad(const char* title, float initialValue, float minVal, float maxVal,
                        float defaultVal, const char* format, std::function<void(float)> apply)
{
    m_numpad.title = title ? title : "Value";
    m_numpad.minVal = minVal;
    m_numpad.maxVal = maxVal;
    m_numpad.defaultVal = defaultVal;
    m_numpad.apply = std::move(apply);

    m_numpad.inputBuffer = formatValue(format, initialValue);
    m_numpadNeedOpen = true;
}

CADApp::FloatTarget CADApp::paramTarget(size_t objIndex, float PrimitiveParams::*field)
{
    return [this, objIndex, field]() -> float*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].params.*field) : nullptr; };
}

CADApp::IntTarget CADApp::paramTarget(size_t objIndex, int PrimitiveParams::*field)
{
    return [this, objIndex, field]() -> int*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].params.*field) : nullptr; };
}

CADApp::Vec3Target CADApp::objectTarget(size_t objIndex, utils::math::Vec3f SceneObject::*field)
{
    return [this, objIndex, field]() -> utils::math::Vec3f*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].*field) : nullptr; };
}

// One [-] or [+] button: a tap steps when the finger lifts, a still hold repeats. Nothing happens
// on touch-down, so a swipe that starts here only scrolls (applyTouchDragScroll releases the
// button). The undo state is saved once per press, before its first step.
bool CADApp::stepButton(const char* id, float width)
{
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    const bool step =
        ImGui::ButtonEx(id, ImVec2(width, 0.0f), ImGuiButtonFlags_PressedOnClickRelease);
    ImGui::PopItemFlag();
    if (ImGui::IsItemActivated())
        m_stepUndoPending = true;
    if (step && m_stepUndoPending)
    {
        pushUndoState();
        m_stepUndoPending = false;
    }
    return step;
}

// [label]  [-][value][+], right-aligned; moves to its own line when label + control don't fit.
// widestText is the longest string the value can show (sizes the value box).
CADApp::StepperAction CADApp::drawStepperRow(const char* label, const char* valueText,
                                             const char* widestText)
{
    StepperAction action = StepperAction::None;
    ImGui::PushID(label);

    const float btnW = touchTarget();
    const float valW = valueBoxWidth({valueText, widestText});
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float controlW = btnW * 2.0f + valW + spacing * 2.0f;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);

    const float rightEdge = ImGui::GetWindowContentRegionMax().x;
    const float targetX = std::max(ImGui::GetCursorStartPos().x, rightEdge - controlW);
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() <= targetX)
    {
        ImGui::SetCursorPosX(targetX);
    }
    else
    {
        ImGui::NewLine();  // label too wide: control on the next line, right-aligned
        ImGui::SetCursorPosX(targetX);
    }

    // [-] hold-repeat stepper
    const std::string id = std::string("##") + label;  // also names the buttons for test scripts
    if (stepButton(("-" + id).c_str(), btnW))
    {
        action = StepperAction::Decrement;
    }

    ImGui::SameLine();

    // [ value ] Direct-type button
    if (ImGui::Button((valueText + id).c_str(), ImVec2(valW, 0.0f)))
    {
        action = StepperAction::OpenKeypad;
    }

    ImGui::SameLine();

    // [+] hold-repeat stepper
    if (stepButton(("+" + id).c_str(), btnW))
    {
        action = StepperAction::Increment;
    }

    ImGui::PopID();
    return action;
}

bool CADApp::drawNumericControl(const char* label, float* value, float step, float minVal,
                                float maxVal, const char* format, std::function<void()> onChanged)
{
    return drawNumericControl(label, FloatTarget([value]() { return value; }), step, minVal, maxVal,
                              format, std::move(onChanged));
}

bool CADApp::drawNumericControl(const char* label, FloatTarget target, float step, float minVal,
                                float maxVal, const char* format, std::function<void()> onChanged)
{
    float* value = target ? target() : nullptr;
    if (!value)
        return false;

    const std::string valText = formatValue(format, *value);
    const std::string minText = formatValue(format, minVal);
    const std::string maxText = formatValue(format, maxVal);
    const std::string& widest = minText.size() > maxText.size() ? minText : maxText;
    const bool length = format == kSizeFormat;

    bool changed = false;
    switch (drawStepperRow(label, valText.c_str(), widest.c_str()))
    {
    case StepperAction::Decrement:
        *value = std::max(length ? stepLength(*value, step, false) : *value - step, minVal);
        changed = true;
        break;
    case StepperAction::Increment:
        *value = std::min(length ? stepLength(*value, step, true) : *value + step, maxVal);
        changed = true;
        break;
    case StepperAction::OpenKeypad:
        openNumpad(label, *value, minVal, maxVal, *value, format,
                   [target, onChanged](float v)
                   {
                       if (float* p = target())
                       {
                           *p = v;
                           if (onChanged)
                               onChanged();
                       }
                   });
        break;
    case StepperAction::None:
        break;
    }

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

bool CADApp::drawIntControl(const char* label, int* value, int step, int minVal, int maxVal,
                            std::function<void()> onChanged)
{
    return drawIntControl(label, IntTarget([value]() { return value; }), step, minVal, maxVal,
                          std::move(onChanged));
}

bool CADApp::drawIntControl(const char* label, IntTarget target, int step, int minVal, int maxVal,
                            std::function<void()> onChanged)
{
    int* value = target ? target() : nullptr;
    if (!value)
        return false;

    char valBuf[32];
    char minBuf[32];
    char maxBuf[32];
    snprintf(valBuf, sizeof(valBuf), "%d", *value);
    snprintf(minBuf, sizeof(minBuf), "%d", minVal);
    snprintf(maxBuf, sizeof(maxBuf), "%d", maxVal);
    const char* widest = std::strlen(minBuf) > std::strlen(maxBuf) ? minBuf : maxBuf;

    bool changed = false;
    switch (drawStepperRow(label, valBuf, widest))
    {
    case StepperAction::Decrement:
        *value = std::max(*value - step, minVal);
        changed = true;
        break;
    case StepperAction::Increment:
        *value = std::min(*value + step, maxVal);
        changed = true;
        break;
    case StepperAction::OpenKeypad:
        openNumpad(label, static_cast<float>(*value), static_cast<float>(minVal),
                   static_cast<float>(maxVal), static_cast<float>(*value), "%.0f",
                   [target, onChanged](float v)
                   {
                       if (int* p = target())
                       {
                           *p = static_cast<int>(std::lround(v));
                           if (onChanged)
                               onChanged();
                       }
                   });
        break;
    case StepperAction::None:
        break;
    }

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

bool CADApp::drawVec3Control(const char* label, Vec3Target target, float step, float minVal,
                             float maxVal, float resetVal, std::function<void()> onChanged,
                             bool lengths)
{
    utils::math::Vec3f* vec = target ? target() : nullptr;
    if (!vec)
        return false;

    bool changed = false;
    ImGui::PushID(label);

    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", label);
    ImGui::SameLine();
    if (ImGui::Button("Reset", ImVec2(0.0f, touchTarget())))
    {
        pushUndoState();
        vec->x = resetVal;
        vec->y = resetVal;
        vec->z = resetVal;
        changed = true;
    }

    struct AxisInfo
    {
        const char* name;
        float utils::math::Vec3f::*field;
        ImVec4 col;
    };
    const AxisInfo axes[3] = {
        {"X", &utils::math::Vec3f::x, theme::kErrorText},
        {"Y", &utils::math::Vec3f::y, theme::kSuccess},
        {"Z", &utils::math::Vec3f::z, theme::kAccentText},
    };
    const char* fmt = lengths ? kSizeFormat : (maxVal > 100.0f) ? "%.0f" : "%.2f";

    // Value box wide enough for any value in range (and the current ones)
    const std::string minText = formatValue(fmt, minVal);
    const std::string maxText = formatValue(fmt, maxVal);
    std::string current[3];
    for (int i = 0; i < 3; ++i)
        current[i] = formatValue(fmt, (*vec).*axes[i].field);
    const float btnW = touchTarget();
    const float gap = dp(2.0f);
    const float valW = valueBoxWidth({minText.c_str(), maxText.c_str(), current[0].c_str(),
                                      current[1].c_str(), current[2].c_str()});
    const float letterW = ImGui::CalcTextSize("X").x;
    const float groupW = letterW + btnW * 2.0f + valW + gap * 3.0f;
    const float cellPad = ImGui::GetStyle().CellPadding.x * 2.0f;
    const bool oneRow = groupW * 3.0f + cellPad * 3.0f <= ImGui::GetContentRegionAvail().x;

    // [letter][-][value][+] for one axis
    auto drawAxis = [&](int i)
    {
        float& axisVal = (*vec).*axes[i].field;
        const std::string id = std::string("##") + label + " " + axes[i].name;
        ImGui::PushID(axes[i].name);

        // Colored axis letter
        ImGui::PushStyleColor(ImGuiCol_Text, axes[i].col);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(axes[i].name);
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, gap);

        // [-] button
        if (stepButton(("-" + id).c_str(), btnW))
        {
            axisVal = lengths ? stepLength(axisVal, step, false) : axisVal - step;
            if (axisVal < minVal)
                axisVal = minVal;
            changed = true;
        }

        ImGui::SameLine(0.0f, gap);

        // [ val ] direct-type button (fills a stretched table cell)
        float boxW = std::max(valW, ImGui::GetContentRegionAvail().x - btnW - gap);
        if (ImGui::Button((formatValue(fmt, axisVal) + id).c_str(), ImVec2(boxW, 0.0f)))
        {
            std::string fullTitle = std::string(label) + " " + axes[i].name;
            openNumpad(fullTitle.c_str(), axisVal, minVal, maxVal, resetVal, fmt,
                       [target, field = axes[i].field, onChanged](float v)
                       {
                           if (utils::math::Vec3f* p = target())
                           {
                               (*p).*field = v;
                               if (onChanged)
                                   onChanged();
                           }
                       });
        }

        ImGui::SameLine(0.0f, gap);

        // [+] button
        if (stepButton(("+" + id).c_str(), btnW))
        {
            axisVal = lengths ? stepLength(axisVal, step, true) : axisVal + step;
            if (axisVal > maxVal)
                axisVal = maxVal;
            changed = true;
        }

        ImGui::PopID();
    };

    if (oneRow && ImGui::BeginTable("##vec3tbl", 3, ImGuiTableFlags_SizingStretchSame))
    {
        for (int i = 0; i < 3; ++i)
        {
            ImGui::TableNextColumn();
            drawAxis(i);
        }
        ImGui::EndTable();
    }
    else if (!oneRow)
    {
        // Too narrow for three groups: one axis per row
        for (int i = 0; i < 3; ++i)
            drawAxis(i);
    }

    ImGui::PopID();

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

}  // namespace app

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
#include "ui/UiWidgets.h"
#include "utils/math/Mat4.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

void CADApp::openNumpad(const char* title, float initialValue, float minVal, float maxVal,
                        float defaultVal, const char* format, std::function<void(float)> apply)
{
    m_numpad.title = title ? title : "Value";
    m_numpad.minVal = minVal;
    m_numpad.maxVal = maxVal;
    m_numpad.defaultVal = defaultVal;
    m_numpad.apply = std::move(apply);

    char buf[64];
    snprintf(buf, sizeof(buf), format, initialValue);
    m_numpad.inputBuffer = buf;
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
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("-##dec", ImVec2(btnW, 0.0f)))
    {
        action = StepperAction::Decrement;
    }
    if (ImGui::IsItemActivated())
    {
        pushUndoState();
    }
    ImGui::PopItemFlag();

    ImGui::SameLine();

    // [ value ] Direct-type button
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.35f, 0.50f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.16f, 0.22f, 1.0f));
    if (ImGui::Button(valueText, ImVec2(valW, 0.0f)))
    {
        action = StepperAction::OpenKeypad;
    }
    ImGui::PopStyleColor(3);

    ImGui::SameLine();

    // [+] hold-repeat stepper
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("+##inc", ImVec2(btnW, 0.0f)))
    {
        action = StepperAction::Increment;
    }
    if (ImGui::IsItemActivated())
    {
        pushUndoState();
    }
    ImGui::PopItemFlag();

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

    char valBuf[32];
    char minBuf[32];
    char maxBuf[32];
    snprintf(valBuf, sizeof(valBuf), format, *value);
    snprintf(minBuf, sizeof(minBuf), format, minVal);
    snprintf(maxBuf, sizeof(maxBuf), format, maxVal);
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
                             float maxVal, float resetVal, std::function<void()> onChanged)
{
    utils::math::Vec3f* vec = target ? target() : nullptr;
    if (!vec)
        return false;

    bool changed = false;
    ImGui::PushID(label);

    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", label);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset"))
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
        {"X", &utils::math::Vec3f::x, ImVec4(1.0f, 0.40f, 0.40f, 1.0f)},
        {"Y", &utils::math::Vec3f::y, ImVec4(0.40f, 1.0f, 0.40f, 1.0f)},
        {"Z", &utils::math::Vec3f::z, ImVec4(0.40f, 0.65f, 1.0f, 1.0f)},
    };
    const char* fmt = (maxVal > 100.0f) ? "%.0f" : "%.2f";

    // Value box wide enough for any value in range (and the current ones)
    char minBuf[32];
    char maxBuf[32];
    char curBuf[3][32];
    snprintf(minBuf, sizeof(minBuf), fmt, minVal);
    snprintf(maxBuf, sizeof(maxBuf), fmt, maxVal);
    for (int i = 0; i < 3; ++i)
        snprintf(curBuf[i], sizeof(curBuf[i]), fmt, (*vec).*axes[i].field);
    const float btnW = touchTarget();
    const float gap = dp(2.0f);
    const float valW = valueBoxWidth({minBuf, maxBuf, curBuf[0], curBuf[1], curBuf[2]});
    const float letterW = ImGui::CalcTextSize("X").x;
    const float groupW = letterW + btnW * 2.0f + valW + gap * 3.0f;
    const float cellPad = ImGui::GetStyle().CellPadding.x * 2.0f;
    const bool oneRow = groupW * 3.0f + cellPad * 3.0f <= ImGui::GetContentRegionAvail().x;

    // [letter][-][value][+] for one axis
    auto drawAxis = [&](int i)
    {
        float& axisVal = (*vec).*axes[i].field;
        ImGui::PushID(axes[i].name);

        // Colored axis letter
        ImGui::PushStyleColor(ImGuiCol_Text, axes[i].col);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(axes[i].name);
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, gap);

        // [-] button
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        if (ImGui::Button("-##dec", ImVec2(btnW, 0.0f)))
        {
            axisVal -= step;
            if (axisVal < minVal)
                axisVal = minVal;
            changed = true;
        }
        if (ImGui::IsItemActivated())
        {
            pushUndoState();
        }
        ImGui::PopItemFlag();

        ImGui::SameLine(0.0f, gap);

        // [ val ] direct-type button (fills a stretched table cell)
        char valBuf[32];
        snprintf(valBuf, sizeof(valBuf), fmt, axisVal);
        float boxW = std::max(valW, ImGui::GetContentRegionAvail().x - btnW - gap);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.30f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.35f, 0.50f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.16f, 0.22f, 1.0f));
        if (ImGui::Button(valBuf, ImVec2(boxW, 0.0f)))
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
        ImGui::PopStyleColor(3);

        ImGui::SameLine(0.0f, gap);

        // [+] button
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        if (ImGui::Button("+##inc", ImVec2(btnW, 0.0f)))
        {
            axisVal += step;
            if (axisVal > maxVal)
                axisVal = maxVal;
            changed = true;
        }
        if (ImGui::IsItemActivated())
        {
            pushUndoState();
        }
        ImGui::PopItemFlag();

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

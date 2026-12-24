// Modes that take over taps on the 3D view, and the bar shown while one is on

#include <cstdio>
#include <string>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

static const char* modeName(ToolMode mode)
{
    switch (mode)
    {
    case ToolMode::Sketch:
        return "Sketch";
    case ToolMode::WallChain:
        return "Wall chain";
    case ToolMode::Measure:
        return "Measure";
    case ToolMode::PickFace:
        return "Choose a face";
    case ToolMode::Select:
        break;
    }
    return "Select";
}

void CADApp::setMode(ToolMode mode)
{
    if (mode == m_mode)
        return;
    if (m_mode == ToolMode::WallChain)
        clearWallChain();  // the next chain starts at a new point
    m_mode = mode;
    if (mode != ToolMode::Select)
        m_sheet = SheetState::Closed;
    LOGI("mode: %s", modeName(mode));
}

void CADApp::modeButton(ToolMode mode, const char* start, const char* stop)
{
    const bool on = m_mode == mode;
    if (fillButton(on ? stop : start))
        setMode(on ? ToolMode::Select : mode);
}

void CADApp::openSketchSection(SketchSection section)
{
    m_showSketchSection = section;
    m_addPage = AddPage::Sketch;
    openTab(UiTab::Add);
}

// Above the bottom bar, or above the sheet when a tab is open during the mode. In that case, only
// the name, the live value and Done are shown.
void CADApp::renderModeBar(const ShellLayout& l)
{
    m_modeBarH = 0.0f;
    const float bottom = l.bottomBarTop - m_sheetH;
    if (m_mode == ToolMode::Select || bottom - l.topBarBottom < dp(140.0f))
        return;
    const bool compact = m_sheet != SheetState::Closed;

    std::string hint;
    char live[64] = "";
    switch (m_mode)
    {
    case ToolMode::Sketch:
        if (m_sketchTool == SketchTool::Freehand)
            hint = "Draw on the ground with a finger or the S Pen.";
        else if (m_sketchTool == SketchTool::Polyline || m_sketchTool == SketchTool::SmoothCurve)
            hint = "Tap the ground to add points.";
        else
            hint = "Tap the ground to place the shape.";
        snprintf(live, sizeof(live), "Points: %zu", m_sketchPoints.size());
        break;
    case ToolMode::WallChain:
        hint = m_wallChainPoints.empty() ? "Tap the ground where the first wall starts."
                                         : "Tap where the next wall ends.";
        snprintf(live, sizeof(live), "Points: %zu", m_wallChainPoints.size());
        break;
    case ToolMode::Measure:
        hint = m_measurePointCount == 0   ? "Tap the first point."
               : m_measurePointCount == 1 ? "Tap the second point."
                                          : "Tap again to start a new measurement.";
        if (m_measurePointCount >= 2)
            snprintf(live, sizeof(live), "Distance: %.3f", (m_measurePtB - m_measurePtA).length());
        break;
    case ToolMode::PickFace:
        hint = "Tap a face of a part.";
        if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
        {
            const int face = m_objects[static_cast<size_t>(m_selectedIndex)].selectedSurfaceId;
            if (face >= 0)
                snprintf(live, sizeof(live), "Face %d", face);
        }
        break;
    case ToolMode::Select:
        break;
    }

    const float width = l.max.x - l.min.x;
    ImGui::SetNextWindowPos(ImVec2(l.min.x, bottom), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(dp(16.0f), dp(8.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    if (ImGui::Begin("##ModeBar", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_AlwaysAutoResize))
    {
        const float doneW = std::max(buttonWidth("Done"), dp(72.0f));
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(modeName(m_mode));
        if (live[0] != '\0')
        {
            ImGui::SameLine(0.0f, dp(12.0f));
            ImGui::TextColored(theme::kAccentText, "%s", live);
        }
        ImGui::SameLine(right - doneW);
        const bool done = accentButton("Done", ImVec2(doneW, touchTarget()));
        if (!compact)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::kMutedText);
            ImGui::TextWrapped("%s", hint.c_str());
            ImGui::PopStyleColor();
            renderModeActions();
        }
        if (done)
            setMode(ToolMode::Select);
        m_modeBarH = ImGui::GetWindowSize().y;
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void CADApp::renderModeActions()
{
    if (m_mode == ToolMode::Sketch)
    {
        ButtonRow row({"Undo point", "Clear", "Extrude...", "Revolve..."}, 4);
        ImGui::BeginDisabled(m_sketchPoints.empty());
        if (row.button("Undo point"))
            undoSketchPoint();
        if (row.button("Clear"))
            clearSketch();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(m_sketchPoints.size() < 3);
        if (row.button("Extrude..."))
            openSketchSection(SketchSection::Extrude);
        if (row.button("Revolve..."))
            openSketchSection(SketchSection::Revolve);
        ImGui::EndDisabled();
    }
    else if (m_mode == ToolMode::WallChain)
    {
        ButtonRow row({"Close loop", "Clear"});
        ImGui::BeginDisabled(m_wallChainPoints.size() < 3);
        if (row.button("Close loop"))
            closeWallLoop();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(m_wallChainPoints.empty());
        if (row.button("Clear"))
            clearWallChain();
        ImGui::EndDisabled();
    }
    else if (m_mode == ToolMode::Measure)
    {
        ButtonRow row({"Clear"}, 1);
        ImGui::BeginDisabled(m_measurePointCount == 0);
        if (row.button("Clear"))
            clearMeasurement();
        ImGui::EndDisabled();
    }
    else if (m_mode == ToolMode::PickFace)
    {
        ButtonRow row({"Material..."}, 1);
        if (row.button("Material..."))
        {
            m_editPage = EditPage::Material;
            openTab(UiTab::Edit);
        }
    }
}

}  // namespace app

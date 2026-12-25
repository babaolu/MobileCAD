// View tab: camera, measuring, what is drawn, UI size and statistics

#include <algorithm>
#include <cmath>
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

void CADApp::renderViewTab()
{
    ButtonRow camera({"Right view", "Reset view"});
    if (camera.button("Right view"))
        requestView(ViewDirection::Right);
    if (camera.button("Reset view"))
        requestView(ViewDirection::Iso);

    groupTitle("Measure");
    renderMeasureControls();

    groupTitle("Show");
    // Keep checkboxes on one row only while they fit
    wrapCheckbox("Grid", &m_showGrid);
    sameLineOrWrap(checkboxWidth("Solid"));
    wrapCheckbox("Solid", &m_showSolid);
    sameLineOrWrap(checkboxWidth("Wireframe"));
    wrapCheckbox("Wireframe", &m_showWireframe);

    groupTitle("Screen");
    if (wrapCheckbox("VSync (120 Hz)", &m_vsync))
        m_vsyncChanged = true;
    // UI size: applies before the next frame and is remembered across launches
    int sizeIdx = 1;
    for (int i = 0; i < IM_ARRAYSIZE(kUiSizes); ++i)
        if (std::abs(kUiSizes[i] - m_uiSize) < 0.001f)
            sizeIdx = i;
    if (fittedCombo("UI size", &sizeIdx, kUiSizeNames, IM_ARRAYSIZE(kUiSizeNames)))
        setUiSize(kUiSizes[sizeIdx]);

    groupTitle("Statistics");
    renderStats();
}

void CADApp::renderMeasureControls()
{
    modeButton(ToolMode::Measure, "Measure between two points", "Stop measuring");
    wrapCheckbox("Snap to corners", &m_measureSnapVertex);
    if (fillButton("Clear measurement"))
        clearMeasurement();
    if (m_measurePointCount == 0)
    {
        ImGui::TextDisabled("Tap a part or the grid to place point A.");
    }
    else if (m_measurePointCount == 1)
    {
        ImGui::TextColored(theme::kText, "Point A (%.3f, %.3f, %.3f)", m_measurePtA.x,
                           m_measurePtA.y, m_measurePtA.z);
        ImGui::TextDisabled("Tap a second point to place point B.");
    }
    else if (m_measurePointCount >= 2)
    {
        utils::math::Vec3f delta = m_measurePtB - m_measurePtA;
        float dist = delta.length();

        ImGui::TextColored(theme::kText, "Point A (%.3f, %.3f, %.3f)", m_measurePtA.x,
                           m_measurePtA.y, m_measurePtA.z);
        ImGui::TextColored(theme::kText, "Point B (%.3f, %.3f, %.3f)", m_measurePtB.x,
                           m_measurePtB.y, m_measurePtB.z);

        ImGui::TextColored(theme::kText, "Distance %.4f", dist);
        ImGui::Text("X %.4f, Y %.4f, Z %.4f", std::abs(delta.x), std::abs(delta.y),
                    std::abs(delta.z));
    }
}

void CADApp::renderStats()
{
    float fps = ImGui::GetIO().Framerate;
    uint32_t solidVerts = 0;
    uint32_t solidTris = 0;
    for (const auto& obj : m_objects)
    {
        solidVerts += static_cast<uint32_t>(obj.cpuVertices.size());
        solidTris += static_cast<uint32_t>(obj.cpuIndices.size() / 3);
    }
    uint32_t totalVerts = solidVerts;
    if (m_gridMesh && m_showGrid)
    {
        totalVerts += m_gridMesh->getVertexCount();
    }
    for (const auto& obj : m_objects)
    {
        if (obj.wireframeMesh && m_showWireframe)
        {
            totalVerts += obj.wireframeMesh->getVertexCount();
        }
    }

    ImGui::Text("%.0f fps, %.2f ms per frame", fps, 1000.0f / (fps > 0.0f ? fps : 60.0f));
    ImGui::Text("%s", m_vsync ? "VSync on" : "VSync off");
    ImGui::Text("%zu parts, %u triangles, %u vertices drawn", m_objects.size(), solidTris,
                totalVerts);
    ImGui::TextDisabled("Vulkan 1.4 native CAD");
}

}  // namespace app

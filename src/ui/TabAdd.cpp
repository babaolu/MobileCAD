// Add tab: Shapes | Building | Sketch

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "scene/BimRules.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

void CADApp::renderAddTab()
{
    switch (m_addPage)
    {
    case AddPage::Shapes:
        renderShapesPage();
        break;
    case AddPage::Building:
        renderBuildingPage();
        break;
    case AddPage::Sketch:
        renderSketchPage();
        break;
    }
}

// The part just added is selected; show it and its sizes
void CADApp::editNewPart()
{
    requestFitIfHidden(m_objects.size() - 1);
    m_editPage = EditPage::Size;
    openTab(UiTab::Edit);
}

void CADApp::addShape(PrimitiveType type)
{
    pushUndoState();
    for (auto& o : m_objects)
        o.isSelected = false;
    SceneObject newObj;
    newObj.name = "Part_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = type;
    newObj.position = {static_cast<float>(m_objects.size()) * 1.5f, 0.0f, 0.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    editNewPart();
}

void CADApp::renderShapesPage()
{
    if (fillButton("Box"))
        addShape(PrimitiveType::Box);
    if (fillButton("Cylinder"))
        addShape(PrimitiveType::Cylinder);
    if (fillButton("Sphere"))
        addShape(PrimitiveType::Sphere);
}

void CADApp::addBuildingElement(PrimitiveType type)
{
    pushUndoState();
    for (auto& o : m_objects)
        o.isSelected = false;
    SceneObject obj;
    obj.primitiveType = type;
    switch (type)
    {
    case PrimitiveType::ArchWall:
        obj.name = "Wall_" + std::to_string(m_objects.size() + 1);
        obj.params.wallLength = 4.0f;
        obj.params.wallThickness = m_archWallThickness;
        obj.params.wallHeight = m_archWallHeight;
        obj.params.bimLayer = "A-WALL";
        obj.materialColor = {0.84f, 0.83f, 0.80f};
        obj.metallic = 0.10f;
        obj.roughness = 0.80f;
        break;
    case PrimitiveType::ArchDoor:
        obj.name = "DoorWall_" + std::to_string(m_objects.size() + 1);
        obj.params.wallLength = 4.0f;
        obj.params.wallThickness = m_archWallThickness;
        obj.params.wallHeight = m_archWallHeight;
        obj.params.doorWidth = 0.90f;
        obj.params.doorHeight = 2.10f;
        obj.params.doorSwingAngle = 90.0f;
        obj.params.bimLayer = "A-DOOR";
        obj.materialColor = {0.84f, 0.83f, 0.80f};
        obj.metallic = 0.10f;
        obj.roughness = 0.80f;
        break;
    case PrimitiveType::ArchWindow:
        obj.name = "WindowWall_" + std::to_string(m_objects.size() + 1);
        obj.params.wallLength = 4.0f;
        obj.params.wallThickness = m_archWallThickness;
        obj.params.wallHeight = m_archWallHeight;
        obj.params.windowWidth = 1.20f;
        obj.params.windowHeight = 1.20f;
        obj.params.windowSillHeight = 0.90f;
        obj.params.bimLayer = "A-WIND";
        obj.materialColor = {0.84f, 0.83f, 0.80f};
        obj.metallic = 0.10f;
        obj.roughness = 0.80f;
        break;
    case PrimitiveType::ArchStair:
        obj.name = "Stairs_" + std::to_string(m_objects.size() + 1);
        obj.params.stairSteps = 10;
        obj.params.stairRise = 2.5f;
        obj.params.stairRun = 2.8f;
        obj.params.stairWidth = 1.2f;
        obj.params.bimLayer = "A-STAIR";
        obj.materialColor = {0.75f, 0.76f, 0.78f};
        obj.metallic = 0.15f;
        obj.roughness = 0.70f;
        break;
    case PrimitiveType::ArchRoof:
        obj.name = "Roof_" + std::to_string(m_objects.size() + 1);
        obj.params.roofWidth = 4.5f;
        obj.params.roofLength = 6.0f;
        obj.params.roofRidgeHeight = 1.8f;
        obj.params.roofOverhang = 0.3f;
        obj.params.bimLayer = "A-ROOF";
        obj.materialColor = {0.78f, 0.35f, 0.22f};
        obj.metallic = 0.05f;
        obj.roughness = 0.85f;
        break;
    default:
        break;
    }
    obj.isSelected = true;
    m_objects.push_back(std::move(obj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    editNewPart();
}

void CADApp::renderBuildingPage()
{
    ButtonRow row({"Wall", "Door wall", "Window wall", "Stairs", "Roof"}, 2);
    if (row.button("Wall"))
        addBuildingElement(PrimitiveType::ArchWall);
    if (row.button("Door wall"))
        addBuildingElement(PrimitiveType::ArchDoor);
    if (row.button("Window wall"))
        addBuildingElement(PrimitiveType::ArchWindow);
    if (row.button("Stairs"))
        addBuildingElement(PrimitiveType::ArchStair);
    if (row.button("Roof"))
        addBuildingElement(PrimitiveType::ArchRoof);

    groupTitle("New walls");
    {
        // Used by Wall, Door wall, Window wall and the wall chain
        const PrimitiveParams wallRules;
        const BimRange t = bimLimits(PrimitiveType::ArchWall, wallRules, BimField::WallThickness);
        const BimRange h = bimLimits(PrimitiveType::ArchWall, wallRules, BimField::WallHeight);
        drawNumericControl("Thickness", &m_archWallThickness, 0.025f, t.min, t.max, "%.3f m");
        drawNumericControl("Height", &m_archWallHeight, 0.10f, h.min, h.max, "%.2f m");
    }

    groupTitle("Wall chain");
    modeButton(ToolMode::WallChain, "Draw walls by tapping", "Stop drawing walls");
    if (m_mode == ToolMode::WallChain)
    {
        ImGui::Text("Points: %zu", m_wallChainPoints.size());
        ButtonRow chain({"Clear", "Close loop"});
        if (chain.button("Clear"))
            clearWallChain();
        ImGui::BeginDisabled(m_wallChainPoints.size() < 3);
        if (chain.button("Close loop"))
            closeWallLoop();
        ImGui::EndDisabled();
    }

    groupTitle("Blueprint");
    if (wrapCheckbox("Show floor plan outlines and sizes", &m_archBlueprintMode) &&
        m_archBlueprintMode)
        requestView(ViewDirection::Top);
    ImGui::TextDisabled("Turning it on switches to the Top view.");
}

static bool isStampTool(SketchTool tool)
{
    return tool >= SketchTool::Circle || tool == SketchTool::Wave;
}

void CADApp::renderSketchPage()
{
    modeButton(ToolMode::Sketch, "Start sketching", "Stop sketching");
    if (fillButton("Top view"))
        requestView(ViewDirection::Top);

    const char* toolNames[] = {"Polyline",       "Freehand",          "Smooth curve",
                               "Wave (stamp)",   "Circle (stamp)",    "Ellipse (stamp)",
                               "Square (stamp)", "Rectangle (stamp)", "Triangle (stamp)"};
    int currentTool = static_cast<int>(m_sketchTool);
    if (fittedCombo("Tool", &currentTool, toolNames, IM_ARRAYSIZE(toolNames)))
    {
        m_sketchTool = static_cast<SketchTool>(currentTool);
        rebuildSketchMesh();
    }

    if (isStampTool(m_sketchTool))
    {
        drawNumericControl("Shape width", &m_sketchDimX, 0.1f, 0.2f, 10.0f, "%.2f");
        drawNumericControl("Shape depth", &m_sketchDimZ, 0.1f, 0.2f, 10.0f, "%.2f");
        if (fillButton("Stamp at the origin"))
            stampSketchShape();
    }
    wrapCheckbox("Snap to the 0.25 grid", &m_snapToGrid);

    ImGui::Text("Points: %zu", m_sketchPoints.size());
    ButtonRow points({"Undo point", "Clear sketch"});
    ImGui::BeginDisabled(m_sketchPoints.empty());
    if (points.button("Undo point"))
        undoSketchPoint();
    if (points.button("Clear sketch"))
        clearSketch();
    ImGui::EndDisabled();

    const bool canBuild = m_sketchPoints.size() >= 3;
    if (!canBuild)
        ImGui::TextDisabled("Extrude and Revolve need at least 3 points.");

    groupTitle("Extrude");
    if (m_showSketchSection == SketchSection::Extrude)
        ImGui::SetScrollHereY(0.0f);
    drawNumericControl("Extrude height", &m_extrudeHeight, 0.05f, 0.2f, 4.0f, "%.2f");
    drawNumericControl("Bevel width", &m_bevelWidth, 0.02f, 0.0f, 0.50f, "%.2f");
    drawIntControl("Bevel steps (1 = flat, 2-5 = round)", &m_bevelSegments, 1, 1, 5);
    ImGui::BeginDisabled(!canBuild);
    if (fillButton("Extrude to a part"))
    {
        extrudeSketchToPart();
        editNewPart();
    }
    ImGui::EndDisabled();

    groupTitle("Revolve");
    if (m_showSketchSection == SketchSection::Revolve)
        ImGui::SetScrollHereY(0.0f);
    m_showSketchSection = SketchSection::None;
    drawNumericControl("Revolve angle", &m_revolveAngle, 5.0f, 15.0f, 360.0f, "%.1f deg");
    drawNumericControl("Distance from axis", &m_revolveOffset, 0.05f, 0.05f, 5.0f, "%.2f");
    drawIntControl("Revolve steps", &m_revolveSegments, 2, 8, 72);
    ImGui::BeginDisabled(m_sketchPoints.size() < 3);
    if (fillButton("Revolve to a part"))
    {
        revolveSketchToPart();
        editNewPart();
    }
    ImGui::EndDisabled();
}

void CADApp::stampSketchShape()
{
    switch (m_sketchTool)
    {
    case SketchTool::Circle:
        m_sketchPoints =
            geometry::Primitives::create2DCircle(0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchSegments);
        break;
    case SketchTool::Ellipse:
        m_sketchPoints = geometry::Primitives::create2DEllipse(
            0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f, m_sketchSegments);
        break;
    case SketchTool::Square:
        m_sketchPoints = geometry::Primitives::create2DSquare(0.0f, 0.0f, m_sketchDimX);
        break;
    case SketchTool::Rectangle:
        m_sketchPoints =
            geometry::Primitives::create2DRectangle(0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
        break;
    case SketchTool::Triangle:
        m_sketchPoints =
            geometry::Primitives::create2DTriangle(0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
        break;
    case SketchTool::Wave:
        m_sketchPoints = geometry::Primitives::create2DWave(0.0f, 0.0f, m_sketchDimX, m_sketchDimZ,
                                                            m_sketchSegments);
        break;
    default:
        break;
    }
    rebuildSketchMesh();
}

}  // namespace app

// BIM element inspector: one grouped editor per architectural element type, with stepper ranges
// from scene/BimRules (the same rules rebuildObjectGeometry() enforces).

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "scene/BimRules.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{

using namespace ui;  // layout helpers (ui/UiWidgets.h)

namespace
{

const char* bimTypeName(PrimitiveType t)
{
    switch (t)
    {
    case PrimitiveType::ArchWall:
        return "Wall";
    case PrimitiveType::ArchDoor:
        return "Door wall";
    case PrimitiveType::ArchWindow:
        return "Window wall";
    case PrimitiveType::ArchStair:
        return "Stairs";
    case PrimitiveType::ArchRoof:
        return "Gabled roof";
    default:
        return "Element";
    }
}

}  // namespace

const char* CADApp::partTypeName(const SceneObject& obj)
{
    if (isEditableBim(obj))
        return bimTypeName(obj.primitiveType);
    if (obj.params.csgMode == -1)
        return "Combined solid";
    if (obj.params.csgMode > 0)
        return "Solid with operation";
    switch (obj.primitiveType)
    {
    case PrimitiveType::Box:
        return "Box";
    case PrimitiveType::Cylinder:
        return "Cylinder";
    case PrimitiveType::Sphere:
        return "Sphere";
    case PrimitiveType::Extrude:
        return "Extruded sketch";
    case PrimitiveType::Revolve:
        return "Revolved sketch";
    case PrimitiveType::Sweep:
        return "Sweep";
    case PrimitiveType::Loft:
        return "Loft";
    default:
        return "Part";
    }
}

void CADApp::renderBimInspector(int objIndex)
{
    if (objIndex < 0 || objIndex >= static_cast<int>(m_objects.size()))
        return;
    const size_t idx = static_cast<size_t>(objIndex);
    if (!isEditableBim(m_objects[idx]))
        return;
    const PrimitiveType type = m_objects[idx].primitiveType;

    ImGui::TextDisabled("Layer %s", m_objects[idx].params.bimLayer.c_str());

    auto onChanged = [this, idx]() { rebuildObjectGeometry(idx); };
    // One stepper whose range comes from the BIM rules for the element's current values
    auto field = [&](const char* label, BimField f, float PrimitiveParams::*member, float step,
                     const char* fmt)
    {
        const BimRange r = bimLimits(type, m_objects[idx].params, f);
        drawNumericControl(label, paramTarget(idx, member), step, r.min, r.max, fmt, onChanged);
    };
    auto centreButton = [&](float PrimitiveParams::*offset)
    {
        if (ImGui::Button("Centre opening", ImVec2(0.0f, touchTarget())) &&
            m_objects[idx].params.*offset != 0.0f)
        {
            pushUndoState();
            m_objects[idx].params.*offset = 0.0f;
            rebuildObjectGeometry(idx);
        }
    };

    if (type == PrimitiveType::ArchWall || type == PrimitiveType::ArchDoor ||
        type == PrimitiveType::ArchWindow)
    {
        groupTitle("Wall");
        field("Wall length", BimField::WallLength, &PrimitiveParams::wallLength, 0.10f, "%.2f m");
        field("Wall thickness", BimField::WallThickness, &PrimitiveParams::wallThickness, 0.025f,
              "%.3f m");
        field("Wall height", BimField::WallHeight, &PrimitiveParams::wallHeight, 0.10f, "%.2f m");
    }

    if (type == PrimitiveType::ArchDoor)
    {
        groupTitle("Door opening");
        field("Door width", BimField::DoorWidth, &PrimitiveParams::doorWidth, 0.05f, "%.2f m");
        field("Door height", BimField::DoorHeight, &PrimitiveParams::doorHeight, 0.05f, "%.2f m");
        field("Offset along wall", BimField::DoorOffset, &PrimitiveParams::doorOffset, 0.05f,
              "%.2f m");
        centreButton(&PrimitiveParams::doorOffset);
        field("Frame width", BimField::FrameWidth, &PrimitiveParams::openingFrameWidth, 0.01f,
              "%.2f m");
        field("Swing angle", BimField::DoorSwing, &PrimitiveParams::doorSwingAngle, 5.0f,
              "%.0f deg");
    }

    if (type == PrimitiveType::ArchWindow)
    {
        groupTitle("Window opening");
        field("Window width", BimField::WindowWidth, &PrimitiveParams::windowWidth, 0.05f,
              "%.2f m");
        field("Window height", BimField::WindowHeight, &PrimitiveParams::windowHeight, 0.05f,
              "%.2f m");
        field("Sill height", BimField::WindowSill, &PrimitiveParams::windowSillHeight, 0.05f,
              "%.2f m");
        field("Offset along wall", BimField::WindowOffset, &PrimitiveParams::windowOffset, 0.05f,
              "%.2f m");
        centreButton(&PrimitiveParams::windowOffset);
        field("Frame width", BimField::FrameWidth, &PrimitiveParams::openingFrameWidth, 0.01f,
              "%.2f m");
    }

    if (type == PrimitiveType::ArchStair)
    {
        groupTitle("Stairs");
        const BimRange steps = bimLimits(type, m_objects[idx].params, BimField::StairSteps);
        drawIntControl("Steps", paramTarget(idx, &PrimitiveParams::stairSteps), 1,
                       static_cast<int>(steps.min), static_cast<int>(steps.max), onChanged);
        field("Total rise", BimField::StairRise, &PrimitiveParams::stairRise, 0.10f, "%.2f m");
        field("Total run", BimField::StairRun, &PrimitiveParams::stairRun, 0.10f, "%.2f m");
        field("Stair width", BimField::StairWidth, &PrimitiveParams::stairWidth, 0.05f, "%.2f m");

        float riser = 0.0f;
        float going = 0.0f;
        const bool comfortable = stairInComfortRange(m_objects[idx].params, &riser, &going);
        ImGui::Text("Riser %.3f m, going %.3f m", riser, going);
        if (!comfortable)
        {
            ImGui::TextColored(theme::kWarning,
                               "Outside the typical comfort range (riser 0.15-0.20 m, "
                               "going 0.25-0.35 m)");
        }
    }

    if (type == PrimitiveType::ArchRoof)
    {
        groupTitle("Roof");
        field("Roof width", BimField::RoofWidth, &PrimitiveParams::roofWidth, 0.10f, "%.2f m");
        field("Roof length", BimField::RoofLength, &PrimitiveParams::roofLength, 0.10f, "%.2f m");
        field("Ridge height", BimField::RoofRidge, &PrimitiveParams::roofRidgeHeight, 0.05f,
              "%.2f m");
        field("Overhang", BimField::RoofOverhang, &PrimitiveParams::roofOverhang, 0.05f, "%.2f m");
    }

    // Last automatic adjustment, shown for a few seconds
    if (!m_bimAdjustNote.empty() && ImGui::GetTime() - m_bimAdjustTime < 4.0)
    {
        ImGui::TextColored(theme::kWarning, "%s", m_bimAdjustNote.c_str());
    }
}

}  // namespace app

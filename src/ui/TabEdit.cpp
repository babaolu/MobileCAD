// Edit tab: Size | Position | Material of the selected part

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

void CADApp::renderEditTab()
{
    if (m_selectedIndex < 0 || m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        ImGui::TextUnformatted("Tap a part, or choose one in Parts.");
        return;
    }
    const size_t idx = static_cast<size_t>(m_selectedIndex);
    switch (m_editPage)
    {
    case EditPage::Size:
        // BIM elements get their own inspector: no CSG op and no primitive switch, which would
        // turn the element into a box (PanelBim.cpp)
        if (isEditableBim(m_objects[idx]))
            renderBimInspector(m_selectedIndex);
        else
            renderSizePage(idx);
        break;
    case EditPage::Position:
        drawVec3Control("Position", objectTarget(idx, &SceneObject::position), 0.05f, -50.0f, 50.0f,
                        0.0f, nullptr, true);
        drawVec3Control("Rotation (deg)", objectTarget(idx, &SceneObject::rotationDeg), 1.0f,
                        -180.0f, 180.0f, 0.0f);
        drawVec3Control("Scale", objectTarget(idx, &SceneObject::scale), 0.05f, 0.05f, 10.0f, 1.0f);
        break;
    case EditPage::Material:
        renderMaterialPage(idx);
        break;
    case EditPage::Tools:
        renderToolsPage(idx);
        break;
    }
}

static bool isSketched(const SceneObject& obj)
{
    return obj.params.csgMode == 0 &&
           (obj.primitiveType == PrimitiveType::Extrude ||
            obj.primitiveType == PrimitiveType::Revolve ||
            obj.primitiveType == PrimitiveType::Sweep || obj.primitiveType == PrimitiveType::Loft);
}

void CADApp::renderSizePage(size_t selIdx)
{
    // Steppers and the numpad rebuild through onGeomChanged; `changed` is only for the
    // controls without a callback (CSG combo, primitive radios)
    bool changed = false;
    auto& obj = m_objects[selIdx];
    auto onGeomChanged = [this, selIdx]() { rebuildObjectGeometry(selIdx); };

    if (obj.params.csgMode == -1)
    {
        ImGui::TextColored(theme::kAccentText, "Combined solid (%zu triangles)",
                           obj.cpuIndices.size() / 3);
        ImGui::TextDisabled("Its shape is fixed. Move, turn and scale it in Position.");
    }
    else
    {
        if (isSketched(obj))
        {
            renderSketchedPartSizes(selIdx);
            return;
        }
        const char* csgItems[] = {"Plain shape", "Subtract (drill a hole)", "Union (boss hub)",
                                  "Intersect (box and sphere)", "Hollow pipe"};
        int csgMode = obj.params.csgMode;
        if (fittedCombo("Operation", &csgMode, csgItems, IM_ARRAYSIZE(csgItems)))
        {
            pushUndoState();  // before the change, so that undo restores the old choice
            obj.params.csgMode = csgMode;
            changed = true;
        }

        if (obj.params.csgMode == 0)
        {
            {
                ImGui::TextUnformatted("Shape");
                if (ImGui::RadioButton("Box", obj.primitiveType == PrimitiveType::Box))
                {
                    pushUndoState();
                    obj.primitiveType = PrimitiveType::Box;
                    changed = true;
                }
                sameLineOrWrap(checkboxWidth("Cylinder"));
                if (ImGui::RadioButton("Cylinder", obj.primitiveType == PrimitiveType::Cylinder))
                {
                    pushUndoState();
                    obj.primitiveType = PrimitiveType::Cylinder;
                    changed = true;
                }
                sameLineOrWrap(checkboxWidth("Sphere"));
                if (ImGui::RadioButton("Sphere", obj.primitiveType == PrimitiveType::Sphere))
                {
                    pushUndoState();
                    obj.primitiveType = PrimitiveType::Sphere;
                    changed = true;
                }
            }
        }

        // Parametric Steppers with direct numpad
        if (obj.primitiveType == PrimitiveType::Box || obj.params.csgMode > 0)
        {
            drawNumericControl("Width", paramTarget(selIdx, &PrimitiveParams::width), kSizeStep,
                               kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
            drawNumericControl("Height", paramTarget(selIdx, &PrimitiveParams::height), kSizeStep,
                               kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
            drawNumericControl("Depth", paramTarget(selIdx, &PrimitiveParams::depth), kSizeStep,
                               kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
        }
        if (obj.primitiveType == PrimitiveType::Cylinder ||
            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
        {
            if (obj.primitiveType == PrimitiveType::Cylinder && obj.params.csgMode == 0)
                drawNumericControl("Height", paramTarget(selIdx, &PrimitiveParams::height),
                                   kSizeStep, kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
            drawNumericControl("Radius", paramTarget(selIdx, &PrimitiveParams::radius), kSizeStep,
                               kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
        }
        if (obj.params.csgMode == 1 || obj.params.csgMode == 4)
        {
            drawNumericControl("Hole radius", paramTarget(selIdx, &PrimitiveParams::holeRadius),
                               0.02f, kMinSize, kMaxSize, kSizeFormat, onGeomChanged);
        }
        if (obj.primitiveType == PrimitiveType::Cylinder ||
            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
        {
            // A cylinder with few segments is a prism: 6 make a hexagon
            const bool prism =
                obj.primitiveType == PrimitiveType::Cylinder || obj.params.csgMode > 0;
            drawIntControl("Segments", paramTarget(selIdx, &PrimitiveParams::segments), 1,
                           prism ? 3 : 8, 128, onGeomChanged);
        }
    }

    if (changed)
    {
        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    }
}

static std::string faceLabel(const SceneObject& obj, int face)
{
    static constexpr const char* kBox[] = {"top", "bottom", "front", "back", "right", "left"};
    static constexpr const char* kCylinder[] = {"top", "bottom", "side"};
    static constexpr const char* kExtrude[] = {"top", "bottom", "sides", "bevel"};
    static constexpr const char* kSweep[] = {"end", "start", "sides"};
    const char* name = nullptr;
    const size_t f = static_cast<size_t>(face);
    const auto pick = [&](const auto& names) { name = f < std::size(names) ? names[f] : nullptr; };
    if (face >= 0 && obj.params.csgMode == 0)
    {
        if (obj.primitiveType == PrimitiveType::Box)
            pick(kBox);
        else if (obj.primitiveType == PrimitiveType::Cylinder ||
                 obj.primitiveType == PrimitiveType::Loft)
            pick(kCylinder);
        else if (obj.primitiveType == PrimitiveType::Extrude)
            pick(kExtrude);
        else if (obj.primitiveType == PrimitiveType::Sweep)
            pick(kSweep);
    }
    if (face < 0)
        return "Whole part";
    return "Face " + std::to_string(face) + (name ? std::string(" (") + name + ")" : "");
}

// Combined parts can have thousands of faces, so only the rows in view are made
void CADApp::renderFaceTarget(SceneObject& obj)
{
    const int faces = obj.getSurfaceCount();
    if (obj.selectedSurfaceId >= faces)
        obj.selectedSurfaceId = -1;
    ImGui::TextUnformatted("Target");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, dp(360.0f)));
    if (!ImGui::BeginCombo("##target", faceLabel(obj, obj.selectedSurfaceId).c_str()))
    {
        nameLastCombo("##target");
        return;
    }
    const int chosen = obj.selectedSurfaceId + 1;
    ImGuiListClipper clipper;
    clipper.Begin(faces + 1);
    if (ImGui::IsWindowAppearing())
        clipper.IncludeItemByIndex(chosen);
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
        {
            ImGui::PushID(i);
            if (ImGui::Selectable(faceLabel(obj, i - 1).c_str(), i == chosen))
                obj.selectedSurfaceId = i - 1;
            if (i == chosen && ImGui::IsWindowAppearing())
                ImGui::SetScrollHereY();
            ImGui::PopID();
        }
    applyTouchDragScroll();
    ImGui::EndCombo();
}

void CADApp::renderMaterialPage(size_t selIdx)
{
    auto& obj = m_objects[selIdx];
    obj.ensureSurfaceMaterials();

    renderFaceTarget(obj);

    modeButton(ToolMode::PickFace, "Choose a face by tapping it", "Stop choosing faces");

    static const char* kMaterialPresets[] = {"Default (one colour per face)",
                                             "Brushed aluminium",
                                             "Polished brass / gold",
                                             "Anodised blue",
                                             "Stainless steel",
                                             "Matte red ABS",
                                             "Polished copper",
                                             "Titanium gunmetal",
                                             "Custom"};

    int targetSurfaceId = obj.selectedSurfaceId;
    int currentPreset = 0;
    float* pMetallic = nullptr;
    float* pRoughness = nullptr;
    utils::math::Vec3f currentColor;

    if (targetSurfaceId >= 0 && targetSurfaceId < static_cast<int>(obj.surfaceMaterials.size()))
    {
        currentPreset = obj.surfaceMaterials[targetSurfaceId].preset;
        currentColor = obj.surfaceMaterials[targetSurfaceId].color;
        pMetallic = &obj.surfaceMaterials[targetSurfaceId].metallic;
        pRoughness = &obj.surfaceMaterials[targetSurfaceId].roughness;
    }
    else
    {
        currentPreset = obj.materialPreset;
        currentColor = obj.materialColor;
        pMetallic = &obj.metallic;
        pRoughness = &obj.roughness;
    }

    if (currentPreset < 0 || currentPreset > 8)
        currentPreset = 8;

    if (fittedCombo("Preset", &currentPreset, kMaterialPresets, IM_ARRAYSIZE(kMaterialPresets)))
    {
        pushUndoState();
        SurfaceMaterial sm = getPresetMaterial(currentPreset, currentColor);
        applySurfaceMaterial(obj, targetSurfaceId, sm);
        if (sm.preset == 0)  // the face colours come from the geometry
            rebuildObjectGeometry(selIdx);
    }

    float col[3] = {currentColor.x, currentColor.y, currentColor.z};
    // Label above, editor across the full width (fits large UI sizes)
    ImGui::TextUnformatted(targetSurfaceId < 0 ? "Part colour" : "Face colour");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::ColorEdit3("##color", col))
    {
        // Reports every change during a drag, also from the picker popup: one undo step per drag
        if (!m_colorEditing)
            pushUndoState();
        m_colorEditing = true;
        SurfaceMaterial sm;
        sm.color = {col[0], col[1], col[2]};
        sm.metallic = *pMetallic;
        sm.roughness = *pRoughness;
        sm.preset = 8;
        applySurfaceMaterial(obj, targetSurfaceId, sm);
    }

    auto onMatChanged = [this, targetSurfaceId]()
    {
        if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
        {
            auto& o = m_objects[m_selectedIndex];
            if (targetSurfaceId < 0)
            {
                o.materialPreset = 8;
                SurfaceMaterial sm;
                sm.color = o.materialColor;
                sm.metallic = o.metallic;
                sm.roughness = o.roughness;
                sm.preset = 8;
                applySurfaceMaterial(o, -1, sm);
            }
            else if (targetSurfaceId < static_cast<int>(o.surfaceMaterials.size()))
            {
                o.surfaceMaterials[targetSurfaceId].preset = 8;
                applySurfaceMaterial(o, targetSurfaceId, o.surfaceMaterials[targetSurfaceId]);
            }
        }
    };

    // Same surface-vs-object choice as pMetallic/pRoughness, resolved at apply time
    auto materialTarget = [this, selIdx, targetSurfaceId](
                              float SurfaceMaterial::*surfField,
                              float SceneObject::*objField) -> FloatTarget
    {
        return [this, selIdx, targetSurfaceId, surfField, objField]() -> float*
        {
            if (selIdx >= m_objects.size())
                return nullptr;
            auto& o = m_objects[selIdx];
            if (targetSurfaceId >= 0 &&
                targetSurfaceId < static_cast<int>(o.surfaceMaterials.size()))
                return &(o.surfaceMaterials[targetSurfaceId].*surfField);
            return &(o.*objField);
        };
    };

    drawNumericControl("Metallic",
                       materialTarget(&SurfaceMaterial::metallic, &SceneObject::metallic), 0.05f,
                       0.0f, 1.0f, "%.2f", onMatChanged);

    drawNumericControl("Roughness",
                       materialTarget(&SurfaceMaterial::roughness, &SceneObject::roughness), 0.05f,
                       0.04f, 1.0f, "%.2f", onMatChanged);
}

}  // namespace app

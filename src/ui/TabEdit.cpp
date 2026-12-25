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
                        0.0f);
        drawVec3Control("Rotation (deg)", objectTarget(idx, &SceneObject::rotationDeg), 1.0f,
                        -180.0f, 180.0f, 0.0f);
        drawVec3Control("Scale", objectTarget(idx, &SceneObject::scale), 0.05f, 0.05f, 10.0f, 1.0f);
        break;
    case EditPage::Material:
        renderMaterialPage(idx);
        break;
    }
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
            if (obj.primitiveType == PrimitiveType::Extrude)
            {
                ImGui::Text("Extruded from %zu sketch points", obj.sketchPoints.size());
                drawNumericControl("Extrude height", paramTarget(selIdx, &PrimitiveParams::height),
                                   0.05f, 0.2f, 4.0f, "%.2f", onGeomChanged);
                drawNumericControl("Bevel width", paramTarget(selIdx, &PrimitiveParams::bevelWidth),
                                   0.02f, 0.0f, 0.50f, "%.2f", onGeomChanged);
                drawIntControl("Bevel steps (1 = flat, 2-5 = round)",
                               paramTarget(selIdx, &PrimitiveParams::bevelSegments), 1, 1, 5,
                               onGeomChanged);
            }
            else if (obj.primitiveType == PrimitiveType::Revolve)
            {
                ImGui::Text("Revolved from %zu sketch points", obj.sketchPoints.size());
                drawNumericControl("Revolve angle",
                                   paramTarget(selIdx, &PrimitiveParams::revolveAngle), 5.0f, 15.0f,
                                   360.0f, "%.1f deg", onGeomChanged);
                drawNumericControl("Distance from axis",
                                   paramTarget(selIdx, &PrimitiveParams::revolveOffset), 0.05f,
                                   0.05f, 5.0f, "%.2f", onGeomChanged);
                drawIntControl("Revolve steps",
                               paramTarget(selIdx, &PrimitiveParams::revolveSegments), 2, 8, 72,
                               onGeomChanged);
            }
            else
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
            drawNumericControl("Width", paramTarget(selIdx, &PrimitiveParams::width), 0.05f, 0.2f,
                               4.0f, "%.2f", onGeomChanged);
            drawNumericControl("Height", paramTarget(selIdx, &PrimitiveParams::height), 0.05f, 0.2f,
                               4.0f, "%.2f", onGeomChanged);
            drawNumericControl("Depth", paramTarget(selIdx, &PrimitiveParams::depth), 0.05f, 0.2f,
                               4.0f, "%.2f", onGeomChanged);
        }
        if (obj.primitiveType == PrimitiveType::Cylinder ||
            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
        {
            drawNumericControl("Radius", paramTarget(selIdx, &PrimitiveParams::radius), 0.05f, 0.1f,
                               2.0f, "%.2f", onGeomChanged);
        }
        if (obj.params.csgMode == 1 || obj.params.csgMode == 4)
        {
            drawNumericControl("Hole radius", paramTarget(selIdx, &PrimitiveParams::holeRadius),
                               0.02f, 0.05f, 1.8f, "%.2f", onGeomChanged);
        }
        if (obj.primitiveType == PrimitiveType::Cylinder ||
            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
        {
            drawIntControl("Segments", paramTarget(selIdx, &PrimitiveParams::segments), 2, 8, 64,
                           onGeomChanged);
        }
    }

    if (changed)
    {
        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    }
}

void CADApp::renderMaterialPage(size_t selIdx)
{
    auto& obj = m_objects[selIdx];
    obj.ensureSurfaceMaterials();
    int numSurfaces = obj.getSurfaceCount();

    // Surface Target Selector
    std::vector<std::string> targetNames;
    targetNames.reserve(numSurfaces + 1);
    targetNames.push_back("Whole part");
    for (int si = 0; si < numSurfaces; ++si)
    {
        char buf[64];
        if (obj.primitiveType == PrimitiveType::Box)
        {
            const char* boxFaceNames[] = {"top", "bottom", "front", "back", "right", "left"};
            if (si < 6)
                snprintf(buf, sizeof(buf), "Face %d (%s)", si, boxFaceNames[si]);
            else
                snprintf(buf, sizeof(buf), "Face %d", si);
        }
        else if (obj.primitiveType == PrimitiveType::Cylinder)
        {
            const char* cylFaceNames[] = {"top", "bottom", "side"};
            if (si < 3)
                snprintf(buf, sizeof(buf), "Face %d (%s)", si, cylFaceNames[si]);
            else
                snprintf(buf, sizeof(buf), "Face %d", si);
        }
        else if (obj.primitiveType == PrimitiveType::Extrude)
        {
            const char* extFaceNames[] = {"top", "bottom", "sides", "bevel"};
            if (si < 4)
                snprintf(buf, sizeof(buf), "Face %d (%s)", si, extFaceNames[si]);
            else
                snprintf(buf, sizeof(buf), "Face %d", si);
        }
        else
        {
            snprintf(buf, sizeof(buf), "Face %d", si);
        }
        targetNames.push_back(buf);
    }

    int currentTargetIdx = (obj.selectedSurfaceId < 0 || obj.selectedSurfaceId >= numSurfaces)
                               ? 0
                               : (obj.selectedSurfaceId + 1);

    std::vector<const char*> targetItems;
    targetItems.reserve(targetNames.size());
    for (const auto& s : targetNames)
        targetItems.push_back(s.c_str());

    if (fittedCombo("Target", &currentTargetIdx, targetItems.data(),
                    static_cast<int>(targetItems.size())))
    {
        obj.selectedSurfaceId = currentTargetIdx - 1;
    }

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

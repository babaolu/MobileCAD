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

void CADApp::renderImGui()
{
    if (m_backPressed)
    {
        // BACK closes the top popup, steps back in the exit flow, or starts the exit flow
        m_backPressed = false;
        ImGuiContext& g = *GImGui;
        if (ImGui::IsPopupOpen("Numeric Keypad"))
            m_numpadCloseRequested = true;
        else if (m_showKeyboardPopup)
            m_keyboardCloseRequested = true;
        else if (m_exitStep != ExitStep::None)
            exitStepBack();
        else if (!g.OpenPopupStack.empty())
            ImGui::ClosePopupToLevel(g.OpenPopupStack.Size - 1, true);
        else
            setExitStep(ExitStep::Ask);
    }

    renderCompassGizmo();
    renderCaliperOverlay();
    renderArchBlueprintOverlay();

    if (m_showHelpWindow)
    {
        renderHelpWindow();
    }

    if (!m_showMenu)
    {
        // Sleek floating [ + Open CAD Menu ] button below Android status bar
        ImGui::SetNextWindowPos(uiAreaMin(), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGuiWindowFlags toggleFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##CADMenuToggle", nullptr, toggleFlags))
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.75f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.55f, 0.88f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.35f, 0.60f, 1.0f));
            if (ImGui::Button("[ + Open CAD Menu ]", ImVec2(0.0f, touchTarget() * 1.25f)))
            {
                m_showMenu = true;
            }
            ImGui::PopStyleColor(3);
        }
        ImGui::End();
    }
    else
    {
        const ImVec2 areaMin = uiAreaMin();
        const ImVec2 areaMax = uiAreaMax();
        const float fullW = areaMax.x - areaMin.x;
        // Compact: narrow, but wide enough for the widest combo preview ("Default (Multi-Face)")
        const ImGuiStyle& menuStyle = ImGui::GetStyle();
        const float widestComboW = ImGui::CalcTextSize("Default (Multi-Face)").x +
                                   menuStyle.FramePadding.x * 2.0f + ImGui::GetFrameHeight();
        // ...and for the widest stepper: [-][360.0 deg][+] with touch-size buttons
        const float widestStepperW = touchTarget() * 2.0f + menuStyle.ItemSpacing.x * 2.0f +
                                     ImGui::CalcTextSize("360.0 deg").x +
                                     menuStyle.FramePadding.x * 2.0f;
        const float compactW =
            std::min(fullW, std::max(dp(185.0f), std::max(widestComboW, widestStepperW) +
                                                     menuStyle.WindowPadding.x * 2.0f +
                                                     menuStyle.ScrollbarSize));

        ImGui::SetNextWindowPos(areaMin, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(fullW, 0.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(std::min(dp(160.0f), fullW), std::min(dp(78.0f), areaMax.y - areaMin.y)),
            ImVec2(fullW, areaMax.y - areaMin.y));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);  // a collapsed window can't resize
        // No horizontal scrollbar: every row wraps or sizes to the window width, and with the flag
        // ImGui widens the work rect to last frame's content, which defeats those fit checks
        if (ImGui::Begin("MobileCAD Studio", &m_showMenu, ImGuiWindowFlags_NoCollapse))
        {
            keepCurrentWindowOnScreen();
            // All text in the menu wraps at the window edge (narrow Compact / large UI sizes)
            ImGui::PushTextWrapPos(0.0f);

            // 1. Performance & Stats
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

            ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Vulkan 1.4 Native CAD");
            ImGui::SameLine();

            float rightEdge = ImGui::GetWindowContentRegionMax().x;
            auto smallBtnW = [](const char* text)
            { return ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2.0f; };
            float hideBtnW = smallBtnW("Hide");
            float toggleBtnW = smallBtnW(m_fullWidth ? "Compact" : "Full Width");
            float helpBtnW = smallBtnW("? Help");
            float spacing = ImGui::GetStyle().ItemSpacing.x;
            float targetX = rightEdge - (hideBtnW + toggleBtnW + helpBtnW + spacing * 2.0f);

            if (ImGui::GetCursorPosX() < targetX)
            {
                ImGui::SameLine(targetX);
            }
            else
            {
                // Not enough room after the title: buttons on their own line, right-aligned
                ImGui::SameLine();
                ImGui::NewLine();
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorStartPos().x, targetX));
            }

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.88f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.58f, 0.98f, 1.0f));
            if (ImGui::SmallButton("? Help"))
            {
                m_showHelpWindow = !m_showHelpWindow;
            }
            ImGui::PopStyleColor(2);

            sameLineOrWrap(toggleBtnW);
            if (ImGui::SmallButton(m_fullWidth ? "Compact" : "Full Width"))
            {
                m_fullWidth = !m_fullWidth;
                ImGui::SetWindowSize(ImVec2(m_fullWidth ? fullW : compactW, 0.0f));
            }

            sameLineOrWrap(hideBtnW);
            if (ImGui::SmallButton("Hide"))
            {
                m_showMenu = false;
            }

            ImGui::PushTextWrapPos(0.0f);  // wrap at the window edge on narrow/large-UI screens
            ImGui::Text("FPS: %.1f (%.2f ms/f) | %s", fps, 1000.0f / (fps > 0.0f ? fps : 60.0f),
                        m_vsync ? "120Hz VSync" : "Uncapped Benchmark");
            ImGui::Text("Assembly: %zu parts | %u tris (Total: %u)", m_objects.size(), solidTris,
                        totalVerts);
            ImGui::PopTextWrapPos();
            ImGui::Separator();

            // 2. View Presets (4 clean side-by-side buttons + Reset)
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Camera Presets:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset"))
            {
                m_camera.resetView();
            }

            float availW = ImGui::GetContentRegionAvail().x;
            spacing = ImGui::GetStyle().ItemSpacing.x;
            float presetBtnW = (availW - spacing * 3.0f) * 0.25f;
            // 4 across, or 2 x 2 when the labels don't fit a quarter width
            const bool presetsOneRow = buttonWidth("Front") <= presetBtnW;
            if (!presetsOneRow)
                presetBtnW = (availW - spacing) * 0.5f;

            if (ImGui::Button("Iso", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewIso();
            }
            ImGui::SameLine();
            if (ImGui::Button("Top", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewTop();
            }
            if (presetsOneRow)
                ImGui::SameLine();
            if (ImGui::Button("Front", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewFront();
            }
            ImGui::SameLine();
            if (ImGui::Button("Right", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewRight();
            }

            // Undo / Redo History Controls
            float historyBtnW = (availW - spacing) * 0.5f;
            std::string undoLabel = "< Undo (" + std::to_string(m_undoStack.size()) + ")";
            std::string redoLabel = "Redo (" + std::to_string(m_redoStack.size()) + ") >";

            // Latch before the buttons: undo()/redo() change the stacks mid-frame, and
            // Begin/EndDisabled must pair up
            const bool undoDisabled = m_undoStack.empty();
            const bool redoDisabled = m_redoStack.empty();
            if (undoDisabled)
                ImGui::BeginDisabled();
            if (ImGui::Button(undoLabel.c_str(), ImVec2(historyBtnW, 0.0f)))
            {
                undo();
            }
            if (undoDisabled)
                ImGui::EndDisabled();

            ImGui::SameLine();

            if (redoDisabled)
                ImGui::BeginDisabled();
            if (ImGui::Button(redoLabel.c_str(), ImVec2(historyBtnW, 0.0f)))
            {
                redo();
            }
            if (redoDisabled)
                ImGui::EndDisabled();

            // 3. Scene Assembly Section
            if (sectionHeader("Scene Assembly", ImGuiTreeNodeFlags_DefaultOpen))
            {
                if (ImGui::Button("+ Add Part"))
                {
                    pushUndoState();
                    SceneObject newObj;
                    newObj.name = "Part_" + std::to_string(m_objects.size() + 1);
                    newObj.position = {static_cast<float>(m_objects.size()) * 1.5f, 0.0f, 0.0f};
                    newObj.isSelected = true;
                    newObj.isNegative = false;
                    m_objects.push_back(std::move(newObj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                sameLineOrWrap(buttonWidth("Duplicate"));
                if (ImGui::Button("Duplicate"))
                {
                    if (m_selectedIndex >= 0 &&
                        m_selectedIndex < static_cast<int>(m_objects.size()))
                    {
                        pushUndoState();
                        const auto& src = m_objects[m_selectedIndex];
                        SceneObject dup;
                        dup.name = src.name + "_copy";
                        dup.primitiveType = src.primitiveType;
                        dup.params = src.params;
                        dup.sketchPoints = src.sketchPoints;
                        dup.position = src.position + utils::math::Vec3f(0.8f, 0.0f, 0.8f);
                        dup.rotationDeg = src.rotationDeg;
                        dup.scale = src.scale;
                        dup.isSelected = true;
                        dup.isNegative = src.isNegative;
                        dup.localManifold = src.localManifold;
                        m_objects.push_back(std::move(dup));
                        m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                    }
                }
                sameLineOrWrap(buttonWidth("Delete"));
                if (ImGui::Button("Delete"))
                {
                    if (m_selectedIndex >= 0 &&
                        m_selectedIndex < static_cast<int>(m_objects.size()))
                    {
                        pushUndoState();
                        m_objects.erase(m_objects.begin() + m_selectedIndex);
                        if (m_objects.empty())
                        {
                            m_selectedIndex = -1;
                        }
                        else if (m_selectedIndex >= static_cast<int>(m_objects.size()))
                        {
                            m_selectedIndex = static_cast<int>(m_objects.size()) - 1;
                        }
                    }
                }

                // Multi-select controls
                wrapCheckbox("Multi-Select Tap Mode", &m_multiSelectTapMode);
                sameLineOrWrap(buttonWidth("Select All"));
                if (ImGui::SmallButton("Select All"))
                {
                    for (auto& o : m_objects)
                        o.isSelected = true;
                }
                sameLineOrWrap(buttonWidth("Clear"));
                if (ImGui::SmallButton("Clear"))
                {
                    for (auto& o : m_objects)
                        o.isSelected = false;
                }

                if (!m_objects.empty())
                {
                    ImGui::Spacing();
                    float availW = ImGui::GetContentRegionAvail().x;
                    const float framePadX = ImGui::GetStyle().FramePadding.x * 2.0f;
                    float roleBtnW = std::max(ImGui::CalcTextSize("+ve Solid").x,
                                              ImGui::CalcTextSize("-ve Cut").x) +
                                     framePadX;
                    float checkW = ImGui::GetFrameHeight();  // checkbox is a square frame
                    float nameBtnW =
                        availW - (roleBtnW + checkW + ImGui::GetStyle().ItemSpacing.x * 2.0f);
                    // Too narrow for [x][name][role] on one line: role toggle goes under the name
                    const bool roleOnOwnLine = nameBtnW < dp(60.0f);
                    if (roleOnOwnLine)
                        nameBtnW = availW - (checkW + ImGui::GetStyle().ItemSpacing.x);

                    for (size_t i = 0; i < m_objects.size(); ++i)
                    {
                        auto& obj = m_objects[i];
                        ImGui::PushID(static_cast<int>(i));

                        // 1. Checkbox for multi-select
                        ImGui::Checkbox("##sel", &obj.isSelected);
                        ImGui::SameLine();

                        // 2. Selectable button for obj.name
                        bool isActive = (static_cast<int>(i) == m_selectedIndex);
                        if (isActive)
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.20f, 0.48f, 0.85f, 1.0f));
                        }
                        if (ImGui::Button(obj.name.c_str(), ImVec2(nameBtnW, 0.0f)))
                        {
                            m_selectedIndex = static_cast<int>(i);
                            obj.isSelected = true;
                        }
                        if (isActive)
                        {
                            ImGui::PopStyleColor();
                        }
                        if (roleOnOwnLine)
                            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + checkW +
                                                 ImGui::GetStyle().ItemSpacing.x);
                        else
                            ImGui::SameLine();

                        // 3. Role toggle: [+ve Solid] vs [-ve Cut]
                        if (obj.isNegative)
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.80f, 0.25f, 0.20f, 0.95f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                                  ImVec4(0.90f, 0.35f, 0.30f, 1.0f));
                            if (ImGui::Button("-ve Cut", ImVec2(roleBtnW, 0.0f)))
                            {
                                obj.isNegative = false;
                                rebuildObjectGeometry(i);
                            }
                            ImGui::PopStyleColor(2);
                        }
                        else
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.18f, 0.55f, 0.35f, 0.95f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                                  ImVec4(0.25f, 0.68f, 0.45f, 1.0f));
                            if (ImGui::Button("+ve Solid", ImVec2(roleBtnW, 0.0f)))
                            {
                                obj.isNegative = true;
                                rebuildObjectGeometry(i);
                            }
                            ImGui::PopStyleColor(2);
                        }

                        ImGui::PopID();
                    }

                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();

                    // Boolean & Assembly Action Bar: side by side if both labels fit, else
                    // stacked full width
                    float actionBtnW =
                        (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                    const bool actionsFit =
                        std::max(ImGui::CalcTextSize("Apply Subtract (Cut -ve)").x,
                                 ImGui::CalcTextSize("Union / Group (+ve)").x) +
                            framePadX <=
                        actionBtnW;
                    if (!actionsFit)
                        actionBtnW = -1.0f;

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.20f, 0.25f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          ImVec4(0.85f, 0.28f, 0.32f, 1.0f));
                    if (ImGui::Button("Apply Subtract (Cut -ve)", ImVec2(actionBtnW, 0.0f)))
                    {
                        applyCsgSubtract();
                    }
                    ImGui::PopStyleColor(2);

                    if (actionsFit)
                        ImGui::SameLine();

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.75f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          ImVec4(0.25f, 0.55f, 0.88f, 1.0f));
                    if (ImGui::Button("Union / Group (+ve)", ImVec2(actionBtnW, 0.0f)))
                    {
                        applyUnionOrGroup();
                    }
                    ImGui::PopStyleColor(2);

                    if (!m_csgStatus.empty())
                    {
                        ImGui::Spacing();
                        ImGui::TextColored(ImVec4(0.40f, 0.95f, 0.55f, 1.0f), "%s",
                                           m_csgStatus.c_str());
                    }
                }
                else
                {
                    ImGui::TextDisabled("(Scene is empty — tap [+ Add Part] or 2D Sketch)");
                }
            }

            // 4. 2D Sketch & Extrude Section
            if (sectionHeader("2D Sketch & Extrude"))
            {
                wrapCheckbox("2D Sketch Mode (Tap/Draw Ground)", &m_sketchMode);
                sameLineOrWrap(buttonWidth("Top View"));
                if (ImGui::Button("Top View"))
                {
                    m_camera.setViewTop();
                }

                const char* toolNames[] = {
                    "Polyline (Tap)",     "Freehand (S-Pen Drag)", "Smooth Curve (Spline)",
                    "Wave (Sine Ribbon)", "Circle (Stamp)",        "Ellipse (Stamp)",
                    "Square (Stamp)",     "Rectangle (Stamp)",     "Triangle (Stamp)"};
                int currentTool = static_cast<int>(m_sketchTool);
                if (fittedCombo("Tool", &currentTool, toolNames, IM_ARRAYSIZE(toolNames)))
                {
                    m_sketchTool = static_cast<SketchTool>(currentTool);
                    rebuildSketchMesh();
                }

                if (m_sketchTool == SketchTool::Freehand)
                {
                    ImGui::TextColored(ImVec4(0.40f, 1.0f, 0.50f, 1.0f),
                                       "S-Pen / Finger: Drag on ground plane to draw!");
                }
                else if (m_sketchTool >= SketchTool::Circle || m_sketchTool == SketchTool::Wave)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f),
                                       "Tap ground plane to stamp shape at coordinate");
                    if (fillButton("Stamp Shape at Origin (0,0)"))
                    {
                        switch (m_sketchTool)
                        {
                        case SketchTool::Circle:
                            m_sketchPoints = geometry::Primitives::create2DCircle(
                                0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchSegments);
                            break;
                        case SketchTool::Ellipse:
                            m_sketchPoints = geometry::Primitives::create2DEllipse(
                                0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f,
                                m_sketchSegments);
                            break;
                        case SketchTool::Square:
                            m_sketchPoints =
                                geometry::Primitives::create2DSquare(0.0f, 0.0f, m_sketchDimX);
                            break;
                        case SketchTool::Rectangle:
                            m_sketchPoints = geometry::Primitives::create2DRectangle(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
                            break;
                        case SketchTool::Triangle:
                            m_sketchPoints = geometry::Primitives::create2DTriangle(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
                            break;
                        case SketchTool::Wave:
                            m_sketchPoints = geometry::Primitives::create2DWave(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ, m_sketchSegments);
                            break;
                        default:
                            break;
                        }
                        rebuildSketchMesh();
                    }
                }

                wrapCheckbox("Snap to 0.25 Grid", &m_snapToGrid);

                ImGui::Text("Sketch Points: %zu", m_sketchPoints.size());

                if (ImGui::Button("Undo Point") && !m_sketchPoints.empty())
                {
                    undoSketchPoint();
                }
                sameLineOrWrap(buttonWidth("Clear Sketch"));
                if (ImGui::Button("Clear Sketch") && !m_sketchPoints.empty())
                {
                    clearSketch();
                }

                if (m_sketchTool >= SketchTool::Circle || m_sketchTool == SketchTool::Wave)
                {
                    drawNumericControl("Shape Width / RadX", &m_sketchDimX, 0.1f, 0.2f, 10.0f,
                                       "%.2f");
                    drawNumericControl("Shape Depth / RadZ", &m_sketchDimZ, 0.1f, 0.2f, 10.0f,
                                       "%.2f");
                }

                drawNumericControl("Extrude Height", &m_extrudeHeight, 0.05f, 0.2f, 4.0f, "%.2f");
                drawNumericControl("Bevel / Chamfer Width", &m_bevelWidth, 0.02f, 0.0f, 0.50f,
                                   "%.2f");

                drawIntControl("Bevel Steps (1=Chamf, 2-5=Round)", &m_bevelSegments, 1, 1, 5);

                bool canExtrude = (m_sketchPoints.size() >= 3);
                if (!canExtrude)
                {
                    ImGui::BeginDisabled();
                }
                if (fillButton("Extrude Profile to 3D Part"))
                {
                    extrudeSketchToPart();
                }
                if (!canExtrude)
                {
                    ImGui::EndDisabled();
                }

                ImGui::Separator();
                ImGui::Text("3D Revolve / Lathe:");
                drawNumericControl("Revolve Angle", &m_revolveAngle, 5.0f, 15.0f, 360.0f,
                                   "%.1f deg");
                drawNumericControl("Radial Offset", &m_revolveOffset, 0.05f, 0.05f, 5.0f, "%.2f");
                drawIntControl("Revolve Steps", &m_revolveSegments, 2, 8, 72);

                if (!canExtrude)
                {
                    ImGui::BeginDisabled();
                }
                if (fillButton("Revolve Profile to 3D Part (Lathe)"))
                {
                    revolveSketchToPart();
                }
                if (!canExtrude)
                {
                    ImGui::EndDisabled();
                }
            }

            // 5. Transform Inspector & Parametric Modeling for Selected Part
            if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
            {
                auto& obj = m_objects[m_selectedIndex];
                const size_t selIdx = static_cast<size_t>(m_selectedIndex);

                if (sectionHeader("Transform Inspector"))
                {
                    drawVec3Control("Position", objectTarget(selIdx, &SceneObject::position), 0.05f,
                                    -5.0f, 5.0f, 0.0f);
                    drawVec3Control("Rotate (deg)", objectTarget(selIdx, &SceneObject::rotationDeg),
                                    1.0f, -180.0f, 180.0f, 0.0f);
                    drawVec3Control("Scale", objectTarget(selIdx, &SceneObject::scale), 0.05f,
                                    0.05f, 10.0f, 1.0f);
                }

                if (sectionHeader("Parameters & CSG"))
                {
                    bool changed = false;
                    auto onGeomChanged = [this, selIdx]() { rebuildObjectGeometry(selIdx); };

                    if (obj.params.csgMode == -1)
                    {
                        ImGui::TextColored(ImVec4(0.40f, 0.85f, 1.0f, 1.0f),
                                           "Baked CSG Solid (%zu triangles)",
                                           obj.cpuIndices.size() / 3);
                        ImGui::TextDisabled(
                            "Transform via Transform Inspector or combine with parts");
                    }
                    else
                    {
                        const char* csgItems[] = {"Solid Primitive", "Subtract (Drill Hole)",
                                                  "Union (Boss Hub)", "Intersect (Box ^ Sphere)",
                                                  "Hollow Cylinder Pipe"};
                        if (fittedCombo("CSG Op", &obj.params.csgMode, csgItems,
                                        IM_ARRAYSIZE(csgItems)))
                        {
                            pushUndoState();
                            changed = true;
                        }

                        if (obj.params.csgMode == 0)
                        {
                            if (obj.primitiveType == PrimitiveType::Extrude)
                            {
                                ImGui::Text("Extruded Solid Part (%zu sketch points)",
                                            obj.sketchPoints.size());
                                changed |= drawNumericControl(
                                    "Extrude Height", paramTarget(selIdx, &PrimitiveParams::height),
                                    0.05f, 0.2f, 4.0f, "%.2f", onGeomChanged);
                                changed |= drawNumericControl(
                                    "Bevel Width",
                                    paramTarget(selIdx, &PrimitiveParams::bevelWidth), 0.02f, 0.0f,
                                    0.50f, "%.2f", onGeomChanged);
                                changed |= drawIntControl(
                                    "Bevel Steps (1=Chamf, 2-5=Round)",
                                    paramTarget(selIdx, &PrimitiveParams::bevelSegments), 1, 1, 5,
                                    onGeomChanged);
                            }
                            else if (obj.primitiveType == PrimitiveType::Revolve)
                            {
                                ImGui::Text("Revolved Lathe Part (%zu sketch points)",
                                            obj.sketchPoints.size());
                                changed |= drawNumericControl(
                                    "Revolve Angle",
                                    paramTarget(selIdx, &PrimitiveParams::revolveAngle), 5.0f,
                                    15.0f, 360.0f, "%.1f deg", onGeomChanged);
                                changed |= drawNumericControl(
                                    "Radial Offset",
                                    paramTarget(selIdx, &PrimitiveParams::revolveOffset), 0.05f,
                                    0.05f, 5.0f, "%.2f", onGeomChanged);
                                changed |= drawIntControl(
                                    "Revolve Steps",
                                    paramTarget(selIdx, &PrimitiveParams::revolveSegments), 2, 8,
                                    72, onGeomChanged);
                            }
                            else
                            {
                                ImGui::Text("Primitive:");
                                if (ImGui::RadioButton("Box",
                                                       obj.primitiveType == PrimitiveType::Box))
                                {
                                    pushUndoState();
                                    obj.primitiveType = PrimitiveType::Box;
                                    changed = true;
                                }
                                sameLineOrWrap(checkboxWidth("Cylinder"));
                                if (ImGui::RadioButton(
                                        "Cylinder", obj.primitiveType == PrimitiveType::Cylinder))
                                {
                                    pushUndoState();
                                    obj.primitiveType = PrimitiveType::Cylinder;
                                    changed = true;
                                }
                                sameLineOrWrap(checkboxWidth("Sphere"));
                                if (ImGui::RadioButton("Sphere",
                                                       obj.primitiveType == PrimitiveType::Sphere))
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
                            changed |= drawNumericControl(
                                "Width", paramTarget(selIdx, &PrimitiveParams::width), 0.05f, 0.2f,
                                4.0f, "%.2f", onGeomChanged);
                            changed |= drawNumericControl(
                                "Height", paramTarget(selIdx, &PrimitiveParams::height), 0.05f,
                                0.2f, 4.0f, "%.2f", onGeomChanged);
                            changed |= drawNumericControl(
                                "Depth", paramTarget(selIdx, &PrimitiveParams::depth), 0.05f, 0.2f,
                                4.0f, "%.2f", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::Cylinder ||
                            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
                        {
                            changed |= drawNumericControl(
                                "Radius", paramTarget(selIdx, &PrimitiveParams::radius), 0.05f,
                                0.1f, 2.0f, "%.2f", onGeomChanged);
                        }
                        if (obj.params.csgMode == 1 || obj.params.csgMode == 4)
                        {
                            changed |= drawNumericControl(
                                "Hole Radius", paramTarget(selIdx, &PrimitiveParams::holeRadius),
                                0.02f, 0.05f, 1.8f, "%.2f", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::Cylinder ||
                            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
                        {
                            changed |= drawIntControl(
                                "Segments", paramTarget(selIdx, &PrimitiveParams::segments), 2, 8,
                                64, onGeomChanged);
                        }

                        if (obj.primitiveType == PrimitiveType::ArchWall ||
                            obj.primitiveType == PrimitiveType::ArchDoor ||
                            obj.primitiveType == PrimitiveType::ArchWindow)
                        {
                            changed |= drawNumericControl(
                                "Wall Length", paramTarget(selIdx, &PrimitiveParams::wallLength),
                                0.10f, 0.5f, 50.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Wall Thickness",
                                paramTarget(selIdx, &PrimitiveParams::wallThickness), 0.025f, 0.05f,
                                2.0f, "%.3f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Wall Height", paramTarget(selIdx, &PrimitiveParams::wallHeight),
                                0.10f, 1.0f, 20.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchDoor)
                        {
                            changed |= drawNumericControl(
                                "Door Width", paramTarget(selIdx, &PrimitiveParams::doorWidth),
                                0.05f, 0.6f, 3.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Door Height", paramTarget(selIdx, &PrimitiveParams::doorHeight),
                                0.05f, 1.5f, 4.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Door Swing Angle",
                                paramTarget(selIdx, &PrimitiveParams::doorSwingAngle), 5.0f, 0.0f,
                                180.0f, "%.0f deg", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchWindow)
                        {
                            changed |= drawNumericControl(
                                "Window Width", paramTarget(selIdx, &PrimitiveParams::windowWidth),
                                0.05f, 0.4f, 4.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Window Height",
                                paramTarget(selIdx, &PrimitiveParams::windowHeight), 0.05f, 0.4f,
                                3.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Sill Height",
                                paramTarget(selIdx, &PrimitiveParams::windowSillHeight), 0.05f,
                                0.2f, 2.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchStair)
                        {
                            changed |= drawIntControl(
                                "Step Count", paramTarget(selIdx, &PrimitiveParams::stairSteps), 1,
                                2, 40, onGeomChanged);
                            changed |= drawNumericControl(
                                "Total Rise", paramTarget(selIdx, &PrimitiveParams::stairRise),
                                0.10f, 0.5f, 10.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Total Run", paramTarget(selIdx, &PrimitiveParams::stairRun), 0.10f,
                                0.5f, 15.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Stair Width", paramTarget(selIdx, &PrimitiveParams::stairWidth),
                                0.05f, 0.6f, 5.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchRoof)
                        {
                            changed |= drawNumericControl(
                                "Roof Width", paramTarget(selIdx, &PrimitiveParams::roofWidth),
                                0.10f, 1.0f, 30.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Roof Length", paramTarget(selIdx, &PrimitiveParams::roofLength),
                                0.10f, 1.0f, 50.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Ridge Height",
                                paramTarget(selIdx, &PrimitiveParams::roofRidgeHeight), 0.05f, 0.2f,
                                10.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Overhang", paramTarget(selIdx, &PrimitiveParams::roofOverhang),
                                0.05f, 0.0f, 2.0f, "%.2f m", onGeomChanged);
                        }
                    }

                    if (changed)
                    {
                        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                    }
                }

                if (sectionHeader("Material & Surface Finish", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    obj.ensureSurfaceMaterials();
                    int numSurfaces = obj.getSurfaceCount();

                    // Surface Target Selector
                    std::vector<std::string> targetNames;
                    targetNames.reserve(numSurfaces + 1);
                    targetNames.push_back("Whole Object");
                    for (int si = 0; si < numSurfaces; ++si)
                    {
                        char buf[64];
                        if (obj.primitiveType == PrimitiveType::Box)
                        {
                            const char* boxFaceNames[] = {"Top (+Y)",  "Bottom (-Y)", "Front (+Z)",
                                                          "Back (-Z)", "Right (+X)",  "Left (-X)"};
                            if (si < 6)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         boxFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else if (obj.primitiveType == PrimitiveType::Cylinder)
                        {
                            const char* cylFaceNames[] = {"Top Cap", "Bottom Cap", "Side Wall"};
                            if (si < 3)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         cylFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else if (obj.primitiveType == PrimitiveType::Extrude)
                        {
                            const char* extFaceNames[] = {"Top Cap", "Bottom Cap", "Side Walls",
                                                          "Bevel Rim"};
                            if (si < 4)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         extFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else
                        {
                            snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        targetNames.push_back(buf);
                    }

                    int currentTargetIdx =
                        (obj.selectedSurfaceId < 0 || obj.selectedSurfaceId >= numSurfaces)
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

                    wrapCheckbox("Tap 3D Face to Pick Surface", &m_pickSurfaceMode);

                    static const char* kMaterialPresets[] = {
                        "Default (Multi-Face)", "Brushed Aluminum",  "Polished Brass / Gold",
                        "Anodized Blue",        "Stainless Steel",   "Matte Red ABS",
                        "Polished Copper",      "Titanium Gunmetal", "Custom Color"};

                    int targetSurfaceId = obj.selectedSurfaceId;
                    int currentPreset = 0;
                    float* pMetallic = nullptr;
                    float* pRoughness = nullptr;
                    utils::math::Vec3f currentColor;

                    if (targetSurfaceId >= 0 &&
                        targetSurfaceId < static_cast<int>(obj.surfaceMaterials.size()))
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

                    if (fittedCombo("Preset", &currentPreset, kMaterialPresets,
                                    IM_ARRAYSIZE(kMaterialPresets)))
                    {
                        pushUndoState();
                        SurfaceMaterial sm = getPresetMaterial(currentPreset, currentColor);
                        applySurfaceMaterial(obj, targetSurfaceId, sm);
                    }

                    float col[3] = {currentColor.x, currentColor.y, currentColor.z};
                    // Label above, editor across the full width (fits Compact / large UI sizes)
                    ImGui::TextUnformatted(targetSurfaceId < 0 ? "Part Color" : "Surface Color");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::ColorEdit3("##color", col))
                    {
                        pushUndoState();
                        SurfaceMaterial sm;
                        sm.color = {col[0], col[1], col[2]};
                        sm.metallic = *pMetallic;
                        sm.roughness = *pRoughness;
                        sm.preset = 8;
                        applySurfaceMaterial(obj, targetSurfaceId, sm);
                    }

                    auto onMatChanged = [this, targetSurfaceId]()
                    {
                        if (m_selectedIndex >= 0 &&
                            m_selectedIndex < static_cast<int>(m_objects.size()))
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
                                applySurfaceMaterial(o, targetSurfaceId,
                                                     o.surfaceMaterials[targetSurfaceId]);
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

                    if (drawNumericControl(
                            "Metallic",
                            materialTarget(&SurfaceMaterial::metallic, &SceneObject::metallic),
                            0.05f, 0.0f, 1.0f, "%.2f", onMatChanged))
                    {
                        onMatChanged();
                    }

                    if (drawNumericControl(
                            "Roughness",
                            materialTarget(&SurfaceMaterial::roughness, &SceneObject::roughness),
                            0.05f, 0.04f, 1.0f, "%.2f", onMatChanged))
                    {
                        onMatChanged();
                    }
                }
            }

            // 3D Point-to-Point Caliper & Measurement
            if (sectionHeader("3D Caliper & Measure"))
            {
                wrapCheckbox("3D Measure Mode (Tap 2 Surface Points)", &m_measureMode);
                wrapCheckbox("Snap to Exact Mesh Corners/Vertices", &m_measureSnapVertex);

                if (fillButton("Clear Measurement"))
                {
                    clearMeasurement();
                }

                if (m_measurePointCount == 0)
                {
                    ImGui::TextDisabled("(Tap any 3D object surface or grid to place Point A)");
                }
                else if (m_measurePointCount == 1)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.70f, 1.0f),
                                       "Point A: (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                       m_measurePtA.y, m_measurePtA.z);
                    ImGui::TextDisabled("(Tap second surface point to place Point B)");
                }
                else if (m_measurePointCount >= 2)
                {
                    utils::math::Vec3f delta = m_measurePtB - m_measurePtA;
                    float dist = delta.length();

                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.70f, 1.0f),
                                       "Point A: (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                       m_measurePtA.y, m_measurePtA.z);
                    ImGui::TextColored(ImVec4(0.25f, 0.90f, 1.0f, 1.0f),
                                       "Point B: (%.3f, %.3f, %.3f)", m_measurePtB.x,
                                       m_measurePtB.y, m_measurePtB.z);

                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.35f, 1.0f), "Distance L = %.4f", dist);
                    ImGui::Text("Delta: |dX|=%.4f, |dY|=%.4f, |dZ|=%.4f", std::abs(delta.x),
                                std::abs(delta.y), std::abs(delta.z));
                }
            }

            // Display Layers & VSync
            if (sectionHeader("Display Layers & VSync"))
            {
                // Keep checkboxes on one row only while they fit
                wrapCheckbox("Grid & Triad", &m_showGrid);
                sameLineOrWrap(checkboxWidth("Solid"));
                wrapCheckbox("Solid", &m_showSolid);
                sameLineOrWrap(checkboxWidth("Wireframe"));
                wrapCheckbox("Wireframe", &m_showWireframe);

                if (wrapCheckbox("VSync (120Hz Lock)", &m_vsync))
                {
                    m_vsyncChanged = true;
                }

                // UI size: applies before the next frame and is remembered across launches
                int sizeIdx = 1;
                for (int i = 0; i < IM_ARRAYSIZE(kUiSizes); ++i)
                    if (std::abs(kUiSizes[i] - m_uiSize) < 0.001f)
                        sizeIdx = i;
                if (fittedCombo("UI size", &sizeIdx, kUiSizeNames, IM_ARRAYSIZE(kUiSizeNames)))
                {
                    setUiSize(kUiSizes[sizeIdx]);
                }
            }

            // 5. Architectural BIM & Floorplan Studio Section
            if (sectionHeader("Architectural BIM & Floorplan Studio"))
            {
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Parametric BIM Elements:");

                float bimBtnW =
                    (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                // Two per row when the longest label fits a half-width button, else one per row
                const bool bimFits = ImGui::CalcTextSize("+ Window Wall (1.2x1.2m)").x +
                                         ImGui::GetStyle().FramePadding.x * 2.0f <=
                                     bimBtnW;
                if (!bimFits)
                    bimBtnW = -1.0f;

                if (ImGui::Button("+ Wall (4m x 3m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Wall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchWall;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.bimLayer = "A-WALL";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                if (bimFits)
                    ImGui::SameLine();
                if (ImGui::Button("+ Door Wall (0.9x2.1m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "DoorWall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchDoor;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.doorWidth = 0.90f;
                    obj.params.doorHeight = 2.10f;
                    obj.params.doorSwingAngle = 90.0f;
                    obj.params.bimLayer = "A-DOOR";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                if (ImGui::Button("+ Window Wall (1.2x1.2m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "WindowWall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchWindow;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.windowWidth = 1.20f;
                    obj.params.windowHeight = 1.20f;
                    obj.params.windowSillHeight = 0.90f;
                    obj.params.bimLayer = "A-WIND";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                if (bimFits)
                    ImGui::SameLine();
                if (ImGui::Button("+ Staircase (10 Steps)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Stairs_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchStair;
                    obj.params.stairSteps = 10;
                    obj.params.stairRise = 2.5f;
                    obj.params.stairRun = 2.8f;
                    obj.params.stairWidth = 1.2f;
                    obj.params.bimLayer = "A-STAIR";
                    obj.materialColor = {0.75f, 0.76f, 0.78f};
                    obj.metallic = 0.15f;
                    obj.roughness = 0.70f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                if (fillButton("+ Gabled Roof (4.5x6m)"))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Roof_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchRoof;
                    obj.params.roofWidth = 4.5f;
                    obj.params.roofLength = 6.0f;
                    obj.params.roofRidgeHeight = 1.8f;
                    obj.params.roofOverhang = 0.3f;
                    obj.params.bimLayer = "A-ROOF";
                    obj.materialColor = {0.78f, 0.35f, 0.22f};
                    obj.metallic = 0.05f;
                    obj.roughness = 0.85f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                                   "2D Continuous Wall Chain Tool:");
                wrapCheckbox("Tap Ground to Draw Continuous Walls", &m_archWallDrawMode);
                if (m_archWallDrawMode)
                {
                    drawNumericControl("Wall Thickness", &m_archWallThickness, 0.025f, 0.10f, 1.0f,
                                       "%.3f m");
                    drawNumericControl("Wall Height", &m_archWallHeight, 0.10f, 1.0f, 10.0f,
                                       "%.2f m");
                    ImGui::Text("Points in Chain: %zu", m_wallChainPoints.size());
                    if (ImGui::Button("Clear Wall Chain", ImVec2(bimBtnW, 0.0f)))
                    {
                        clearWallChain();
                    }
                    if (bimFits)
                        ImGui::SameLine();
                    if (ImGui::Button("Close Wall Loop", ImVec2(bimBtnW, 0.0f)))
                    {
                        closeWallLoop();
                    }
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                                   "Architectural Blueprint Plan View:");
                if (fillButton(m_archBlueprintMode ? "Exit 2D Blueprint Plan View"
                                                   : "Toggle 2D Blueprint Plan View"))
                {
                    m_archBlueprintMode = !m_archBlueprintMode;
                    if (m_archBlueprintMode)
                    {
                        m_camera.setViewTop();
                    }
                }
                if (m_archBlueprintMode)
                {
                    ImGui::TextColored(
                        ImVec4(0.4f, 1.0f, 0.6f, 1.0f),
                        "Blueprint Overlay Active (Top View / Vector Dimensions / Door Arcs)");
                }
            }

            // 6. Project Save / Load & Export Section
            if (sectionHeader("Project Save / Load & Export"))
            {
                ImGui::Text("File Name: [ %s ]", m_customFileName);
                sameLineOrWrap(buttonWidth("Edit File Name"));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.45f, 0.75f, 1.0f));
                if (ImGui::Button("Edit File Name"))
                {
                    openKeyboardPopup();
                }
                ImGui::PopStyleColor();
                ImGui::Separator();

                if (fillButton("Save Workspace (.mcad)"))
                {
                    saveWorkspace();
                }
                if (fillButton("Load Workspace (.mcad)"))
                {
                    loadWorkspace();
                }
                if (fillButton("Save Extended CAD/BIM (.mcadx)"))
                {
                    saveMCADX();
                }
                if (fillButton("Load Extended (.mcadx)"))
                {
                    loadMCADX();
                }
                if (!m_projectStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.8f, 1.0f), "%s",
                                       m_projectStatus.c_str());
                }
                ImGui::TextDisabled("Workspace: /sdcard/Download/%s.{mcad,mcadx}",
                                    m_customFileName);

                ImGui::Separator();
                if (fillButton("Export Binary STL (.stl)"))
                {
                    exportSTL();
                }
                if (fillButton("Export Wavefront OBJ (.obj)"))
                {
                    exportOBJ();
                }
                if (fillButton("Export ISO STEP (.step)"))
                {
                    exportSTEP();
                }
                if (fillButton("Export AutoCAD DXF (.dxf)"))
                {
                    exportDXF();
                }
                if (!m_exportStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "%s",
                                       m_exportStatus.c_str());
                }
                ImGui::TextDisabled("Exports: /sdcard/Download/%s.{stl,obj,step,dxf}",
                                    m_customFileName);

                ImGui::Separator();
                ImGui::Text("File Scanner & Project Loader:");
                if (fillButton("Scan /sdcard/Download/ for Projects & Meshes"))
                {
                    refreshDiscoveredFiles();
                }

                if (!m_discoveredMeshFiles.empty())
                {
                    std::vector<const char*> fileItems;
                    std::vector<std::string> fileLabels;
                    fileItems.reserve(m_discoveredMeshFiles.size());
                    fileLabels.reserve(m_discoveredMeshFiles.size());
                    for (const auto& path : m_discoveredMeshFiles)
                    {
                        fileLabels.push_back(std::filesystem::path(path).filename().string());
                    }
                    for (const auto& l : fileLabels)
                    {
                        fileItems.push_back(l.c_str());
                    }

                    if (m_selectedMeshFileIdx < 0 ||
                        m_selectedMeshFileIdx >= static_cast<int>(fileItems.size()))
                        m_selectedMeshFileIdx = 0;

                    fittedCombo("Files", &m_selectedMeshFileIdx, fileItems.data(),
                                static_cast<int>(fileItems.size()));
                    if (fillButton("Load Selected Project / Mesh"))
                    {
                        if (m_selectedMeshFileIdx >= 0 &&
                            m_selectedMeshFileIdx < static_cast<int>(m_discoveredMeshFiles.size()))
                        {
                            const std::string& selPath =
                                m_discoveredMeshFiles[m_selectedMeshFileIdx];
                            std::string ext = std::filesystem::path(selPath).extension().string();
                            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                            if (ext == ".mcad")
                            {
                                loadWorkspaceFile(selPath);
                            }
                            else if (ext == ".mcadx")
                            {
                                loadMCADXFile(selPath);
                            }
                            else
                            {
                                importMeshFile(selPath);
                            }
                        }
                    }
                }
                if (!m_importStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f), "%s",
                                       m_importStatus.c_str());
                }
            }

            // 6. Help & User Guide
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.88f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.58f, 0.98f, 1.0f));
            if (fillButton("? Help & User Guide"))
            {
                m_showHelpWindow = true;
            }
            ImGui::PopStyleColor(2);

            // 7. Graceful Exit
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.18f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.25f, 0.25f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
            if (fillButton("Exit App"))
            {
                setExitStep(ExitStep::Ask);
            }
            ImGui::PopStyleColor(3);

            ImGui::PopTextWrapPos();
            applyTouchDragScroll();
        }
        ImGui::End();
    }

    renderNumpadPopup();
    renderKeyboardPopup();
    renderExitFlow();
}

}  // namespace app

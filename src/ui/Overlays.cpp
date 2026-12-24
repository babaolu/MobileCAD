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
#include "scene/Floorplan.h"
#include "ui/UiWidgets.h"
#include "utils/math/Mat4.h"

namespace app
{

// World point -> screen pixels, for every overlay drawn on the model. False when the point is
// behind the camera. The projection matrix already points NDC +Y down.
bool CADApp::projectToScreen(const utils::math::Vec3f& world, ImVec2* screen) const
{
    const float screenW = static_cast<float>(getSwapchainExtentW());
    const float screenH = static_cast<float>(getSwapchainExtentH());
    if (screenW <= 0.0f || screenH <= 0.0f)
        return false;
    const auto vp = m_camera.getViewProjectionMatrix(screenW / screenH);

    const float w = vp(3, 0) * world.x + vp(3, 1) * world.y + vp(3, 2) * world.z + vp(3, 3);
    if (w <= 0.001f)
        return false;
    const float x = vp(0, 0) * world.x + vp(0, 1) * world.y + vp(0, 2) * world.z + vp(0, 3);
    const float y = vp(1, 0) * world.x + vp(1, 1) * world.y + vp(1, 2) * world.z + vp(1, 3);
    screen->x = (x / w + 1.0f) * 0.5f * screenW;
    screen->y = (y / w + 1.0f) * 0.5f * screenH;
    return true;
}

void CADApp::renderCaliperOverlay()
{
    if (m_measurePointCount < 1 || !m_swapchain)
        return;

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    ImVec2 screenA;
    bool visA = projectToScreen(m_measurePtA, &screenA);

    if (visA)
    {
        // Draw CAD Magenta Point A marker
        drawList->AddCircleFilled(screenA, dp(3.0f), IM_COL32(255, 60, 180, 255));
        drawList->AddCircle(screenA, dp(4.5f), IM_COL32(255, 255, 255, 240), 20, dp(0.9f));
        drawList->AddCircle(screenA, dp(6.0f), IM_COL32(255, 60, 180, 120), 20, dp(0.5f));
        drawList->AddText(
            ImVec2(screenA.x + dp(6.0f), screenA.y - dp(4.0f) - ImGui::GetFontSize() * 0.5f),
            IM_COL32(255, 255, 255, 255), "Point A");
    }

    if (m_measurePointCount >= 2)
    {
        ImVec2 screenB;
        bool visB = projectToScreen(m_measurePtB, &screenB);

        if (visB)
        {
            // Draw CAD Cyan Point B marker
            drawList->AddCircleFilled(screenB, dp(3.0f), IM_COL32(40, 220, 255, 255));
            drawList->AddCircle(screenB, dp(4.5f), IM_COL32(255, 255, 255, 240), 20, dp(0.9f));
            drawList->AddCircle(screenB, dp(6.0f), IM_COL32(40, 220, 255, 120), 20, dp(0.5f));
            drawList->AddText(
                ImVec2(screenB.x + dp(6.0f), screenB.y - dp(4.0f) - ImGui::GetFontSize() * 0.5f),
                IM_COL32(255, 255, 255, 255), "Point B");
        }

        if (visA && visB)
        {
            // Draw dimension line
            drawList->AddLine(screenA, screenB, IM_COL32(255, 240, 90, 255), dp(0.9f));

            // Perpendicular tick marks at ends
            float dx = screenB.x - screenA.x;
            float dy = screenB.y - screenA.y;
            float lineLen = std::hypot(dx, dy);
            if (lineLen > 1e-3f)
            {
                float nx = -dy / lineLen * dp(3.2f);
                float ny = dx / lineLen * dp(3.2f);
                drawList->AddLine(ImVec2(screenA.x - nx, screenA.y - ny),
                                  ImVec2(screenA.x + nx, screenA.y + ny),
                                  IM_COL32(255, 255, 255, 255), dp(0.7f));
                drawList->AddLine(ImVec2(screenB.x - nx, screenB.y - ny),
                                  ImVec2(screenB.x + nx, screenB.y + ny),
                                  IM_COL32(255, 255, 255, 255), dp(0.7f));
            }

            // High-contrast floating dimension badge at midpoint
            utils::math::Vec3f delta = m_measurePtB - m_measurePtA;
            float dist = delta.length();
            char badgeText[64];
            snprintf(badgeText, sizeof(badgeText), "L = %.3f", dist);

            ImVec2 midScreen((screenA.x + screenB.x) * 0.5f, (screenA.y + screenB.y) * 0.5f);
            ImVec2 txtSize = ImGui::CalcTextSize(badgeText);
            float padX = dp(3.0f);
            float padY = dp(1.8f);
            ImVec2 bMin(midScreen.x - txtSize.x * 0.5f - padX,
                        midScreen.y - txtSize.y * 0.5f - padY);
            ImVec2 bMax(midScreen.x + txtSize.x * 0.5f + padX,
                        midScreen.y + txtSize.y * 0.5f + padY);

            drawList->AddRectFilled(bMin, bMax, IM_COL32(18, 22, 30, 235), dp(2.0f));
            drawList->AddRect(bMin, bMax, IM_COL32(255, 240, 90, 255), dp(2.0f), 0, dp(0.65f));
            drawList->AddText(ImVec2(bMin.x + padX, bMin.y + padY), IM_COL32(255, 255, 255, 255),
                              badgeText);
        }
    }
}

void CADApp::compassRect(ImVec2* center, float* radius) const
{
    // Top-right of the UI area (design: 27 dp axis radius on a 32 dp backing disc)
    *radius = dp(27.0f) + dp(5.0f);
    *center = ImVec2(uiAreaMax().x - *radius - dp(10.0f), uiAreaMin().y + *radius + dp(6.0f));
}

void CADApp::renderCompassGizmo()
{
    float screenW = static_cast<float>(getSwapchainExtentW());
    if (screenW <= 0.0f)
        return;

    float radius = dp(27.0f);
    float backingR = 0.0f;
    ImVec2 center;
    compassRect(&center, &backingR);

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    // Subtle translucent dark circle backing behind the compass
    drawList->AddCircleFilled(center, backingR, IM_COL32(14, 20, 32, 175));
    drawList->AddCircle(center, backingR, IM_COL32(70, 95, 130, 150), 32, dp(0.5f));
    drawList->AddCircleFilled(center, dp(1.25f), IM_COL32(220, 220, 220, 230));

    auto viewMat = m_camera.getViewMatrix();

    struct AxisInfo
    {
        const char* label;
        utils::math::Vec3f worldDir;
        utils::math::Vec3f viewDir;
        ImU32 color;
        ImU32 textColor;
        float tipRadius;
        float lineThick;
        bool isPositive;
    };

    std::vector<AxisInfo> axes = {
        {"+X",
         {1.0f, 0.0f, 0.0f},
         {},
         IM_COL32(245, 60, 60, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-X",
         {-1.0f, 0.0f, 0.0f},
         {},
         IM_COL32(140, 40, 40, 160),
         IM_COL32(220, 180, 180, 200),
         dp(3.0f),
         dp(0.5f),
         false},
        {"+Y",
         {0.0f, 1.0f, 0.0f},
         {},
         IM_COL32(50, 225, 70, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-Y",
         {0.0f, -1.0f, 0.0f},
         {},
         IM_COL32(35, 130, 45, 160),
         IM_COL32(180, 220, 180, 200),
         dp(3.0f),
         dp(0.5f),
         false},
        {"+Z",
         {0.0f, 0.0f, 1.0f},
         {},
         IM_COL32(65, 145, 255, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-Z",
         {0.0f, 0.0f, -1.0f},
         {},
         IM_COL32(35, 80, 160, 160),
         IM_COL32(180, 200, 230, 200),
         dp(3.0f),
         dp(0.5f),
         false},
    };

    for (auto& a : axes)
    {
        a.viewDir = viewMat.transformDirection(a.worldDir);
    }

    std::sort(axes.begin(), axes.end(),
              [](const AxisInfo& a, const AxisInfo& b) { return a.viewDir.z < b.viewDir.z; });

    for (const auto& a : axes)
    {
        ImVec2 tipPos(center.x + a.viewDir.x * radius, center.y - a.viewDir.y * radius);

        drawList->AddLine(center, tipPos, a.color, a.lineThick);
        drawList->AddCircleFilled(tipPos, a.tipRadius, a.color);
        drawList->AddCircle(tipPos, a.tipRadius, IM_COL32(255, 255, 255, a.isPositive ? 200 : 100),
                            16, dp(0.45f));

        const char* labelText = a.isPositive ? (a.label + 1) : a.label;
        ImVec2 txtSize = ImGui::CalcTextSize(labelText);
        drawList->AddText(ImVec2(tipPos.x - txtSize.x * 0.5f, tipPos.y - txtSize.y * 0.5f),
                          a.textColor, labelText);
    }
}

void CADApp::renderArchBlueprintOverlay()
{
    if (!m_archBlueprintMode)
        return;

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    // Draw active wall chain points and lines in yellow
    if (m_archWallDrawMode && m_wallChainPoints.size() > 0)
    {
        for (size_t i = 0; i < m_wallChainPoints.size(); ++i)
        {
            ImVec2 scr;
            if (!projectToScreen(m_wallChainPoints[i], &scr))
                continue;
            drawList->AddCircleFilled(scr, 5.0f, IM_COL32(255, 220, 40, 255));
            ImVec2 nextScr;
            if (i + 1 < m_wallChainPoints.size() &&
                projectToScreen(m_wallChainPoints[i + 1], &nextScr))
            {
                drawList->AddLine(scr, nextScr, IM_COL32(255, 220, 40, 200), 2.0f);
            }
        }
    }

    // Draw architectural floorplan overlay for scene objects
    for (const auto& obj : m_objects)
    {
        if (obj.isNegative)
            continue;

        auto model = obj.getModelMatrix();

        float len = obj.params.wallLength;
        float thick = obj.params.wallThickness;
        if (len <= 0.01f)
            len = obj.params.width;
        if (thick <= 0.01f)
            thick = obj.params.depth;

        float hw = len * 0.5f;
        float ht = thick * 0.5f;

        utils::math::Vec3f c0 = model * utils::math::Vec3f{-hw, 0.01f, -ht};
        utils::math::Vec3f c1 = model * utils::math::Vec3f{hw, 0.01f, -ht};
        utils::math::Vec3f c2 = model * utils::math::Vec3f{hw, 0.01f, ht};
        utils::math::Vec3f c3 = model * utils::math::Vec3f{-hw, 0.01f, ht};

        ImVec2 s0;
        ImVec2 s1;
        ImVec2 s2;
        ImVec2 s3;
        if (!projectToScreen(c0, &s0) || !projectToScreen(c1, &s1) || !projectToScreen(c2, &s2) ||
            !projectToScreen(c3, &s3))
            continue;  // partly behind the camera

        ImU32 outlineColor = IM_COL32(230, 235, 245, 230);
        ImU32 fillColor = IM_COL32(80, 100, 130, 70);

        if (obj.primitiveType == PrimitiveType::ArchDoor)
        {
            outlineColor = IM_COL32(255, 110, 90, 240);
            fillColor = IM_COL32(180, 60, 50, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchWindow)
        {
            outlineColor = IM_COL32(80, 200, 245, 240);
            fillColor = IM_COL32(50, 130, 180, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchStair)
        {
            outlineColor = IM_COL32(240, 210, 80, 240);
            fillColor = IM_COL32(160, 140, 40, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchRoof)
        {
            outlineColor = IM_COL32(235, 120, 60, 240);
            fillColor = IM_COL32(170, 80, 40, 60);
        }

        // Draw quad outline & subtle fill
        drawList->AddQuadFilled(s0, s1, s2, s3, fillColor);
        drawList->AddQuad(s0, s1, s2, s3, outlineColor, dp(0.7f));

        // Centerline
        utils::math::Vec3f mLeft = model * utils::math::Vec3f{-hw, 0.01f, 0.0f};
        utils::math::Vec3f mRight = model * utils::math::Vec3f{hw, 0.01f, 0.0f};
        ImVec2 smL;
        ImVec2 smR;
        if (!projectToScreen(mLeft, &smL) || !projectToScreen(mRight, &smR))
            continue;
        drawList->AddLine(smL, smR, IM_COL32(120, 190, 255, 180), dp(0.5f));

        // Dimension callout at center
        if (len >= 0.40f)
        {
            ImVec2 smMid = ImVec2((smL.x + smR.x) * 0.5f, (smL.y + smR.y) * 0.5f);
            char dimStr[32];
            snprintf(dimStr, sizeof(dimStr), "%.2f m", len);

            // Label box sized from the text
            const ImVec2 dimSize = ImGui::CalcTextSize(dimStr);
            const ImVec2 dimPad(dp(2.0f), dp(1.0f));
            drawList->AddRectFilled(ImVec2(smMid.x - dimSize.x * 0.5f - dimPad.x,
                                           smMid.y - dimSize.y * 0.5f - dimPad.y),
                                    ImVec2(smMid.x + dimSize.x * 0.5f + dimPad.x,
                                           smMid.y + dimSize.y * 0.5f + dimPad.y),
                                    IM_COL32(15, 20, 30, 220), dp(1.4f));
            drawList->AddText(ImVec2(smMid.x - dimSize.x * 0.5f, smMid.y - dimSize.y * 0.5f),
                              IM_COL32(90, 240, 140, 255), dimStr);
        }

        // Door leaf and swing arc, on the side the leaf mesh opens to
        if (obj.primitiveType == PrimitiveType::ArchDoor && isEditableBim(obj))
        {
            const DoorSwing swing = doorSwing(obj.params);
            auto lifted = [&](utils::math::Vec3f p)
            {
                p.y = 0.01f;
                return model * p;
            };
            std::vector<ImVec2> arcScreenPts;
            for (int a = 0; a <= 16; ++a)
            {
                ImVec2 pt;
                if (projectToScreen(lifted(swing.tip(swing.angle * static_cast<float>(a) / 16.0f)),
                                    &pt))
                    arcScreenPts.push_back(pt);
            }
            const ImU32 swingCol = IM_COL32(255, 80, 80, 255);
            drawList->AddPolyline(arcScreenPts.data(), static_cast<int>(arcScreenPts.size()),
                                  swingCol, false, dp(0.7f));
            ImVec2 hinge;
            ImVec2 tip;
            if (projectToScreen(lifted({swing.hingeX, 0.0f, 0.0f}), &hinge) &&
                projectToScreen(lifted(swing.tip(swing.angle)), &tip))
                drawList->AddLine(hinge, tip, swingCol, dp(1.0f));
        }

        // Window symbol for ArchWindow: jambs across the wall and a glazing line, at the offset
        if (obj.primitiveType == PrimitiveType::ArchWindow)
        {
            const float x0 = obj.params.windowOffset - obj.params.windowWidth * 0.5f;
            const float x1 = obj.params.windowOffset + obj.params.windowWidth * 0.5f;
            const ImU32 glazCol = IM_COL32(120, 220, 255, 255);
            auto line = [&](float ax, float az, float bx, float bz)
            {
                ImVec2 a;
                ImVec2 b;
                if (projectToScreen(model * utils::math::Vec3f{ax, 0.01f, az}, &a) &&
                    projectToScreen(model * utils::math::Vec3f{bx, 0.01f, bz}, &b))
                    drawList->AddLine(a, b, glazCol, dp(0.7f));
            };
            line(x0, -ht, x0, ht);
            line(x1, -ht, x1, ht);
            line(x0, 0.0f, x1, 0.0f);
        }

        // Layer Badge
        const char* layerBadge = "A-WALL";
        if (obj.primitiveType == PrimitiveType::ArchDoor)
            layerBadge = "A-DOOR";
        else if (obj.primitiveType == PrimitiveType::ArchWindow)
            layerBadge = "A-WIND";
        else if (obj.primitiveType == PrimitiveType::ArchStair)
            layerBadge = "A-STAIR";
        else if (obj.primitiveType == PrimitiveType::ArchRoof)
            layerBadge = "A-ROOF";

        const ImVec2 badgeSize = ImGui::CalcTextSize(layerBadge);
        const float badgePad = dp(1.0f);
        drawList->AddRectFilled(ImVec2(s0.x - badgePad, s0.y - badgeSize.y - badgePad * 2.0f),
                                ImVec2(s0.x + badgeSize.x + badgePad * 2.0f, s0.y),
                                IM_COL32(20, 30, 45, 200), dp(1.0f));
        drawList->AddText(ImVec2(s0.x + badgePad, s0.y - badgeSize.y - badgePad),
                          IM_COL32(200, 220, 250, 240), layerBadge);
    }
}

}  // namespace app

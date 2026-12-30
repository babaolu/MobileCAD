// Moving the camera to show the parts: the Fit and view buttons, and fitting after a part is added
// or a file is opened

#include <algorithm>
#include <cmath>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "rendering/ViewFit.h"

namespace app
{

using utils::math::Vec3f;

// The 8 corners of the part's box in the world. Bit 0 of the index is x, bit 1 is y, bit 2 is z.
static void appendCorners(const SceneObject& obj, const utils::math::Mat4f& model,
                          std::vector<Vec3f>& out)
{
    if (obj.cpuVertices.empty())
        return;
    for (int i = 0; i < 8; ++i)
        out.push_back(model * Vec3f((i & 1) ? obj.aabbMax.x : obj.aabbMin.x,
                                    (i & 2) ? obj.aabbMax.y : obj.aabbMin.y,
                                    (i & 4) ? obj.aabbMax.z : obj.aabbMin.z));
}

// Where Pattern and Mirror would put the copies: Fit shows these too
void CADApp::appendPreviewCorners(std::vector<Vec3f>& out)
{
    if (!toolPreviewVisible() || m_tools.tool > 1)
        return;
    const SceneObject& part = m_objects[static_cast<size_t>(m_selectedIndex)];
    for (const auto& place : toolPreview().places)
        appendCorners(part, place, out);
}

// After an edit: shows a preview or a part that has grown out of the view
void CADApp::watchEditedPart()
{
    if (ImGui::IsAnyItemActive() || m_sheet != SheetState::Half || m_tab != UiTab::Edit ||
        m_selectedIndex < 0 || m_selectedIndex >= static_cast<int>(m_objects.size()))
        return;
    const size_t index = static_cast<size_t>(m_selectedIndex);

    const ToolSettings& t = m_tools;
    std::vector<float> settings;
    if (toolPreviewVisible() && t.tool == 0)
        settings = {0.0f,
                    float(t.patternKind),
                    float(t.count),
                    t.spacing.x,
                    t.spacing.y,
                    t.spacing.z,
                    float(t.count2),
                    t.spacing2.x,
                    t.spacing2.y,
                    t.spacing2.z,
                    float(t.circleCount),
                    t.circleAngle,
                    float(t.circleAxis),
                    t.circleCentre.x,
                    t.circleCentre.y,
                    t.circleCentre.z};
    else if (toolPreviewVisible() && t.tool == 1)
        settings = {1.0f, float(t.mirrorAxis), t.mirrorPosition};
    if (settings != m_watchedSettings)
    {
        m_watchedSettings = settings;
        if (!settings.empty())
            requestFitIfHidden(index);
    }

    // Only a large change counts, so that a close look at a detail stays while its size is stepped
    std::vector<Vec3f> corners;
    appendCorners(m_objects[index], m_objects[index].getModelMatrix(), corners);
    const float size = corners.empty() ? 0.0f : (corners[7] - corners[0]).length();
    const bool samePart = m_watchedPart == m_objects[index].name;
    if (samePart && size > m_watchedSize * 1.25f)
        requestFitIfHidden(index);
    if (!samePart || size < m_watchedSize || size > m_watchedSize * 1.25f)
        m_watchedSize = size;
    m_watchedPart = m_objects[index].name;
}

void CADApp::requestView(ViewDirection direction)
{
    m_fitRequest = FitRequest::Always;
    m_fitDirection = direction;
    m_fitDelay = 0;
}

void CADApp::requestFitIfHidden(size_t firstPart)
{
    m_fitRequest = FitRequest::IfHidden;
    m_fitDirection = ViewDirection::Current;
    m_fitFirstPart = firstPart;
    m_fitDelay = 2;  // frames until the sheet and the mode bar have their new place
}

void CADApp::stopCameraMove()
{
    if (m_cameraMoveTo)
        LOGI("fit: stopped after %.0f ms", m_cameraMoveTime * 1000.0f);
    m_cameraMoveTo.reset();
    m_fitRequest = FitRequest::None;
}

// Height covered above the bottom bar once the sheet has stopped moving. A full sheet hides the
// model anyway, so it counts as half open.
float CADApp::settledCoveredHeight(const ShellLayout& l) const
{
    return std::min(m_sheetDragging ? m_sheetH : sheetTargetHeight(l), l.halfH) + m_modeBarH;
}

rendering::Camera CADApp::settledCamera() const
{
    return m_cameraMoveTo ? *m_cameraMoveTo : m_camera;
}

void CADApp::updateCamera(const ShellLayout& l)
{
    watchEditedPart();
    if (m_fitRequest != FitRequest::None && m_fitDelay-- <= 0)
    {
        const bool always = m_fitRequest == FitRequest::Always;
        m_fitRequest = FitRequest::None;
        if (always || !partsFullyVisible(l, m_fitFirstPart) || sceneLooksTiny())
            startFit(l);
    }
    if (!m_cameraMoveTo)
        return;

    constexpr float kMoveSeconds = 0.2f;
    m_cameraMoveTime += std::min(ImGui::GetIO().DeltaTime, 0.05f);
    const float t = m_cameraMoveTime / kMoveSeconds;
    if (t >= 1.0f)
    {
        m_camera = *m_cameraMoveTo;
        m_cameraMoveTo.reset();
        return;
    }
    const float s = t * t * (3.0f - 2.0f * t);
    const rendering::Camera& a = m_cameraMoveFrom;
    const rendering::Camera& b = *m_cameraMoveTo;
    constexpr float kTurn = 6.28318530718f;
    m_camera.m_yaw = a.m_yaw + std::remainder(b.m_yaw - a.m_yaw, kTurn) * s;  // the short way
    m_camera.m_pitch = a.m_pitch + (b.m_pitch - a.m_pitch) * s;
    m_camera.m_target = a.m_target + (b.m_target - a.m_target) * s;
    m_camera.m_distance = a.m_distance * std::pow(b.m_distance / a.m_distance, s);
}

void CADApp::startFit(const ShellLayout& l)
{
    rendering::Camera to = settledCamera();
    switch (m_fitDirection)
    {
    case ViewDirection::Current:
        break;
    case ViewDirection::Iso:
        to.setViewIso();
        break;
    case ViewDirection::Top:
        to.setViewTop();
        break;
    case ViewDirection::Front:
        to.setViewFront();
        break;
    case ViewDirection::Right:
        to.setViewRight();
        break;
    }

    std::vector<Vec3f> points;
    for (const auto& obj : m_objects)
        appendCorners(obj, obj.getModelMatrix(), points);
    appendPreviewCorners(points);
    if (m_mode == ToolMode::Sketch)
        points.insert(points.end(), m_sketchPoints.begin(), m_sketchPoints.end());

    if (points.empty())
    {
        const rendering::Camera start;
        to.m_target = rendering::Camera::defaultTarget();
        to.m_distance = start.m_distance;
    }
    else
    {
        // The target is drawn in the middle of the free area (see updateViewShift)
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        const float bottom = l.bottomBarTop - settledCoveredHeight(l);
        const ImVec2 origin(screen.x * 0.5f, (l.topBarBottom + bottom) * 0.5f);
        const float slope = std::tan(to.m_fovY * 0.5f) / (screen.y * 0.5f);  // per px
        const float margin = dp(16.0f);
        auto fitInto = [&](ImVec2 min, ImVec2 max)
        {
            return rendering::fitCamera(
                to, points,
                {(min.x + margin - origin.x) * slope, (max.x - margin - origin.x) * slope,
                 (origin.y - max.y + margin) * slope, (origin.y - min.y - margin) * slope});
        };
        const ImVec2 areaMin(l.min.x, l.topBarBottom);
        const ImVec2 areaMax(l.max.x, bottom);
        const ViewButtons buttons = viewButtons(l, bottom);
        std::optional<rendering::Camera> best;
        if (buttons.columns == 0)
            best = fitInto(areaMin, areaMax);
        else
        {
            // Left of the compass and buttons, or below them: whichever shows the parts larger
            best = fitInto(areaMin, ImVec2(buttons.blockMin.x, areaMax.y));
            const auto below = fitInto(ImVec2(areaMin.x, buttons.blockMax.y), areaMax);
            if (below && (!best || below->m_distance < best->m_distance))
                best = below;
        }
        if (!best)
            return;  // no room at all
        to = *best;
    }

    LOGI("fit: distance %.2f, target (%.2f, %.2f, %.2f), yaw %.3f, pitch %.3f", to.m_distance,
         to.m_target.x, to.m_target.y, to.m_target.z, to.m_yaw, to.m_pitch);
    m_cameraMoveFrom = m_camera;
    m_cameraMoveTo = to;
    m_cameraMoveTime = 0.0f;
}

// Whether all parts together are only a speck, as after a city was replaced by a mug
bool CADApp::sceneLooksTiny()
{
    std::vector<Vec3f> points;
    for (const auto& obj : m_objects)
        appendCorners(obj, obj.getModelMatrix(), points);
    appendPreviewCorners(points);
    if (points.empty())
        return false;
    const rendering::Camera camera = settledCamera();
    float farthest = 0.0f;
    for (const Vec3f& p : points)
        farthest = std::max(farthest, (p - points[0]).length());
    return farthest < camera.m_distance * 0.1f;
}

// Whether the parts from `first` on are inside the free area and not behind the compass or the view
// buttons, once everything has stopped moving
bool CADApp::partsFullyVisible(const ShellLayout& l, size_t first)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.x <= 0.0f || screen.y <= 0.0f)
        return true;
    const float bottom = l.bottomBarTop - settledCoveredHeight(l);
    const float shift = (l.topBarBottom + bottom) * 0.5f - screen.y * 0.5f;
    const auto vp = settledCamera().getScreenMatrix(screen.x / screen.y, shift / screen.y);
    const ViewButtons buttons = viewButtons(l, bottom);

    std::vector<Vec3f> all;  // 8 corners per box
    for (size_t i = first; i < m_objects.size(); ++i)
        appendCorners(m_objects[i], m_objects[i].getModelMatrix(), all);
    appendPreviewCorners(all);
    for (size_t box = 0; box + 8 <= all.size(); box += 8)
    {
        const Vec3f* corners = &all[box];
        for (size_t a = 0; a < 8; ++a)
        {
            for (size_t bit = 1; bit < 8; bit <<= 1)
            {
                if (a & bit)
                    continue;
                // The box edge from corner a, in steps short enough for the buttons
                constexpr int kSteps = 24;
                for (int s = 0; s <= kSteps; ++s)
                {
                    const Vec3f p = corners[a] + (corners[a | bit] - corners[a]) *
                                                     (static_cast<float>(s) / kSteps);
                    const float w = vp(3, 0) * p.x + vp(3, 1) * p.y + vp(3, 2) * p.z + vp(3, 3);
                    if (w <= settledCamera().nearPlane())
                        return false;
                    const Vec3f ndc = vp * p;
                    const float x = (ndc.x + 1.0f) * 0.5f * screen.x;
                    const float y = (ndc.y + 1.0f) * 0.5f * screen.y;
                    if (x < l.min.x || x > l.max.x || y < l.topBarBottom || y > bottom)
                        return false;
                    if (buttons.columns > 0 && x > buttons.blockMin.x && y < buttons.blockMax.y)
                        return false;
                }
            }
        }
    }
    return true;
}

}  // namespace app

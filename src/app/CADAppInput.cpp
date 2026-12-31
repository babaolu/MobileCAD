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

void CADApp::onTouchEvent(int32_t action, int32_t pointerCount, float x0, float y0, float x1,
                          float y1)
{
    if (m_job)
        return;  // nothing can be edited while a step is running
    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        onTouchDown(x0, y0);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_DOWN)
    {
        onTouchPointerDown(pointerCount, x0, y0, x1, y1);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_UP)
    {
        onTouchUp(x0, y0);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_CANCEL)
    {
        onTouchCancel();
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_UP)
    {
        onTouchPointerUp(pointerCount, x0, y0);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_MOVE)
    {
        onTouchMove(pointerCount, x0, y0, x1, y1);
    }
}

void CADApp::onTouchDown(float x0, float y0)
{
    m_activePointers = 1;
    m_downX = x0;
    m_downY = y0;
    m_maxDragDist = 0.0f;
    m_lastTouchX = x0;
    m_lastTouchY = y0;
    m_lastPinchDist = 0.0f;
    stopCameraMove();  // the finger takes over from here
    m_cameraAtDown = m_camera;
    m_sketchAtDown = m_sketchPoints;

    if (m_mode == ToolMode::Sketch && m_sketchTool == SketchTool::Freehand)
        addFreehandPoint(x0, y0);
}

float CADApp::snapped(float v) const
{
    return m_snapStep > 0.0f ? std::round(v / m_snapStep) * m_snapStep : v;
}

// A point on the ground under the finger, once it is far enough from the last one: 10 cm, or less
// when looking at something small
void CADApp::addFreehandPoint(float x, float y)
{
    const float w = static_cast<float>(getSwapchainExtentW());
    const float h = static_cast<float>(getSwapchainExtentH());
    if (!m_swapchain || w <= 0.0f || h <= 0.0f)
        return;
    const auto ray = utils::math::Ray::screenPointToRay(x, y, w, h, screenMatrix());
    if (std::abs(ray.dir.y) <= 1e-4f)
        return;
    const float t = -ray.origin.y / ray.dir.y;
    if (t <= 0.0f)
        return;
    const utils::math::Vec3f hit{ray.origin.x + t * ray.dir.x, 0.005f,
                                 ray.origin.z + t * ray.dir.z};
    const float spacing = std::min(0.10f, m_camera.m_distance * 0.02f);
    if (!m_sketchPoints.empty() &&
        std::hypot(hit.x - m_sketchPoints.back().x, hit.z - m_sketchPoints.back().z) < spacing)
        return;
    m_sketchPoints.push_back(hit);
    rebuildSketchMesh();
}

void CADApp::onTouchPointerDown(int32_t pointerCount, float x0, float y0, float x1, float y1)
{
    m_activePointers = pointerCount;
    m_lastTouchX = x0;
    m_lastTouchY = y0;
    if (pointerCount >= 2)
    {
        m_lastPinchDist = std::hypot(x1 - x0, y1 - y0);
        m_lastMidX = (x0 + x1) * 0.5f;
        m_lastMidY = (y0 + y1) * 0.5f;
    }
}

void CADApp::onTouchUp(float x0, float y0)
{
    // 3D Ray-Picking / 2D Sketch Tap on clean tap (< 12.0f movement)
    if (m_activePointers == 1 && m_maxDragDist < 12.0f && m_swapchain)
    {
        float screenW = static_cast<float>(getSwapchainExtentW());
        float screenH = static_cast<float>(getSwapchainExtentH());
        if (screenW > 0.0f && screenH > 0.0f)
        {
            const auto viewProj = screenMatrix();
            auto ray = utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);

            dispatchTap(ray, x0, y0);
        }
    }
    m_activePointers = 0;
    m_lastPinchDist = 0.0f;
    m_maxDragDist = 0.0f;
}

void CADApp::dispatchTap(const utils::math::Ray& ray, float x0, float y0)
{
    switch (m_mode)
    {
    case ToolMode::Measure:
        tapMeasure(ray);
        break;
    case ToolMode::WallChain:
        tapWallChain(ray);
        break;
    case ToolMode::Sketch:
        tapSketch(ray);
        break;
    case ToolMode::PickFace:
        tapPickSurface(ray);
        break;
    case ToolMode::Select:
        tapSelect(ray, x0, y0);
        break;
    }
}

// A cancelled touch does nothing: a back swipe reaches the canvas first and has already turned the
// view, or drawn a freehand line, by the time the system takes it over
void CADApp::onTouchCancel()
{
    if (m_cameraAtDown)
        m_camera = *m_cameraAtDown;
    if (m_cameraAtDown && m_mode == ToolMode::Sketch && m_sketchTool == SketchTool::Freehand)
    {
        m_sketchPoints = m_sketchAtDown;
        rebuildSketchMesh();
    }
    m_cameraAtDown.reset();
    m_activePointers = 0;
    m_lastPinchDist = 0.0f;
    m_maxDragDist = 0.0f;
}

void CADApp::onTouchPointerUp(int32_t pointerCount, float x0, float y0)
{
    m_activePointers = std::max(0, pointerCount - 1);
    m_lastTouchX = x0;
    m_lastTouchY = y0;
    m_lastPinchDist = 0.0f;
}

void CADApp::onTouchMove(int32_t pointerCount, float x0, float y0, float x1, float y1)
{
    if (pointerCount == 1)
    {
        float drag = std::hypot(x0 - m_downX, y0 - m_downY);
        m_maxDragDist = std::max(m_maxDragDist, drag);

        if (m_mode == ToolMode::Sketch && m_sketchTool == SketchTool::Freehand)
        {
            addFreehandPoint(x0, y0);
            m_lastTouchX = x0;
            m_lastTouchY = y0;
            return;
        }

        float dx = x0 - m_lastTouchX;
        float dy = y0 - m_lastTouchY;
        m_camera.orbit(dx, dy);
        m_lastTouchX = x0;
        m_lastTouchY = y0;
    }
    else if (pointerCount >= 2)
    {
        m_maxDragDist = 999.0f;  // Multi-touch gestures are never single-tap selections
        float dist = std::hypot(x1 - x0, y1 - y0);
        float midX = (x0 + x1) * 0.5f;
        float midY = (y0 + y1) * 0.5f;

        if (m_lastPinchDist > 10.0f && dist > 10.0f)
        {
            m_camera.zoom(m_lastPinchDist / dist);
            m_camera.pan(midX - m_lastMidX, midY - m_lastMidY,
                         static_cast<float>(getSwapchainExtentH()));
        }

        m_lastPinchDist = dist;
        m_lastMidX = midX;
        m_lastMidY = midY;
        m_lastTouchX = x0;
        m_lastTouchY = y0;
    }
}

void CADApp::tapMeasure(const utils::math::Ray& ray)
{
    bool hitSurface = false;
    float closestDist = 1e30f;
    utils::math::Vec3f bestWorldHit{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f hitTriVerts[3];
    bool hasHitTriangle = false;

    for (const auto& obj : m_objects)
    {
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        auto model = obj.getModelMatrix();
        auto invModel = model.inverted();

        utils::math::Ray localRay;
        localRay.origin = invModel * ray.origin;
        localRay.dir = invModel.transformDirection(ray.dir).normalized();

        float tAABB = 0.0f;
        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax, tAABB))
            continue;

        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
        {
            uint32_t i0 = obj.cpuIndices[ti];
            uint32_t i1 = obj.cpuIndices[ti + 1];
            uint32_t i2 = obj.cpuIndices[ti + 2];

            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                i2 >= obj.cpuVertices.size())
                continue;

            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0], obj.cpuVertices[i0].position[1],
                                   obj.cpuVertices[i0].position[2]};
            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0], obj.cpuVertices[i1].position[1],
                                   obj.cpuVertices[i1].position[2]};
            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0], obj.cpuVertices[i2].position[1],
                                   obj.cpuVertices[i2].position[2]};

            float tTri = 0.0f;
            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
            {
                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                utils::math::Vec3f worldHit = model * localHit;
                float dist = (worldHit - ray.origin).length();
                if (dist < closestDist)
                {
                    closestDist = dist;
                    bestWorldHit = worldHit;
                    hitSurface = true;
                    hasHitTriangle = true;
                    hitTriVerts[0] = model * lv0;
                    hitTriVerts[1] = model * lv1;
                    hitTriVerts[2] = model * lv2;
                }
            }
        }
    }

    if (hitSurface && hasHitTriangle && m_measureSnapVertex)
    {
        float bestSnapDist = std::min(0.18f, m_camera.m_distance * 0.03f);
        for (int vi = 0; vi < 3; ++vi)
        {
            float d = (hitTriVerts[vi] - bestWorldHit).length();
            if (d < bestSnapDist)
            {
                bestSnapDist = d;
                bestWorldHit = hitTriVerts[vi];
            }
        }
    }

    if (!hitSurface)
    {
        // Fallback to ground plane Y = 0
        if (std::abs(ray.dir.y) > 1e-4f)
        {
            float t = -ray.origin.y / ray.dir.y;
            if (t > 0.0f)
            {
                bestWorldHit = {ray.origin.x + t * ray.dir.x, 0.0f, ray.origin.z + t * ray.dir.z};
                bestWorldHit.x = snapped(bestWorldHit.x);
                bestWorldHit.z = snapped(bestWorldHit.z);
                hitSurface = true;
            }
        }
    }

    if (hitSurface)
    {
        if (m_measurePointCount == 0 || m_measurePointCount == 2)
        {
            m_measurePtA = bestWorldHit;
            m_measurePointCount = 1;
            LOGI("3D Caliper: Placed Point A at (%.3f, %.3f, %.3f)", m_measurePtA.x, m_measurePtA.y,
                 m_measurePtA.z);
        }
        else if (m_measurePointCount == 1)
        {
            m_measurePtB = bestWorldHit;
            m_measurePointCount = 2;
            float dist = (m_measurePtB - m_measurePtA).length();
            LOGI(
                "3D Caliper: Placed Point B at (%.3f, %.3f, %.3f), Distance L = "
                "%.3f",
                m_measurePtB.x, m_measurePtB.y, m_measurePtB.z, dist);
        }
    }
}

void CADApp::tapWallChain(const utils::math::Ray& ray)
{
    // Intersect with ground plane Y = 0 to place wall chain points
    if (std::abs(ray.dir.y) > 1e-4f)
    {
        float t = -ray.origin.y / ray.dir.y;
        if (t > 0.0f)
        {
            float hitX = ray.origin.x + t * ray.dir.x;
            float hitZ = ray.origin.z + t * ray.dir.z;
            hitX = snapped(hitX);
            hitZ = snapped(hitZ);
            addWallChainPoint({hitX, 0.0f, hitZ});
        }
    }
}

void CADApp::tapSketch(const utils::math::Ray& ray)
{
    // Intersect with ground plane Y = 0
    if (std::abs(ray.dir.y) > 1e-4f)
    {
        float t = -ray.origin.y / ray.dir.y;
        if (t > 0.0f)
        {
            float hitX = ray.origin.x + t * ray.dir.x;
            float hitZ = ray.origin.z + t * ray.dir.z;
            hitX = snapped(hitX);
            hitZ = snapped(hitZ);

            switch (m_sketchTool)
            {
            case SketchTool::Polyline:
            case SketchTool::SmoothCurve:
                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                rebuildSketchMesh();
                LOGI("Sketch tap -> placed point (%.2f, 0.005, %.2f) [%zu pts]", hitX, hitZ,
                     m_sketchPoints.size());
                break;
            case SketchTool::Freehand:
                break;  // drawn as the finger moves
            default:
                stampSketchShape(hitX, hitZ);
                break;
            }
        }
    }
}

void CADApp::tapPickSurface(const utils::math::Ray& ray)
{
    int hitObjIndex = -1;
    int hitSurfaceId = -1;
    float closestDist = 1e30f;

    for (size_t oi = 0; oi < m_objects.size(); ++oi)
    {
        const auto& obj = m_objects[oi];
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        auto model = obj.getModelMatrix();
        auto invModel = model.inverted();

        utils::math::Ray localRay;
        localRay.origin = invModel * ray.origin;
        localRay.dir = invModel.transformDirection(ray.dir).normalized();

        float tAABB = 0.0f;
        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax, tAABB))
            continue;

        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
        {
            uint32_t i0 = obj.cpuIndices[ti];
            uint32_t i1 = obj.cpuIndices[ti + 1];
            uint32_t i2 = obj.cpuIndices[ti + 2];
            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                i2 >= obj.cpuVertices.size())
                continue;

            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0], obj.cpuVertices[i0].position[1],
                                   obj.cpuVertices[i0].position[2]};
            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0], obj.cpuVertices[i1].position[1],
                                   obj.cpuVertices[i1].position[2]};
            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0], obj.cpuVertices[i2].position[1],
                                   obj.cpuVertices[i2].position[2]};

            float tTri = 0.0f;
            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
            {
                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                utils::math::Vec3f worldHit = model * localHit;
                float dist = (worldHit - ray.origin).length();
                if (dist < closestDist)
                {
                    closestDist = dist;
                    hitObjIndex = static_cast<int>(oi);
                    hitSurfaceId = static_cast<int>(std::round(obj.cpuVertices[i0].pbr[2]));
                }
            }
        }
    }

    if (hitObjIndex >= 0)
    {
        m_selectedIndex = hitObjIndex;
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            m_objects[i].isSelected = (static_cast<int>(i) == hitObjIndex);
        }
        m_objects[hitObjIndex].selectedSurfaceId = hitSurfaceId;
        m_objects[hitObjIndex].ensureSurfaceMaterials();
        LOGI("Picked Surface #%d on object %s", hitSurfaceId, m_objects[hitObjIndex].name.c_str());
    }
}

void CADApp::tapSelect(const utils::math::Ray& ray, float x0, float y0)
{
    int closestIndex = -1;
    float minHit = 1e30f;

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const auto& obj = m_objects[i];
        auto model = obj.getModelMatrix();
        auto invModel = model.inverted();

        utils::math::Ray localRay;
        localRay.origin = invModel * ray.origin;
        localRay.dir = invModel.transformDirection(ray.dir).normalized();

        float tHit = 0.0f;
        if (utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax, tHit))
        {
            auto hitLocal = localRay.origin + localRay.dir * tHit;
            auto hitWorld = model * hitLocal;
            float hitDist = (hitWorld - ray.origin).length();

            if (hitDist < minHit)
            {
                minHit = hitDist;
                closestIndex = static_cast<int>(i);
            }
        }
    }

    if (closestIndex >= 0)
    {
        if (m_multiSelectTapMode)
        {
            m_objects[closestIndex].isSelected = !m_objects[closestIndex].isSelected;
            m_selectedIndex = closestIndex;
        }
        else
        {
            for (auto& obj : m_objects)
            {
                obj.isSelected = false;
            }
            m_objects[closestIndex].isSelected = true;
            m_selectedIndex = closestIndex;
        }
    }
    else
    {
        if (!m_multiSelectTapMode)
        {
            for (auto& obj : m_objects)
            {
                obj.isSelected = false;
            }
            m_selectedIndex = -1;
        }
    }

    LOGI("Ray-picking tap at (%.1f, %.1f): selected object %d (%s)", x0, y0, m_selectedIndex,
         (m_selectedIndex >= 0 ? m_objects[m_selectedIndex].name.c_str() : "None / Background"));
}

}  // namespace app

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
#include "scene/BimRules.h"
#include "scene/PartBuilder.h"
#include "utils/math/Mat4.h"

namespace app
{

void CADApp::initSceneGeometry()
{
    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    // 1. Grid & XYZ Axes (m_gridMesh, LINE_LIST)
    std::vector<Vertex> gridVertices;
    const float gridMin = -5.0f;
    const float gridMax = 5.0f;
    const float step = 0.5f;
    const float slateGray[3] = {0.32f, 0.38f, 0.48f};
    const float red[3] = {0.95f, 0.25f, 0.25f};
    const float green[3] = {0.25f, 0.90f, 0.35f};
    const float blue[3] = {0.25f, 0.55f, 1.0f};

    // Lines parallel to Z (varying Z at constant X)
    for (float x = gridMin; x <= gridMax + 0.001f; x += step)
    {
        if (std::abs(x) < 0.001f)
        {
            // Negative Z: slate gray
            gridVertices.push_back({{0.0f, 0.0f, gridMin},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{0.0f, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            // Positive Z axis (+Z): bright CAD Blue
            gridVertices.push_back(
                {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {blue[0], blue[1], blue[2]}});
            gridVertices.push_back(
                {{0.0f, 0.0f, gridMax}, {0.0f, 0.0f, 0.0f}, {blue[0], blue[1], blue[2]}});
        }
        else
        {
            gridVertices.push_back({{x, 0.0f, gridMin},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{x, 0.0f, gridMax},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
        }
    }

    // Lines parallel to X (varying X at constant Z)
    for (float z = gridMin; z <= gridMax + 0.001f; z += step)
    {
        if (std::abs(z) < 0.001f)
        {
            // Negative X: slate gray
            gridVertices.push_back({{gridMin, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{0.0f, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            // Positive X axis (+X): bright CAD Red
            gridVertices.push_back(
                {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {red[0], red[1], red[2]}});
            gridVertices.push_back(
                {{gridMax, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {red[0], red[1], red[2]}});
        }
        else
        {
            gridVertices.push_back({{gridMin, 0.0f, z},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{gridMax, 0.0f, z},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
        }
    }

    // Vertical +Y axis (0 to +2.5, bright CAD Green)
    gridVertices.push_back(
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {green[0], green[1], green[2]}});
    gridVertices.push_back(
        {{0.0f, 2.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {green[0], green[1], green[2]}});

    m_gridMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, gridVertices);

    // 2. Initial multi-object scene setup: create Part_1
    m_objects.clear();
    SceneObject initialObj;
    initialObj.name = "Part_1";
    initialObj.primitiveType = PrimitiveType::Box;
    initialObj.isSelected = true;
    initialObj.isNegative = false;
    m_objects.push_back(std::move(initialObj));
    m_selectedIndex = 0;
    rebuildObjectGeometry(0);
    m_dirty = false;  // a fresh default scene has nothing to save
}

void CADApp::reportBimAdjustment(const SceneObject& obj, const std::vector<std::string>& notes)
{
    std::string msg = "Adjusted: ";
    for (size_t i = 0; i < notes.size(); ++i)
        msg += (i ? ", " : "") + notes[i];
    const bool wall = obj.primitiveType == PrimitiveType::ArchWall ||
                      obj.primitiveType == PrimitiveType::ArchDoor ||
                      obj.primitiveType == PrimitiveType::ArchWindow;
    msg += wall ? " to fit the wall" : " to stay in range";
    m_bimAdjustNote = msg;
    m_bimAdjustTime = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    LOGI("bim: %s (%s)", msg.c_str(), obj.name.c_str());
}

bool CADApp::rebuildObjectGeometry(size_t index)
{
    if (index >= m_objects.size())
        return false;
    m_dirty = true;
    auto& obj = m_objects[index];

    // BIM parameters always go through the shared rules before building (UI edits, loads,
    // chain walls); a change is reported once in the inspector
    if (isEditableBim(obj))
    {
        std::vector<std::string> notes;
        if (clampBimParams(obj.primitiveType, obj.params, &notes))
            reportBimAdjustment(obj, notes);
    }

    if (isSlowToBuild(obj) && obj.builtParams)
    {
        // Until the worker is done the part stays as it was, values included
        auto part = std::make_shared<SceneObject>(static_cast<const PartData&>(obj));
        part->builtParams = obj.builtParams;
        obj.params = *obj.builtParams;
        const std::string name = obj.name;
        startJob(
            "Updating " + name,
            [part](const geometry::ops::Context& ctx)
            {
                JobResult out;
                const BuildOutcome built = buildPart(*part, ctx);
                out.error = built.error;
                out.cancelled = built.cancelled;
                if (built.ok())
                    out.parts.push_back(std::move(*part));
                return out;
            },
            [this, index](JobResult& r)
            {
                if (index < m_objects.size())
                    m_objects[index] = std::move(r.parts.front());
            },
            [this] { dropUnusedUndoState(); });
        return true;
    }

    const BuildOutcome built = buildPart(obj);
    if (!built.ok())
    {
        LOGE("rebuild: %s: %s", obj.name.c_str(), built.error.c_str());
        if (obj.builtParams)
        {
            // Back to the last values that work, so that values and mesh always agree
            obj.params = *obj.builtParams;
            dropUnusedUndoState();
        }
        if (ImGui::GetCurrentContext())
            showToast(built.error, true);
        return false;
    }
    uploadPart(obj);
    return true;
}

void CADApp::applySurfaceMaterial(SceneObject& obj, int targetSurfaceId, const SurfaceMaterial& mat)
{
    m_dirty = true;
    obj.ensureSurfaceMaterials();

    if (targetSurfaceId < 0)
    {
        obj.materialPreset = mat.preset;
        obj.materialColor = mat.color;
        obj.metallic = mat.metallic;
        obj.roughness = mat.roughness;

        for (auto& sm : obj.surfaceMaterials)
        {
            sm = mat;
        }

        for (auto& v : obj.cpuVertices)
        {
            if (mat.preset != 0)
            {
                v.color[0] = mat.color.x;
                v.color[1] = mat.color.y;
                v.color[2] = mat.color.z;
            }
            v.pbr[0] = mat.metallic;
            v.pbr[1] = mat.roughness;
        }
    }
    else
    {
        if (targetSurfaceId < static_cast<int>(obj.surfaceMaterials.size()))
        {
            obj.surfaceMaterials[targetSurfaceId] = mat;
        }

        for (auto& v : obj.cpuVertices)
        {
            int sid = static_cast<int>(std::round(v.pbr[2]));
            if (sid == targetSurfaceId)
            {
                if (mat.preset != 0)
                {
                    v.color[0] = mat.color.x;
                    v.color[1] = mat.color.y;
                    v.color[2] = mat.color.z;
                }
                v.pbr[0] = mat.metallic;
                v.pbr[1] = mat.roughness;
            }
        }
    }

    if (m_vkContext && !obj.cpuVertices.empty())
    {
        auto device = m_vkContext->getDevice();
        auto physDevice = m_vkContext->getPhysicalDevice();
        obj.solidMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, obj.cpuVertices,
                                                                obj.cpuIndices);
    }
}

void CADApp::rebuildGeometry()
{
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        rebuildObjectGeometry(i);
    }
}

void CADApp::rebuildSketchMesh()
{
    m_dirty = true;  // every sketch point add/undo/clear lands here
    // Outlines kept for a sweep or loft stay in view
    std::vector<rendering::Vertex> lineVerts;
    const auto addLine =
        [&lineVerts](const utils::math::Vec3f& a, const utils::math::Vec3f& b, const float(&c)[3])
    {
        for (const auto& p : {a, b})
            lineVerts.push_back({{p.x, 0.006f, p.z}, {0.0f, 0.0f, 0.0f}, {c[0], c[1], c[2]}});
    };
    const int kind = static_cast<int>(m_makeKind) - 1;
    const bool sweep = m_makeKind == MakeKind::Sweep;
    if (kind > 0)
    {
        static constexpr float kFirst[3] = {0.35f, 0.90f, 0.45f};
        static constexpr float kSecond[3] = {1.0f, 0.60f, 0.30f};
        const auto addKept =
            [&](const std::vector<utils::math::Vec3f>& pts, bool closed, const float(&c)[3])
        {
            for (size_t i = 0; i + (closed ? 0 : 1) < pts.size(); ++i)
                addLine(pts[i], pts[(i + 1) % pts.size()], c);
        };
        addKept(m_keptFirst[kind], !sweep || m_newShape.pathClosed, kFirst);
        addKept(m_keptSecond[kind], true, kSecond);
    }
    if (m_sketchPoints.empty() && lineVerts.empty())
    {
        m_sketchLineMesh.reset();
        return;
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    size_t n = m_sketchPoints.size();

    // 1. Draw small cross marker at each sketch vertex
    const float crossColor[3] = {1.0f, 1.0f, 1.0f};
    // Small outlines get small markers
    float reach = 0.0f;
    for (const auto& pt : m_sketchPoints)
        reach = std::max(
            {reach, std::abs(pt.x - m_sketchPoints[0].x), std::abs(pt.z - m_sketchPoints[0].z)});
    const float r = n > 1 ? std::clamp(reach * 0.03f, 0.0005f, 0.04f) : 0.04f;
    for (const auto& pt : m_sketchPoints)
    {
        lineVerts.push_back({{pt.x - r, 0.006f, pt.z},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x + r, 0.006f, pt.z},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x, 0.006f, pt.z - r},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x, 0.006f, pt.z + r},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
    }

    // 2. Line segments connecting consecutive points (spline interpolated for SmoothCurve)
    std::vector<utils::math::Vec3f> renderPts;
    if (m_sketchTool == SketchTool::SmoothCurve && n >= 3)
    {
        renderPts = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        renderPts = m_sketchPoints;
    }

    size_t rn = renderPts.size();
    const float cyan[3] = {0.0f, 0.95f, 1.0f};
    for (size_t i = 0; i + 1 < rn; ++i)
    {
        lineVerts.push_back({{renderPts[i].x, 0.006f, renderPts[i].z},
                             {0.0f, 0.0f, 0.0f},
                             {cyan[0], cyan[1], cyan[2]}});
        lineVerts.push_back({{renderPts[i + 1].x, 0.006f, renderPts[i + 1].z},
                             {0.0f, 0.0f, 0.0f},
                             {cyan[0], cyan[1], cyan[2]}});
    }

    // 3. Closing segment in Yellow/Green if >= 3 points
    // An open sweep path has none
    const bool openPath =
        sweep && m_newShape.sweepPath == 0 && m_keptFirst[1].empty() && !m_newShape.pathClosed;
    if (rn >= 3 && !openPath)
    {
        const float yellowGreen[3] = {1.0f, 0.90f, 0.20f};
        lineVerts.push_back({{renderPts[rn - 1].x, 0.006f, renderPts[rn - 1].z},
                             {0.0f, 0.0f, 0.0f},
                             {yellowGreen[0], yellowGreen[1], yellowGreen[2]}});
        lineVerts.push_back({{renderPts[0].x, 0.006f, renderPts[0].z},
                             {0.0f, 0.0f, 0.0f},
                             {yellowGreen[0], yellowGreen[1], yellowGreen[2]}});
    }

    m_sketchLineMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, lineVerts);
}

void CADApp::undoSketchPoint()
{
    if (!m_sketchPoints.empty())
    {
        m_sketchPoints.pop_back();
        rebuildSketchMesh();
    }
}

void CADApp::clearSketch()
{
    m_sketchPoints.clear();
    rebuildSketchMesh();
}

void CADApp::setPrimitive(PrimitiveType type)
{
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
    {
        pushUndoState();
        m_objects[m_selectedIndex].params.csgMode = 0;
        m_objects[m_selectedIndex].primitiveType = type;
        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    }
}

void CADApp::addWallChainPoint(const utils::math::Vec3f& pt)
{
    if (m_wallChainPoints.empty())
    {
        m_dirty = true;
        m_wallChainPoints.push_back(pt);
        char buf[128];
        snprintf(buf, sizeof(buf), "Wall Chain started at (%.2f, %.2f)", pt.x, pt.z);
        m_projectStatus = buf;
        LOGI("%s", buf);
        return;
    }

    utils::math::Vec3f p0 = m_wallChainPoints.back();
    utils::math::Vec3f p1 = pt;

    float dx = p1.x - p0.x;
    float dz = p1.z - p0.z;
    float spanLen = std::hypot(dx, dz);

    if (spanLen < 0.20f)
    {
        return;  // Too small to spawn wall segment
    }

    pushUndoState();

    utils::math::Vec3f mid = (p0 + p1) * 0.5f;
    // Angle in degrees in X-Z plane
    float angleRad = std::atan2(-dz, dx);
    float angleDeg = angleRad * 180.0f / 3.14159265358979323846f;

    for (auto& o : m_objects)
    {
        o.isSelected = false;
    }

    SceneObject newObj;
    newObj.name = "Wall_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::ArchWall;
    newObj.position = {mid.x, 0.0f, mid.z};
    newObj.rotationDeg = {0.0f, angleDeg, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.materialPreset = 0;
    newObj.materialColor = {0.84f, 0.83f, 0.80f};  // Masonry
    newObj.metallic = 0.10f;
    newObj.roughness = 0.80f;

    newObj.params.wallLength = spanLen;
    newObj.params.wallThickness = m_archWallThickness;
    newObj.params.wallHeight = m_archWallHeight;
    newObj.params.bimLayer = "A-WALL";

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_wallChainPoints.push_back(pt);
    requestFitIfHidden(m_objects.size() - 1);

    char buf[128];
    snprintf(buf, sizeof(buf), "Wall spawned: L=%.2f m, T=%.2f m, H=%.2f m", spanLen,
             m_archWallThickness, m_archWallHeight);
    m_projectStatus = buf;
    LOGI("%s", buf);
}

void CADApp::closeWallLoop()
{
    if (m_wallChainPoints.size() >= 3)
    {
        addWallChainPoint(m_wallChainPoints.front());
    }
}

}  // namespace app

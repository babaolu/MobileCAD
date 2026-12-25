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
#include "utils/math/Mat4.h"

namespace app
{

SurfaceMaterial getPresetMaterial(int preset, const utils::math::Vec3f& currentColor)
{
    SurfaceMaterial mat;
    mat.preset = preset;
    mat.color = currentColor;
    switch (preset)
    {
    case 0:  // Default (Multi-Face / Vertex Colors)
        mat.color = SceneObject().materialColor;
        mat.metallic = 0.15f;
        mat.roughness = 0.50f;
        break;
    case 1:  // Brushed Aluminum
        mat.color = {0.83f, 0.85f, 0.88f};
        mat.metallic = 0.85f;
        mat.roughness = 0.35f;
        break;
    case 2:  // Polished Brass / Gold
        mat.color = {0.95f, 0.78f, 0.35f};
        mat.metallic = 0.90f;
        mat.roughness = 0.20f;
        break;
    case 3:  // Anodized Blue
        mat.color = {0.15f, 0.45f, 0.90f};
        mat.metallic = 0.70f;
        mat.roughness = 0.30f;
        break;
    case 4:  // Stainless Steel
        mat.color = {0.75f, 0.76f, 0.78f};
        mat.metallic = 0.92f;
        mat.roughness = 0.25f;
        break;
    case 5:  // Matte Red ABS
        mat.color = {0.88f, 0.18f, 0.18f};
        mat.metallic = 0.05f;
        mat.roughness = 0.70f;
        break;
    case 6:  // Polished Copper
        mat.color = {0.92f, 0.55f, 0.40f};
        mat.metallic = 0.95f;
        mat.roughness = 0.18f;
        break;
    case 7:  // Titanium Gunmetal
        mat.color = {0.45f, 0.48f, 0.52f};
        mat.metallic = 0.80f;
        mat.roughness = 0.38f;
        break;
    case 8:  // Custom Color
    default:
        break;
    }
    return mat;
}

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

// True if v lies on a surface set to "Default (Multi-Face)", which keeps the geometry's own colour
static bool hasDefaultSurface(const SceneObject& obj, const rendering::Vertex& v)
{
    const size_t sid = static_cast<size_t>(std::round(v.pbr[2]));
    return sid < obj.surfaceMaterials.size() && obj.surfaceMaterials[sid].preset == 0;
}

void CADApp::rebuildObjectGeometry(size_t index)
{
    if (index >= m_objects.size())
        return;
    m_dirty = true;

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    auto& obj = m_objects[index];

    // BIM parameters always go through the shared rules before building (UI edits, loads,
    // chain walls); a change is reported once in the inspector
    if (isEditableBim(obj))
    {
        std::vector<std::string> notes;
        if (clampBimParams(obj.primitiveType, obj.params, &notes))
            reportBimAdjustment(obj, notes);
    }

    geometry::Primitives::MeshData data;
    if (obj.params.csgMode == 0)
    {
        switch (obj.primitiveType)
        {
        case PrimitiveType::Box:
            data = geometry::Primitives::createBox(obj.params.width, obj.params.height,
                                                   obj.params.depth);
            obj.localManifold = manifold::Manifold::Cube(
                                    {obj.params.width, obj.params.height, obj.params.depth}, true)
                                    .Translate({0.0, obj.params.height * 0.5, 0.0});
            break;
        case PrimitiveType::Cylinder:
            data = geometry::Primitives::createCylinder(obj.params.radius, obj.params.height,
                                                        static_cast<uint32_t>(obj.params.segments));
            obj.localManifold =
                manifold::Manifold::Cylinder(obj.params.height, obj.params.radius,
                                             obj.params.radius, obj.params.segments, false)
                    .Rotate(-90.0, 0.0, 0.0);
            break;
        case PrimitiveType::Sphere:
            data = geometry::Primitives::createSphere(
                obj.params.radius, static_cast<uint32_t>(obj.params.segments * 3 / 4),
                static_cast<uint32_t>(obj.params.segments));
            obj.localManifold = manifold::Manifold::Sphere(obj.params.radius, obj.params.segments)
                                    .Translate({0.0, obj.params.radius, 0.0});
            break;
        case PrimitiveType::Extrude:
            data = geometry::Primitives::createExtrudedPolygon(
                obj.sketchPoints, obj.params.height, obj.params.bevelWidth,
                obj.params.bevelSegments, &obj.localManifold);
            if (obj.localManifold.IsEmpty() && obj.sketchPoints.size() >= 3)
            {
                manifold::SimplePolygon poly;
                poly.reserve(obj.sketchPoints.size());
                for (const auto& pt : obj.sketchPoints)
                {
                    poly.push_back({pt.x, -pt.z});
                }
                manifold::Polygons polys = {poly};
                obj.localManifold =
                    manifold::Manifold::Extrude(polys, obj.params.height).Rotate(-90.0, 0.0, 0.0);
            }
            break;
        case PrimitiveType::Revolve:
            if (obj.sketchPoints.size() < 3)
            {
                obj.sketchPoints = {{-0.4f, 0.0f, -0.6f},
                                    {0.4f, 0.0f, -0.6f},
                                    {0.4f, 0.0f, 0.6f},
                                    {-0.4f, 0.0f, 0.6f}};
            }
            data = geometry::Primitives::createRevolvedPolygon(
                obj.sketchPoints, obj.params.revolveAngle, obj.params.revolveSegments,
                obj.params.revolveOffset, &obj.localManifold);
            break;
        case PrimitiveType::ArchWall:
            data = geometry::Primitives::createArchWall(obj.params.wallLength,
                                                        obj.params.wallThickness,
                                                        obj.params.wallHeight, &obj.localManifold);
            break;
        case PrimitiveType::ArchDoor:
            data = geometry::Primitives::createArchWallWithDoor(
                obj.params.wallLength, obj.params.wallThickness, obj.params.wallHeight,
                obj.params.doorWidth, obj.params.doorHeight, obj.params.doorSwingAngle,
                obj.params.doorOffset, obj.params.openingFrameWidth, &obj.localManifold);
            break;
        case PrimitiveType::ArchWindow:
            data = geometry::Primitives::createArchWallWithWindow(
                obj.params.wallLength, obj.params.wallThickness, obj.params.wallHeight,
                obj.params.windowWidth, obj.params.windowHeight, obj.params.windowSillHeight,
                obj.params.windowOffset, obj.params.openingFrameWidth, &obj.localManifold);
            break;
        case PrimitiveType::ArchStair:
            data = geometry::Primitives::createArchStaircase(
                obj.params.stairSteps, obj.params.stairRise, obj.params.stairRun,
                obj.params.stairWidth, &obj.localManifold);
            break;
        case PrimitiveType::ArchRoof:
            data = geometry::Primitives::createArchRoof(
                obj.params.roofWidth, obj.params.roofLength, obj.params.roofRidgeHeight,
                obj.params.roofOverhang, &obj.localManifold);
            break;
        }
    }
    else if (obj.params.csgMode == 1)
    {
        data = geometry::Primitives::createCsgDifference(obj.params.width, obj.params.height,
                                                         obj.params.depth, obj.params.holeRadius,
                                                         obj.params.segments);
        manifold::Manifold box =
            manifold::Manifold::Cube({obj.params.width, obj.params.height, obj.params.depth}, true)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        manifold::Manifold hole =
            manifold::Manifold::Cylinder(obj.params.height * 1.5, obj.params.holeRadius,
                                         obj.params.holeRadius, obj.params.segments, true)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = box - hole;
    }
    else if (obj.params.csgMode == 2)
    {
        data = geometry::Primitives::createCsgUnion(obj.params.width, obj.params.height,
                                                    obj.params.depth, obj.params.radius,
                                                    obj.params.segments);
        float baseH = obj.params.height * 0.4f;
        float bossH = obj.params.height * 0.8f;
        manifold::Manifold base =
            manifold::Manifold::Cube({obj.params.width, baseH, obj.params.depth}, true)
                .Translate({0.0, baseH * 0.5, 0.0});
        manifold::Manifold boss =
            manifold::Manifold::Cylinder(bossH, obj.params.radius, obj.params.radius,
                                         obj.params.segments, false)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, baseH * 0.5, 0.0});
        obj.localManifold = base + boss;
    }
    else if (obj.params.csgMode == 3)
    {
        data = geometry::Primitives::createCsgIntersection(obj.params.width, obj.params.height,
                                                           obj.params.depth, obj.params.radius,
                                                           obj.params.segments);
        manifold::Manifold box =
            manifold::Manifold::Cube({obj.params.width, obj.params.height, obj.params.depth}, true)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        manifold::Manifold sphere =
            manifold::Manifold::Sphere(obj.params.radius, obj.params.segments)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = box ^ sphere;
    }
    else if (obj.params.csgMode == 4)
    {
        data = geometry::Primitives::createHollowCylinder(obj.params.radius, obj.params.holeRadius,
                                                          obj.params.height, obj.params.segments);
        manifold::Manifold outer =
            manifold::Manifold::Cylinder(obj.params.height, obj.params.radius, obj.params.radius,
                                         obj.params.segments, false)
                .Rotate(-90.0, 0.0, 0.0);
        manifold::Manifold inner =
            manifold::Manifold::Cylinder(obj.params.height * 1.5, obj.params.holeRadius,
                                         obj.params.holeRadius, obj.params.segments, true)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = outer - inner;
    }
    else if (obj.params.csgMode == -1)
    {
        if (obj.localManifold.NumVert() > 0)
        {
            data = geometry::Primitives::fromManifold(obj.localManifold);
        }
        else
        {
            data = {obj.cpuVertices, obj.cpuIndices};
            // These still carry earlier paint: put the default colour under "Default" surfaces
            for (auto& v : data.first)
            {
                if (hasDefaultSurface(obj, v))
                    std::copy_n(geometry::Primitives::kDefaultMeshColor, 3, v.color);
            }
        }
    }

    if (obj.isNegative)
    {
        for (auto& v : data.first)
        {
            v.color[0] = 0.95f;
            v.color[1] = 0.35f;
            v.color[2] = 0.30f;
        }
    }
    else
    {
        if (obj.materialPreset > 0)
        {
            SurfaceMaterial sm = getPresetMaterial(obj.materialPreset, obj.materialColor);
            for (auto& v : data.first)
            {
                if (hasDefaultSurface(obj, v))
                    continue;
                v.color[0] = sm.color.x;
                v.color[1] = sm.color.y;
                v.color[2] = sm.color.z;
                v.pbr[0] = sm.metallic;
                v.pbr[1] = sm.roughness;
            }
        }

        for (auto& v : data.first)
        {
            const size_t sid = static_cast<size_t>(std::round(v.pbr[2]));
            if (sid >= obj.surfaceMaterials.size())
                continue;
            auto& sm = obj.surfaceMaterials[sid];
            if (sm.preset == 0)
            {
                sm.color = {v.color[0], v.color[1], v.color[2]};  // what the panel shows
            }
            else
            {
                v.color[0] = sm.color.x;
                v.color[1] = sm.color.y;
                v.color[2] = sm.color.z;
            }
            v.pbr[0] = sm.metallic;
            v.pbr[1] = sm.roughness;
        }
    }

    obj.cpuVertices = data.first;
    obj.cpuIndices = data.second;
    obj.ensureSurfaceMaterials();
    obj.updateAABB();

    auto wireLines = geometry::Primitives::createWireframeLines(data.first, data.second);

    obj.solidMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, data.first, data.second);
    obj.wireframeMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

    auto selectedWireLines = wireLines;
    for (auto& v : selectedWireLines)
    {
        v.color[0] = 1.0f;
        v.color[1] = 0.78f;
        v.color[2] = 0.10f;
    }
    obj.selectedWireframeMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);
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
    if (m_sketchPoints.empty())
    {
        m_sketchLineMesh.reset();
        return;
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    std::vector<rendering::Vertex> lineVerts;
    size_t n = m_sketchPoints.size();

    // 1. Draw small cross marker at each sketch vertex
    const float crossColor[3] = {1.0f, 1.0f, 1.0f};
    const float r = 0.04f;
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
    if (rn >= 3)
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
    m_sketchLineMesh.reset();
}

void CADApp::extrudeSketchToPart()
{
    if (m_sketchPoints.size() < 3 || !m_vkContext)
        return;

    pushUndoState();
    for (auto& o : m_objects)
        o.isSelected = false;

    SceneObject newObj;
    newObj.name = "Extrude_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::Extrude;
    newObj.params.height = m_extrudeHeight;
    newObj.params.bevelWidth = m_bevelWidth;
    newObj.params.bevelSegments = m_bevelSegments;

    if (m_sketchTool == SketchTool::SmoothCurve && m_sketchPoints.size() >= 3)
    {
        newObj.sketchPoints = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        newObj.sketchPoints = m_sketchPoints;
    }

    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_sketchPoints.clear();
    m_sketchLineMesh.reset();
    setMode(ToolMode::Select);

    LOGI("Extruded sketch profile to 3D Part: %s (height=%.2f, bevelWidth=%.2f, bevelSteps=%d)",
         m_objects[m_selectedIndex].name.c_str(), m_extrudeHeight, m_bevelWidth, m_bevelSegments);
}

void CADApp::revolveSketchToPart()
{
    if (m_sketchPoints.size() < 3 || !m_vkContext)
        return;

    pushUndoState();
    for (auto& o : m_objects)
        o.isSelected = false;

    SceneObject newObj;
    newObj.name = "Revolve_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::Revolve;
    newObj.params.revolveAngle = m_revolveAngle;
    newObj.params.revolveSegments = m_revolveSegments;
    newObj.params.revolveOffset = m_revolveOffset;

    if (m_sketchTool == SketchTool::SmoothCurve && m_sketchPoints.size() >= 3)
    {
        newObj.sketchPoints = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        newObj.sketchPoints = m_sketchPoints;
    }

    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_sketchPoints.clear();
    m_sketchLineMesh.reset();
    setMode(ToolMode::Select);

    LOGI("Revolved sketch profile to 3D Part: %s (angle=%.1f deg, segs=%d, offset=%.2f)",
         m_objects[m_selectedIndex].name.c_str(), m_revolveAngle, m_revolveSegments,
         m_revolveOffset);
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

// +ve parts a CSG operation consumes: the selected ones (or the active part); Subtract falls
// back to the first +ve part when nothing is selected
std::vector<size_t> CADApp::csgPositiveParts(CsgOp op) const
{
    std::vector<size_t> parts;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (!m_objects[i].isNegative &&
            (m_objects[i].isSelected || static_cast<int>(i) == m_selectedIndex))
        {
            parts.push_back(i);
        }
    }
    if (parts.empty() && op == CsgOp::Subtract)
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (!m_objects[i].isNegative)
            {
                parts.push_back(i);
                break;
            }
        }
    }
    return parts;
}

void CADApp::requestCsgOp(CsgOp op)
{
    // Only ask when the operation will actually run and bake an editable BIM part
    const std::vector<size_t> parts = csgPositiveParts(op);
    bool willRun = op == CsgOp::Union ? parts.size() >= 2 : !parts.empty();
    if (op == CsgOp::Subtract)
    {
        willRun = willRun && std::any_of(m_objects.begin(), m_objects.end(),
                                         [](const SceneObject& o) { return o.isNegative; });
    }

    std::string names;
    for (size_t i : parts)
    {
        if (!isEditableBim(m_objects[i]))
            continue;
        if (!names.empty())
            names += ", ";
        names += m_objects[i].name;
    }

    if (!willRun || names.empty())
    {
        if (op == CsgOp::Subtract)
            applyCsgSubtract();
        else
            applyUnionOrGroup();
        return;
    }
    m_pendingCsgOp = op;
    m_pendingCsgNames = names;
    m_csgConfirmNeedOpen = true;
    LOGI("csg: confirm bake of %s", names.c_str());
}

void CADApp::applyCsgSubtract()
{
    if (m_objects.empty())
    {
        m_csgStatus = "Subtract: Scene is empty";
        return;
    }

    // 1. Identify selected +ve solids
    std::vector<size_t> posIndices = csgPositiveParts(CsgOp::Subtract);

    // 2. Identify cutter -ve objects
    std::vector<size_t> negIndices;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (m_objects[i].isNegative && m_objects[i].isSelected)
        {
            negIndices.push_back(i);
        }
    }
    // If no -ve cutter was explicitly checked, treat ALL -ve objects in the scene as cutters
    if (negIndices.empty())
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (m_objects[i].isNegative)
            {
                negIndices.push_back(i);
            }
        }
    }

    if (posIndices.empty())
    {
        m_csgStatus = "Subtract: no Solid part selected";
        return;
    }
    if (negIndices.empty())
    {
        m_csgStatus = "Subtract: no Cut part in the scene";
        return;
    }

    pushUndoState();

    // 3. Union all participating cutters in world space
    manifold::Manifold combinedCutters;
    for (size_t idx : negIndices)
    {
        manifold::Manifold cutterM = m_objects[idx].getWorldManifold();
        if (combinedCutters.IsEmpty())
        {
            combinedCutters = cutterM;
        }
        else
        {
            combinedCutters += cutterM;
        }
    }

    if (combinedCutters.IsEmpty() || combinedCutters.NumVert() == 0)
    {
        m_csgStatus = "Subtract: Cutters produced empty manifold";
        return;
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    // 4. Subtract combinedCutters from each participating +ve solid
    size_t cutCount = 0;
    for (size_t idx : posIndices)
    {
        auto& posObj = m_objects[idx];
        manifold::Manifold worldM = posObj.getWorldManifold();
        manifold::Manifold cutResult = worldM - combinedCutters;

        if (cutResult.Status() == manifold::Manifold::Error::NoError && !cutResult.IsEmpty())
        {
            posObj.localManifold = cutResult;
            posObj.params.csgMode = -1;  // Baked CSG solid
            posObj.position = {0.0f, 0.0f, 0.0f};
            posObj.rotationDeg = {0.0f, 0.0f, 0.0f};
            posObj.scale = {1.0f, 1.0f, 1.0f};

            auto meshData = geometry::Primitives::fromManifold(cutResult);
            posObj.cpuVertices = std::move(meshData.first);
            posObj.cpuIndices = std::move(meshData.second);
            posObj.ensureSurfaceMaterials();
            posObj.updateAABB();

            auto wireLines =
                geometry::Primitives::createWireframeLines(posObj.cpuVertices, posObj.cpuIndices);
            posObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
                device, physDevice, posObj.cpuVertices, posObj.cpuIndices);
            posObj.wireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

            auto selectedWireLines = wireLines;
            for (auto& v : selectedWireLines)
            {
                v.color[0] = 1.0f;
                v.color[1] = 0.78f;
                v.color[2] = 0.10f;
            }
            posObj.selectedWireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

            cutCount++;
        }
    }

    // 5. Remove consumed cutter objects (descending order to preserve indices)
    std::sort(negIndices.rbegin(), negIndices.rend());
    for (size_t idx : negIndices)
    {
        if (idx < m_objects.size())
        {
            m_objects.erase(m_objects.begin() + idx);
        }
    }

    if (m_objects.empty())
    {
        m_selectedIndex = -1;
    }
    else if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    }

    char buf[128];
    snprintf(buf, sizeof(buf), "Subtracted %zu cutter(s) from %zu solid(s)", negIndices.size(),
             cutCount);
    m_csgStatus = buf;
    LOGI("%s", m_csgStatus.c_str());
}

void CADApp::applyUnionOrGroup()
{
    // Collect selected +ve objects
    std::vector<size_t> posIndices = csgPositiveParts(CsgOp::Union);

    if (posIndices.size() < 2)
    {
        m_csgStatus = "Union needs at least 2 selected Solid parts";
        return;
    }

    pushUndoState();

    // Check if any pair of selected objects touch or intersect
    bool anyTouching = false;
    for (size_t a = 0; a < posIndices.size() && !anyTouching; ++a)
    {
        for (size_t b = a + 1; b < posIndices.size(); ++b)
        {
            const auto& objA = m_objects[posIndices[a]];
            const auto& objB = m_objects[posIndices[b]];

            auto modelA = objA.getModelMatrix();
            auto modelB = objB.getModelMatrix();

            auto getMinMax = [](const SceneObject& obj, const utils::math::Mat4f& model,
                                utils::math::Vec3f& outMin, utils::math::Vec3f& outMax)
            {
                outMin = {1e30f, 1e30f, 1e30f};
                outMax = {-1e30f, -1e30f, -1e30f};
                const float corners[8][3] = {{obj.aabbMin.x, obj.aabbMin.y, obj.aabbMin.z},
                                             {obj.aabbMax.x, obj.aabbMin.y, obj.aabbMin.z},
                                             {obj.aabbMin.x, obj.aabbMax.y, obj.aabbMin.z},
                                             {obj.aabbMax.x, obj.aabbMax.y, obj.aabbMin.z},
                                             {obj.aabbMin.x, obj.aabbMin.y, obj.aabbMax.z},
                                             {obj.aabbMax.x, obj.aabbMin.y, obj.aabbMax.z},
                                             {obj.aabbMin.x, obj.aabbMax.y, obj.aabbMax.z},
                                             {obj.aabbMax.x, obj.aabbMax.y, obj.aabbMax.z}};
                for (int c = 0; c < 8; ++c)
                {
                    auto w =
                        model * utils::math::Vec3f(corners[c][0], corners[c][1], corners[c][2]);
                    outMin.x = std::min(outMin.x, w.x);
                    outMin.y = std::min(outMin.y, w.y);
                    outMin.z = std::min(outMin.z, w.z);
                    outMax.x = std::max(outMax.x, w.x);
                    outMax.y = std::max(outMax.y, w.y);
                    outMax.z = std::max(outMax.z, w.z);
                }
            };

            utils::math::Vec3f minA, maxA, minB, maxB;
            getMinMax(objA, modelA, minA, maxA);
            getMinMax(objB, modelB, minB, maxB);

            constexpr float eps = 0.02f;
            bool aabbOverlap = (minA.x - eps <= maxB.x && maxA.x + eps >= minB.x) &&
                               (minA.y - eps <= maxB.y && maxA.y + eps >= minB.y) &&
                               (minA.z - eps <= maxB.z && maxA.z + eps >= minB.z);

            if (aabbOverlap)
            {
                manifold::Manifold mA = objA.getWorldManifold();
                manifold::Manifold mB = objB.getWorldManifold();
                manifold::Manifold isect = mA ^ mB;
                if (!isect.IsEmpty() && isect.NumVert() > 0)
                {
                    anyTouching = true;
                    break;
                }
            }
        }
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    SceneObject newObj;
    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.params.csgMode = -1;

    size_t count = posIndices.size();

    if (anyTouching)
    {
        // 1. Boolean Union
        newObj.name = "Union_Part_" + std::to_string(m_objects.size() + 1);
        manifold::Manifold combined;
        for (size_t idx : posIndices)
        {
            manifold::Manifold wm = m_objects[idx].getWorldManifold();
            if (combined.IsEmpty())
                combined = wm;
            else
                combined += wm;
        }
        newObj.localManifold = combined;

        auto meshData = geometry::Primitives::fromManifold(combined);
        newObj.cpuVertices = std::move(meshData.first);
        newObj.cpuIndices = std::move(meshData.second);
        newObj.ensureSurfaceMaterials();
        newObj.updateAABB();

        auto wireLines =
            geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
        newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
            device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
        newObj.wireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

        auto selectedWireLines = wireLines;
        for (auto& v : selectedWireLines)
        {
            v.color[0] = 1.0f;
            v.color[1] = 0.78f;
            v.color[2] = 0.10f;
        }
        newObj.selectedWireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

        char buf[128];
        snprintf(buf, sizeof(buf), "Boolean Union: fused %zu touching parts", count);
        m_csgStatus = buf;
    }
    else
    {
        // 2. Disjoint Grouping
        newObj.name = "Group_Part_" + std::to_string(m_objects.size() + 1);
        manifold::Manifold combined;
        for (size_t idx : posIndices)
        {
            manifold::Manifold wm = m_objects[idx].getWorldManifold();
            if (combined.IsEmpty())
                combined = wm;
            else
                combined += wm;
        }
        newObj.localManifold = combined;

        for (size_t idx : posIndices)
        {
            const auto& src = m_objects[idx];
            auto model = src.getModelMatrix();
            auto normalMat = model.inverted().transposed();
            uint32_t baseIdx = static_cast<uint32_t>(newObj.cpuVertices.size());

            for (const auto& v : src.cpuVertices)
            {
                auto wPos = model * utils::math::Vec3f(v.position[0], v.position[1], v.position[2]);
                auto wNorm = normalMat
                                 .transformDirection(
                                     utils::math::Vec3f(v.normal[0], v.normal[1], v.normal[2]))
                                 .normalized();
                newObj.cpuVertices.push_back({{wPos.x, wPos.y, wPos.z},
                                              {wNorm.x, wNorm.y, wNorm.z},
                                              {v.color[0], v.color[1], v.color[2]}});
            }
            for (uint32_t iv : src.cpuIndices)
            {
                newObj.cpuIndices.push_back(baseIdx + iv);
            }
        }
        newObj.updateAABB();

        newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
            device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
        auto wireLines =
            geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
        newObj.wireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

        auto selectedWireLines = wireLines;
        for (auto& v : selectedWireLines)
        {
            v.color[0] = 1.0f;
            v.color[1] = 0.78f;
            v.color[2] = 0.10f;
        }
        newObj.selectedWireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

        char buf[128];
        snprintf(buf, sizeof(buf), "Parts do not touch — grouped %zu parts together", count);
        m_csgStatus = buf;
    }

    // Remove the grouped objects (in reverse order)
    std::sort(posIndices.rbegin(), posIndices.rend());
    for (size_t idx : posIndices)
    {
        if (idx < m_objects.size())
        {
            m_objects.erase(m_objects.begin() + idx);
        }
    }

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    LOGI("%s", m_csgStatus.c_str());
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

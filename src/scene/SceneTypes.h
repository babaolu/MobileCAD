#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "geometry/Primitives.h"
#include "rendering/Camera.h"
#include "rendering/MeshBuffer.h"
#include "utils/math/Mat4.h"
#include "utils/math/Vec3.h"

// Scene, history and session data types shared by CADApp and the io/ serializers

namespace app
{

using Vertex = rendering::Vertex;

enum class PrimitiveType
{
    Box,
    Cylinder,
    Sphere,
    Extrude,
    Revolve,
    ArchWall,
    ArchDoor,
    ArchWindow,
    ArchStair,
    ArchRoof
};

enum class SketchTool : int
{
    Polyline = 0,
    Freehand = 1,
    SmoothCurve = 2,
    Wave = 3,
    Circle = 4,
    Ellipse = 5,
    Square = 6,
    Rectangle = 7,
    Triangle = 8
};

// What a tap on the 3D view does. One at a time: CADApp::setMode() is the only way to change it.
enum class ToolMode : int
{
    Select,  // the normal state: a tap selects a part
    Sketch,
    WallChain,
    Measure,
    PickFace
};

// Tabs of the bottom bar, and how far the sheet above it is open
enum class UiTab : int
{
    Parts,
    Add,
    Edit,
    View,
    File
};

enum class AddPage : int
{
    Shapes,
    Building,
    Sketch
};

enum class EditPage : int
{
    Size,
    Position,
    Material
};

enum class SheetState : int
{
    Closed,
    Half,
    Full
};

struct PrimitiveParams
{
    float width{1.6f};
    float height{1.2f};
    float depth{1.6f};
    float radius{0.6f};
    float holeRadius{0.3f};
    int segments{32};
    int csgMode{
        0};  // 0 = Solid, 1 = Drill Hole, 2 = Union, 3 = Intersect, 4 = Hollow Pipe, -1 = Baked CSG
    float bevelWidth{0.0f};
    int bevelSegments{1};
    float revolveAngle{360.0f};
    int revolveSegments{36};
    float revolveOffset{0.35f};

    // Architectural BIM parameters
    float wallLength{4.0f};
    float wallThickness{0.225f};
    float wallHeight{3.0f};
    float doorWidth{0.90f};
    float doorHeight{2.10f};
    float doorSwingAngle{90.0f};
    float windowWidth{1.20f};
    float windowHeight{1.20f};
    float windowSillHeight{0.90f};
    // Opening centre along the wall from the wall centre (m, signed; 0 = centred)
    float doorOffset{0.0f};
    float windowOffset{0.0f};
    float openingFrameWidth{0.05f};  // door and window frame (m)
    int stairSteps{10};
    float stairRise{2.5f};
    float stairRun{2.8f};
    float stairWidth{1.2f};
    float roofWidth{4.5f};
    float roofLength{6.0f};
    float roofRidgeHeight{1.8f};
    float roofOverhang{0.3f};
    std::string bimLayer{"A-WALL"};
};

struct SurfaceMaterial
{
    utils::math::Vec3f color{0.8f, 0.8f, 0.8f};
    float metallic{0.35f};
    float roughness{0.35f};
    int preset{0};
};

struct SceneObject
{
    std::string name{"Part_1"};
    PrimitiveType primitiveType{PrimitiveType::Box};
    PrimitiveParams params;
    std::vector<utils::math::Vec3f> sketchPoints;
    utils::math::Vec3f position{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f rotationDeg{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f scale{1.0f, 1.0f, 1.0f};
    bool isSelected{false};
    bool isNegative{false};
    int materialPreset{0};
    utils::math::Vec3f materialColor{0.75f, 0.78f, 0.82f};
    float metallic{0.35f};
    float roughness{0.40f};
    manifold::Manifold localManifold;

    std::vector<SurfaceMaterial> surfaceMaterials;
    int selectedSurfaceId{-1};  // -1 = Whole Object, 0..K = specific surface

    int getSurfaceCount() const
    {
        int maxId = -1;
        for (const auto& v : cpuVertices)
        {
            int sid = static_cast<int>(std::round(v.pbr[2]));
            if (sid > maxId)
                maxId = sid;
        }
        return maxId + 1;
    }

    void ensureSurfaceMaterials()
    {
        int count = getSurfaceCount();
        if (count <= 0)
            return;
        if (static_cast<int>(surfaceMaterials.size()) < count)
        {
            size_t oldSize = surfaceMaterials.size();
            surfaceMaterials.resize(count);
            for (size_t sid = oldSize; sid < static_cast<size_t>(count); ++sid)
            {
                bool found = false;
                for (const auto& v : cpuVertices)
                {
                    if (static_cast<int>(std::round(v.pbr[2])) == static_cast<int>(sid))
                    {
                        surfaceMaterials[sid].color = {v.color[0], v.color[1], v.color[2]};
                        surfaceMaterials[sid].metallic = v.pbr[0];
                        surfaceMaterials[sid].roughness = v.pbr[1];
                        surfaceMaterials[sid].preset = 8;
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    surfaceMaterials[sid].color = materialColor;
                    surfaceMaterials[sid].metallic = metallic;
                    surfaceMaterials[sid].roughness = roughness;
                    surfaceMaterials[sid].preset = materialPreset;
                }
            }
        }
    }

    std::unique_ptr<rendering::MeshBuffer> solidMesh;
    std::unique_ptr<rendering::MeshBuffer> wireframeMesh;
    std::unique_ptr<rendering::MeshBuffer> selectedWireframeMesh;

    std::vector<Vertex> cpuVertices;
    std::vector<uint32_t> cpuIndices;
    utils::math::Vec3f aabbMin{-0.8f, -0.6f, -0.8f};
    utils::math::Vec3f aabbMax{0.8f, 0.6f, 0.8f};

    SceneObject() = default;
    SceneObject(SceneObject&&) noexcept = default;
    SceneObject& operator=(SceneObject&&) noexcept = default;

    SceneObject(const SceneObject&) = delete;
    SceneObject& operator=(const SceneObject&) = delete;

    utils::math::Mat4f getModelMatrix() const
    {
        constexpr float degToRad = 3.14159265358979323846f / 180.0f;
        return utils::math::Mat4f::translation(position) *
               utils::math::Mat4f::rotationX(rotationDeg.x * degToRad) *
               utils::math::Mat4f::rotationY(rotationDeg.y * degToRad) *
               utils::math::Mat4f::rotationZ(rotationDeg.z * degToRad) *
               utils::math::Mat4f::scaling(scale);
    }

    manifold::Manifold buildManifoldFromMesh() const
    {
        if (cpuVertices.empty() || cpuIndices.empty())
            return manifold::Manifold();

        std::map<std::tuple<int64_t, int64_t, int64_t>, uint32_t> coordMap;
        std::vector<uint32_t> remap(cpuVertices.size());
        std::vector<float> weldedVerts;

        for (size_t i = 0; i < cpuVertices.size(); ++i)
        {
            const auto& p = cpuVertices[i].position;
            int64_t qx = static_cast<int64_t>(std::round(p[0] * 100000.0f));
            int64_t qy = static_cast<int64_t>(std::round(p[1] * 100000.0f));
            int64_t qz = static_cast<int64_t>(std::round(p[2] * 100000.0f));
            auto key = std::make_tuple(qx, qy, qz);
            auto it = coordMap.find(key);
            if (it == coordMap.end())
            {
                uint32_t newIdx = static_cast<uint32_t>(weldedVerts.size() / 3);
                coordMap[key] = newIdx;
                remap[i] = newIdx;
                weldedVerts.push_back(p[0]);
                weldedVerts.push_back(p[1]);
                weldedVerts.push_back(p[2]);
            }
            else
            {
                remap[i] = it->second;
            }
        }

        std::vector<uint32_t> weldedIndices;
        weldedIndices.reserve(cpuIndices.size());
        for (size_t i = 0; i + 2 < cpuIndices.size(); i += 3)
        {
            uint32_t i0 = remap[cpuIndices[i]];
            uint32_t i1 = remap[cpuIndices[i + 1]];
            uint32_t i2 = remap[cpuIndices[i + 2]];
            if (i0 != i1 && i1 != i2 && i2 != i0)
            {
                weldedIndices.push_back(i0);
                weldedIndices.push_back(i1);
                weldedIndices.push_back(i2);
            }
        }

        manifold::MeshGL gl;
        gl.numProp = 3;
        gl.vertProperties = std::move(weldedVerts);
        gl.triVerts = std::move(weldedIndices);
        manifold::Manifold result(gl);
        return result;
    }

    manifold::Manifold getWorldManifold() const
    {
        manifold::Manifold m = localManifold;
        if (m.IsEmpty())
        {
            m = buildManifoldFromMesh();
        }
        m = m.Scale({scale.x, scale.y, scale.z});
        if (std::abs(rotationDeg.z) > 1e-4f)
            m = m.Rotate(0.0, 0.0, rotationDeg.z);
        if (std::abs(rotationDeg.y) > 1e-4f)
            m = m.Rotate(0.0, rotationDeg.y, 0.0);
        if (std::abs(rotationDeg.x) > 1e-4f)
            m = m.Rotate(rotationDeg.x, 0.0, 0.0);
        m = m.Translate({position.x, position.y, position.z});
        return m;
    }

    void updateAABB()
    {
        if (cpuVertices.empty())
        {
            aabbMin = {-0.5f, -0.5f, -0.5f};
            aabbMax = {0.5f, 0.5f, 0.5f};
            return;
        }
        aabbMin = {cpuVertices[0].position[0], cpuVertices[0].position[1],
                   cpuVertices[0].position[2]};
        aabbMax = aabbMin;
        for (const auto& v : cpuVertices)
        {
            aabbMin.x = std::min(aabbMin.x, v.position[0]);
            aabbMin.y = std::min(aabbMin.y, v.position[1]);
            aabbMin.z = std::min(aabbMin.z, v.position[2]);
            aabbMax.x = std::max(aabbMax.x, v.position[0]);
            aabbMax.y = std::max(aabbMax.y, v.position[1]);
            aabbMax.z = std::max(aabbMax.z, v.position[2]);
        }
    }
};

struct SceneObjectSnapshot
{
    std::string name;
    PrimitiveType primitiveType{PrimitiveType::Box};
    PrimitiveParams params;
    std::vector<utils::math::Vec3f> sketchPoints;
    utils::math::Vec3f position;
    utils::math::Vec3f rotationDeg;
    utils::math::Vec3f scale;
    bool isSelected{false};
    bool isNegative{false};
    int materialPreset{0};
    utils::math::Vec3f materialColor{0.75f, 0.78f, 0.82f};
    float metallic{0.35f};
    float roughness{0.40f};
    utils::math::Vec3f aabbMin;
    utils::math::Vec3f aabbMax;
    std::vector<Vertex> cpuVertices;
    std::vector<uint32_t> cpuIndices;
    std::vector<SurfaceMaterial> surfaceMaterials;
    int selectedSurfaceId{-1};
};

struct HistoryState
{
    std::vector<SceneObjectSnapshot> objects;
    int selectedIndex{-1};
    std::vector<utils::math::Vec3f> wallChainPoints;  // while a wall chain is being drawn
};

// CPU-side session data that must survive a window loss (APP_CMD_TERM_WINDOW destroys the
// Vulkan stack). Holds no Vulkan handles or MeshBuffers.
struct SessionState
{
    HistoryState scene;
    std::vector<HistoryState> undoStack;
    std::vector<HistoryState> redoStack;
    int selectedIndex{-1};
    rendering::Camera camera;

    std::vector<utils::math::Vec3f> sketchPoints;
    ToolMode mode{ToolMode::Select};
    SketchTool sketchTool{SketchTool::Polyline};
    float sketchDimX{1.6f};
    float sketchDimZ{1.2f};
    int sketchSegments{32};
    float extrudeHeight{1.2f};
    float bevelWidth{0.0f};
    int bevelSegments{1};
    float revolveAngle{360.0f};
    int revolveSegments{36};
    float revolveOffset{0.35f};
    bool snapToGrid{true};

    std::vector<utils::math::Vec3f> wallChainPoints;
    float archWallThickness{0.225f};
    float archWallHeight{3.0f};
    bool archBlueprintMode{false};

    bool measureSnapVertex{true};
    int measurePointCount{0};
    utils::math::Vec3f measurePtA{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f measurePtB{0.0f, 0.0f, 0.0f};

    std::string customFileName;
    std::string projectFile;  // last saved or loaded this session
    std::set<std::string> exportedFiles;
    std::map<std::string, std::string> exportedBeside;
    UiTab tab{UiTab::Parts};
    AddPage addPage{AddPage::Shapes};
    EditPage editPage{EditPage::Size};
    SheetState sheet{SheetState::Closed};
    bool showGrid{true};
    bool showSolid{true};
    bool showWireframe{false};
    bool vsync{true};
    bool dirty{false};
};

}  // namespace app

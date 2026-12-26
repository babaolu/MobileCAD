#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "geometry/ModelOps.h"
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
    ArchRoof,
    Sweep,
    Loft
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
// What "Make a part" does with the sketch
enum class MakeKind : int
{
    Extrude,
    Revolve,
    Sweep,
    Loft
};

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
    Material,
    Tools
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

    // Twist and taper of Extrude, and everything of Sweep and Loft
    geometry::ops::ShapeParams shape;

    bool operator==(const PrimitiveParams&) const = default;
};

struct SurfaceMaterial
{
    utils::math::Vec3f color{0.8f, 0.8f, 0.8f};
    float metallic{0.35f};
    float roughness{0.35f};
    int preset{0};
};

// Everything a part is made of, without GPU buffers. Undo states, saved files, copies of a part and
// the worker thread all use this, so a field added here is carried everywhere except by the two
// file formats in io/.
struct PartData
{
    std::string name{"Part_1"};
    PrimitiveType primitiveType{PrimitiveType::Box};
    PrimitiveParams params;
    std::vector<utils::math::Vec3f> sketchPoints;   // outline; path of a sweep; bottom of a loft
    std::vector<utils::math::Vec3f> sketchPoints2;  // profile of a sweep; top of a loft
    utils::math::Vec3f position{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f rotationDeg{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f scale{1.0f, 1.0f, 1.0f};
    bool isSelected{false};
    bool isNegative{false};
    int materialPreset{0};
    utils::math::Vec3f materialColor{0.75f, 0.78f, 0.82f};
    float metallic{0.35f};
    float roughness{0.40f};
    std::vector<SurfaceMaterial> surfaceMaterials;
    int selectedSurfaceId{-1};  // -1 = Whole Object, 0..K = specific surface
    std::vector<Vertex> cpuVertices;
    std::vector<uint32_t> cpuIndices;
    utils::math::Vec3f aabbMin{-0.8f, -0.6f, -0.8f};
    utils::math::Vec3f aabbMax{0.8f, 0.6f, 0.8f};
};
using SceneObjectSnapshot = PartData;

struct SceneObject : PartData
{
    manifold::Manifold localManifold;  // empty: made from the mesh when it is needed

    // Values the mesh was built from. Rebuilding with the same values keeps the mesh, and a change
    // that can't be built goes back to them.
    std::optional<PrimitiveParams> builtParams;

    // Lines for the wireframe buffers, filled by buildPart() and emptied by the upload
    std::vector<Vertex> wireVertices;
    std::vector<uint32_t> wireIndices;

    std::unique_ptr<rendering::MeshBuffer> solidMesh;
    std::unique_ptr<rendering::MeshBuffer> wireframeMesh;
    std::unique_ptr<rendering::MeshBuffer> selectedWireframeMesh;

    SceneObject() = default;
    explicit SceneObject(const PartData& data) : PartData(data) {}
    SceneObject(SceneObject&&) noexcept = default;
    SceneObject& operator=(SceneObject&&) noexcept = default;

    SceneObject(const SceneObject&) = delete;
    SceneObject& operator=(const SceneObject&) = delete;

    static int surfaceOf(const Vertex& v) { return static_cast<int>(std::lround(v.pbr[2])); }

    int getSurfaceCount() const
    {
        int maxId = -1;
        for (const auto& v : cpuVertices)
            maxId = std::max(maxId, surfaceOf(v));
        return maxId + 1;
    }

    // Gives every surface of the mesh a material: the colours of its first vertex
    void ensureSurfaceMaterials()
    {
        const size_t count = static_cast<size_t>(getSurfaceCount());
        const size_t known = surfaceMaterials.size();
        if (known >= count)
            return;
        surfaceMaterials.resize(count, {materialColor, metallic, roughness, materialPreset});
        std::vector<char> found(count - known, 0);
        for (const auto& v : cpuVertices)
        {
            const int sid = surfaceOf(v);
            if (sid < static_cast<int>(known) || found[static_cast<size_t>(sid) - known])
                continue;
            found[static_cast<size_t>(sid) - known] = 1;
            surfaceMaterials[static_cast<size_t>(sid)] = {
                {v.color[0], v.color[1], v.color[2]}, v.pbr[0], v.pbr[1], 8};
        }
    }

    utils::math::Mat4f getModelMatrix() const
    {
        constexpr float degToRad = 3.14159265358979323846f / 180.0f;
        return utils::math::Mat4f::translation(position) *
               utils::math::Mat4f::rotationX(rotationDeg.x * degToRad) *
               utils::math::Mat4f::rotationY(rotationDeg.y * degToRad) *
               utils::math::Mat4f::rotationZ(rotationDeg.z * degToRad) *
               utils::math::Mat4f::scaling(scale);
    }

    manifold::Manifold toWorld(const manifold::Manifold& local) const
    {
        manifold::Manifold m = local.Scale({scale.x, scale.y, scale.z});
        if (std::abs(rotationDeg.z) > 1e-4f)
            m = m.Rotate(0.0, 0.0, rotationDeg.z);
        if (std::abs(rotationDeg.y) > 1e-4f)
            m = m.Rotate(0.0, rotationDeg.y, 0.0);
        if (std::abs(rotationDeg.x) > 1e-4f)
            m = m.Rotate(rotationDeg.x, 0.0, 0.0);
        return m.Translate({position.x, position.y, position.z});
    }

    // Empty if the mesh isn't a closed solid
    manifold::Manifold getWorldManifold() const
    {
        if (!localManifold.IsEmpty())
            return toWorld(localManifold);
        if (cpuVertices.empty())
            return {};
        return toWorld(geometry::ops::solidFromMesh(cpuVertices[0].position,
                                                    sizeof(Vertex) / sizeof(float),
                                                    cpuVertices.size(), cpuIndices));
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

struct HistoryState
{
    std::vector<SceneObjectSnapshot> objects;
    int selectedIndex{-1};
    std::vector<utils::math::Vec3f> wallChainPoints;  // while a wall chain is being drawn
};

// CPU-side session data that must survive a window loss (APP_CMD_TERM_WINDOW destroys the
// Vulkan stack). Holds no Vulkan handles or MeshBuffers.
enum class ImportUnit : int
{
    Millimetre,
    Centimetre,
    Metre,
    Inch,
    Fit  // its largest side becomes 3 m
};

// A mesh file that was read and waits for its unit
struct MeshImport
{
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    utils::math::Vec3f lo;  // its bounds, in the file's unit
    utils::math::Vec3f hi;
    bool picked{false};  // through "Open file..."
};

// Settings of Edit > Tools
struct ToolSettings
{
    int tool{0};  // Pattern, Mirror, Hollow, Slice

    int patternKind{0};  // Line, Grid, Circle
    int count{3};
    utils::math::Vec3f spacing{1.0f, 0.0f, 0.0f};
    int count2{3};
    utils::math::Vec3f spacing2{0.0f, 0.0f, 1.0f};
    int circleCount{6};
    float circleAngle{360.0f};
    int circleAxis{1};  // 0 X, 1 Y, 2 Z
    utils::math::Vec3f circleCentre{0.0f, 0.0f, 0.0f};
    int patternResult{0};  // one part, separate parts

    int mirrorAxis{0};
    float mirrorPosition{0.0f};
    bool mirrorKeep{true};
    bool mirrorJoin{false};

    float wall{0.05f};
    int openSide{0};  // none, top, bottom, both

    int sliceAxis{1};
    float slicePosition{0.0f};
    float sliceTilt1{0.0f};
    float sliceTilt2{0.0f};
    int sliceKeep{1};  // the positive side, the other, both
};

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
    geometry::ops::ShapeParams newShape;
    MakeKind makeKind{MakeKind::Extrude};
    ToolSettings tools;
    std::shared_ptr<MeshImport> pendingImport;
    bool importCentre{true};
    std::vector<utils::math::Vec3f> keptFirst[3];
    std::vector<utils::math::Vec3f> keptSecond[3];
    float snapStep{0.25f};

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

#pragma once

// Solid modelling behind the general tools: twisted and tapered extrusions, sweeps, lofts,
// patterns, mirror, hollow and slice. Works on Manifold solids and plain numbers only (no Android,
// Vulkan or ImGui), so tests/ can run it on a laptop.
//
// World axes: X right, Y up, Z towards the viewer. Outlines are 2D: x is world X, y is world -Z, so
// that a sketch looks the same as in the Top view.

#include <cstdint>
#include <string>
#include <vector>

#include "manifold/manifold.h"

namespace geometry::ops
{

using Solid = manifold::Manifold;
using Context = manifold::ExecutionContext;  // carries the user's Cancel
using manifold::vec2;
using manifold::vec3;
using Outline = std::vector<vec2>;

constexpr size_t kMaxTriangles = 1'000'000;  // larger results are refused
constexpr double kSceneLimit = 50.0;         // m from the scene centre, on every axis
constexpr double kMaxTwistPerSlice = 5.0;    // degrees

// Shapes a sweep can carry and a loft can start or end with
enum class SweepProfile : int
{
    Circle,
    Rectangle,
    Triangle,
    Sketch
};
enum class SweepPath : int
{
    Sketch,
    Helix
};
enum class LoftShape : int
{
    Circle,
    Ellipse,
    Rectangle,
    Sketch
};

// Editable values of the Extrude, Sweep and Loft parts. forEachField() is the only list of them the
// file formats use: append new fields at its end and bump both format versions.
struct ShapeParams
{
    // Extrude
    float twistDeg{0.0f};
    float topScale{1.0f};
    int turnAboutOrigin{0};  // 0: the outline's centre, 1: the scene origin

    // Sweep
    int sweepProfile{static_cast<int>(SweepProfile::Circle)};
    float profileWidth{0.20f};  // the diameter of a circle
    float profileHeight{0.20f};
    float profileScale{1.0f};  // of a sketched profile
    int sweepPath{static_cast<int>(SweepPath::Sketch)};
    int pathClosed{0};
    int pathSmooth{0};
    float pathRise{0.0f};
    float helixRadius{0.50f};
    float helixPitch{0.30f};
    float helixTurns{4.0f};
    int helixLeft{0};

    // Loft
    int bottomShape{static_cast<int>(LoftShape::Rectangle)};
    float bottomWidth{1.0f};
    float bottomDepth{1.0f};
    int topShape{static_cast<int>(LoftShape::Circle)};
    float topWidth{0.60f};
    float topDepth{0.60f};
    float topShiftX{0.0f};
    float topShiftZ{0.0f};
    float topTurn{0.0f};

    bool operator==(const ShapeParams&) const = default;
};

template <typename Params, typename Fn>
void forEachField(Params& p, Fn&& fn)
{
    fn(p.twistDeg);
    fn(p.topScale);
    fn(p.turnAboutOrigin);
    fn(p.sweepProfile);
    fn(p.profileWidth);
    fn(p.profileHeight);
    fn(p.profileScale);
    fn(p.sweepPath);
    fn(p.pathClosed);
    fn(p.pathSmooth);
    fn(p.pathRise);
    fn(p.helixRadius);
    fn(p.helixPitch);
    fn(p.helixTurns);
    fn(p.helixLeft);
    fn(p.bottomShape);
    fn(p.bottomWidth);
    fn(p.bottomDepth);
    fn(p.topShape);
    fn(p.topWidth);
    fn(p.topDepth);
    fn(p.topShiftX);
    fn(p.topShiftZ);
    fn(p.topTurn);
}

// Puts every value into its allowed range; not-a-number becomes the default
void clampShapeParams(ShapeParams& p);

// A solid, or why there is none. Extrude, Sweep and Loft also name their faces: a triangle whose
// original ID is faceIds[k] belongs to surface k (Extrude and Loft: top, bottom, sides; Sweep: end,
// start, sides).
struct Result
{
    Solid solid;
    std::vector<uint32_t> faceIds;
    std::string error;
    bool cancelled{false};
    bool ok() const { return error.empty() && !cancelled; }
};

// --- Making shapes ---------------------------------------------------------------------------

Outline cleanOutline(const Outline& outline);  // no repeated points, counter-clockwise
bool crossesItself(const Outline& outline);
double area(const Outline& outline);
vec2 centroid(const Outline& outline);
// Catmull-Rom through the points, `steps` pieces between two of them
Outline smoothPath(const Outline& points, bool closed, int steps);

Result extrude(const Outline& outline, double height, const ShapeParams& p, const Context& ctx);
// `path` and `profile` are used where `p` asks for a sketch
Result sweep(const Outline& path, const Outline& profile, const ShapeParams& p, const Context& ctx);
Result loft(const Outline& bottom, const Outline& top, double height, const ShapeParams& p,
            const Context& ctx);
// Rough number of triangles, to decide whether building needs the worker thread
size_t estimateExtrude(size_t points, const ShapeParams& p);
size_t estimateSweep(size_t pathPoints, size_t profilePoints, const ShapeParams& p);

// --- Changing solids (world space) -------------------------------------------------------------

struct Pattern
{
    enum Kind : int
    {
        Line,
        Grid,
        Circle
    };
    int kind{Line};
    int count{3};  // the original is included in every count
    vec3 spacing{1.0, 0.0, 0.0};
    int count2{3};  // second line of a grid
    vec3 spacing2{0.0, 0.0, 1.0};
    int circleCount{6};
    double angle{360.0};
    int axis{1};  // 0 X, 1 Y, 2 Z
    vec3 centre{0.0, 0.0, 0.0};
};
struct Copy
{
    vec3 move{0.0, 0.0, 0.0};
    double turn{0.0};  // degrees about `axis` through `centre`, before the move
    int axis{1};
    vec3 centre{0.0, 0.0, 0.0};
};
std::vector<Copy> patternCopies(const Pattern& p);  // the first one is the original
Solid place(const Solid& solid, const Copy& copy);
Result pattern(const Solid& solid, const Pattern& p, const Context& ctx);

Result mirror(const Solid& solid, int axis, double position, bool join, const Context& ctx);

enum class OpenSide : int
{
    None,
    Top,
    Bottom,
    Both
};
size_t hollowLimit();  // most triangles a part may have for Hollow
Result hollow(const Solid& solid, double thickness, OpenSide open, const Context& ctx);

struct Cut
{
    int axis{1};
    double position{0.0};
    double tilt1{0.0};  // degrees around the two other axes, in X, Y, Z order
    double tilt2{0.0};
};
vec3 cutNormal(const Cut& cut);
struct SliceResult
{
    Result above;  // on the positive side of the axis
    Result below;
};
// The plane goes through the middle of the solid's bounds, moved to `position` along the axis
SliceResult slice(const Solid& solid, const Cut& cut, const Context& ctx);

Result unite(const std::vector<Solid>& solids, const Context& ctx);
Result subtract(const Solid& solid, const Solid& cutter, const Context& ctx);

// --- Meshes --------------------------------------------------------------------------------------

// Solid from a triangle mesh whose corners at the same place may be separate vertices. Fails if the
// mesh isn't closed. `runs`, if given, holds one value per triangle; triangles with different
// values get different original IDs, returned through `runIds` (value -> ID).
struct MeshRun
{
    uint32_t value;
    uint32_t id;
};
Solid solidFromMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                    const std::vector<uint32_t>& indices,
                    const std::vector<uint32_t>* runs = nullptr,
                    std::vector<MeshRun>* runIds = nullptr);

// Triangles for drawing: corners are split where the surface has an edge (over 45 degrees)
struct DrawMesh
{
    std::vector<float> positions;      // 3 per vertex
    std::vector<float> normals;        // 3 per vertex
    std::vector<uint32_t> surface;     // per vertex: which face of the part it belongs to
    std::vector<uint32_t> originalId;  // per vertex: Manifold's ID of the solid it came from
    std::vector<uint32_t> indices;
    uint32_t surfaceCount{0};
};
// Neighbouring triangles within 35 degrees form one surface, unless `faceIds` names the surfaces
DrawMesh drawMesh(const Solid& solid, const std::vector<uint32_t>& faceIds = {});

// The same for a mesh that doesn't have to be closed
DrawMesh drawMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                  const std::vector<uint32_t>& indices);

// Every triangle edge once, for a line list
struct EdgeMesh
{
    std::vector<float> positions;
    std::vector<uint32_t> indices;
};
EdgeMesh edgeMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                  const std::vector<uint32_t>& indices);

// Checks shared by every operation: valid, closed, not empty, not too large
Result finish(const Solid& solid, const Context& ctx, const char* emptyMessage);
bool insideScene(const Solid& solid);

}  // namespace geometry::ops

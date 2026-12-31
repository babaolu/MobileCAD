#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <random>
#include <thread>

#include "check.h"
#include "geometry/ModelOps.h"

using namespace geometry::ops;
using manifold::Manifold;

namespace
{

constexpr double kPi = 3.14159265358979323846;
const double kNan = std::numeric_limits<double>::quiet_NaN();

const Outline kSquare = {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
const Outline kL = {{0, 0}, {2, 0}, {2, 1}, {1, 1}, {1, 2}, {0, 2}};
const Outline kBowTie = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};

bool solidOk(const Result& r, const std::string& what)
{
    if (!check(r.ok(), what + ": " + r.error))
        return false;
    bool good = check(r.solid.Status() == Manifold::Error::NoError, what + ": valid");
    good &= check(!r.solid.IsEmpty() && r.solid.Volume() > 0.0, what + ": has volume");
    // Drawing data can be turned back into the same solid, as after Undo or loading a file
    const DrawMesh d = drawMesh(r.solid, r.faceIds);
    good &= check(d.indices.size() == r.solid.NumTri() * 3, what + ": all triangles drawn");
    for (float n : d.normals)
        if (!std::isfinite(n))
            return check(false, what + ": finite normals");
    const Solid again = solidFromMesh(d.positions.data(), 3, d.positions.size() / 3, d.indices);
    good &= check(again.Status() == Manifold::Error::NoError && !again.IsEmpty(),
                  what + ": mesh is closed");
    if (!again.IsEmpty())
        good &= checkNear(again.Volume(), r.solid.Volume(), 1e-3, what + ": mesh volume");
    return good;
}

bool refused(const Result& r, const std::string& what)
{
    return check(!r.ok() && !r.error.empty() && !r.cancelled, what + " is refused with a reason");
}

void size(const Result& r, vec3 lo, vec3 hi, const std::string& what, double tolerance = 1e-4)
{
    const manifold::Box b = r.solid.BoundingBox();
    for (int a = 0; a < 3; ++a)
        check(std::abs(b.min[a] - lo[a]) < tolerance && std::abs(b.max[a] - hi[a]) < tolerance,
              what + ": size on axis " + std::to_string(a) + " is " + std::to_string(b.min[a]) +
                  " to " + std::to_string(b.max[a]));
}

Solid box(double x, double y, double z)
{
    return Manifold::Cube({x, y, z}, true);
}

double pointToTriangle(vec3 p, vec3 a, vec3 b, vec3 c)
{
    const auto dot = [](vec3 u, vec3 v) { return u.x * v.x + u.y * v.y + u.z * v.z; };
    const auto length = [&dot](vec3 v) { return std::sqrt(dot(v, v)); };
    const auto toEdge = [&](vec3 from, vec3 to)
    {
        const vec3 edge = to - from;
        const double t =
            std::clamp(dot(p - from, edge) / std::max(dot(edge, edge), 1e-300), 0., 1.);
        return length(p - from - edge * t);
    };
    double nearest = std::min({toEdge(a, b), toEdge(b, c), toEdge(c, a)});
    const vec3 u = b - a, v = c - a, w = p - a;
    const double uu = dot(u, u), uv = dot(u, v), vv = dot(v, v), wu = dot(w, u), wv = dot(w, v);
    const double d = uu * vv - uv * uv;
    if (d > 1e-300)
    {
        const double s = (vv * wu - uv * wv) / d;
        const double t = (uu * wv - uv * wu) / d;
        if (s >= 0.0 && t >= 0.0 && s + t <= 1.0)
            nearest = std::min(nearest, length(w - u * s - v * t));
    }
    return nearest;
}

// The wall behind every corner of the cavity: at least 95 % of what was asked at 98 % of the
// corners, and never under 85 %
void checkWall(const Solid& part, double wall, const std::string& what)
{
    const auto start = std::chrono::steady_clock::now();
    const Result r = hollow(part, wall, OpenSide::None, Context());
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!solidOk(r, what))
        return;
    const manifold::MeshGL64 cavity = (part - r.solid).GetMeshGL64();
    const manifold::MeshGL64 outer = part.GetMeshGL64();
    std::vector<double> walls;
    for (size_t i = 0; i < cavity.NumVert(); ++i)
    {
        double nearest = std::numeric_limits<double>::max();
        for (size_t t = 0; t < outer.NumTri(); ++t)
        {
            const auto corners = outer.GetTriVerts(t);
            nearest = std::min(
                nearest,
                pointToTriangle(cavity.GetVertPos(i), outer.GetVertPos(corners[0]),
                                outer.GetVertPos(corners[1]), outer.GetVertPos(corners[2])));
        }
        walls.push_back(nearest / wall);
    }
    if (!check(walls.size() >= 4, what + ": has a cavity"))
        return;
    std::sort(walls.begin(), walls.end());
    // 98 % of the corners have at least this much
    const double most = walls[static_cast<size_t>(std::ceil(double(walls.size()) * 0.02))];
    std::printf(
        "  %-22s %5zu triangles, %5zu corners: thinnest %.1f %%, 98 %% have %.1f %%, %.1f s\n",
        what.c_str(), part.NumTri(), walls.size(), walls.front() * 100.0, most * 100.0, seconds);
    check(most >= 0.95, what + ": 98 % of the corners have 95 % of the wall");
    check(walls.front() >= 0.85, what + ": no corner is under 85 % of the wall");
}

void testWalls()
{
    const Context ctx;
    const auto round = [](double radius, double flutes, int points)
    {
        Outline o;
        for (int i = 0; i < points; ++i)
        {
            const double a = 2.0 * kPi * i / points;
            const double r = radius * (1.0 + flutes * std::cos(8.0 * a));
            o.push_back({r * std::cos(a), r * std::sin(a)});
        }
        return o;
    };
    ShapeParams vase;
    vase.twistDeg = 120.0f;
    vase.topScale = 1.4f;
    checkWall(extrude(kSquare, 1.5, vase, ctx).solid, 0.05, "twisted vase");
    vase.twistDeg = 60.0f;
    checkWall(extrude(round(0.5, 0.12, 64), 1.5, vase, ctx).solid, 0.05, "fluted vase");
    checkWall(extrude(round(0.5, 0.0, 128), 1.2, ShapeParams(), ctx).solid, 0.05,
              "128-sided cylinder");
    checkWall(Manifold::Sphere(1.0, 32), 0.1, "32-segment sphere");
    checkWall(Manifold::Sphere(1.0, 48), 0.1, "48-segment sphere");
}

void testExtrude()
{
    const Context ctx;
    ShapeParams p;
    Result r = extrude(kSquare, 2.0, p, ctx);
    solidOk(r, "extrude square");
    checkNear(r.solid.Volume(), 2.0, 1e-9, "extrude square volume");
    size(r, {-0.5, 0, -0.5}, {0.5, 2, 0.5}, "extrude square");
    const DrawMesh d = drawMesh(r.solid, r.faceIds);
    check(d.surfaceCount == 3, "extrude names 3 faces");
    for (size_t i = 0; i < d.surface.size(); ++i)
    {
        const float y = d.positions[i * 3 + 1];
        if (d.surface[i] == 0)
            check(y > 1.99f && d.normals[i * 3 + 1] > 0.99f, "face 0 is the top");
        if (d.surface[i] == 1)
            check(y < 0.01f && d.normals[i * 3 + 1] < -0.99f, "face 1 is the bottom");
    }

    // The outline's y is world -Z, and a clockwise outline gives the same part
    r = extrude({{0, 0}, {0, 1}, {1, 0}}, 1.0, p, ctx);
    solidOk(r, "clockwise triangle");
    size(r, {0, 0, -1}, {1, 1, 0}, "triangle");

    p.topScale = 0.0f;
    r = extrude(kSquare, 3.0, p, ctx);
    solidOk(r, "pyramid");
    checkNear(r.solid.Volume(), 1.0, 1e-9, "pyramid volume");
    p.topScale = 0.5f;
    r = extrude(kSquare, 3.0, p, ctx);
    checkNear(r.solid.Volume(), 3.0 * (1.0 + 0.5 + 0.25) / 3.0, 1e-9, "frustum volume");
    p.topScale = 3.0f;
    solidOk(extrude(kL, 1.0, p, ctx), "L growing 3 times");

    p = ShapeParams();
    p.twistDeg = 90.0f;
    r = extrude(kSquare, 1.0, p, ctx);
    solidOk(r, "twist 90");
    checkNear(r.solid.Volume(), 1.0, 5e-3, "twist keeps the volume");
    // Turning is counter-clockwise seen from above, like a Y rotation of the part
    p.twistDeg = 45.0f;
    r = extrude({{0.0, -0.1}, {2.0, -0.1}, {2.0, 0.1}, {0.0, 0.1}}, 1.0, p, ctx);
    solidOk(r, "blade");
    p.turnAboutOrigin = 1;
    r = extrude({{1.0, -0.1}, {2.0, -0.1}, {2.0, 0.1}, {1.0, 0.1}}, 1.0, p, ctx);
    solidOk(r, "blade about the origin");
    size(r, {1.0 / std::sqrt(2.0) - 0.0707107, 0, -2.1 / std::sqrt(2.0)}, {2.0024984, 1, 0.1},
         "blade about the origin", 2e-3);

    for (float twist : {3600.0f, -3600.0f})
    {
        p.turnAboutOrigin = 0;
        p.twistDeg = twist;
        solidOk(extrude(kL, 20.0, p, ctx), "twist " + std::to_string(twist));
    }
    p = ShapeParams();
    refused(extrude(kBowTie, 1.0, p, ctx), "bow tie");
    refused(extrude({}, 1.0, p, ctx), "no points");
    refused(extrude({{0, 0}, {1, 0}}, 1.0, p, ctx), "2 points");
    refused(extrude({{0, 0}, {1, 0}, {2, 0}}, 1.0, p, ctx), "points on a line");
    refused(extrude(kSquare, 0.0, p, ctx), "zero height");
    refused(extrude(kSquare, kNan, p, ctx), "NaN height");
    p.twistDeg = static_cast<float>(kNan);
    p.topScale = std::numeric_limits<float>::infinity();
    solidOk(extrude(kSquare, 1.0, p, ctx), "NaN twist becomes none");

    p = ShapeParams();
    p.twistDeg = 30.0f;
    Outline tiny;
    Outline huge;
    for (const vec2& q : kL)
    {
        tiny.push_back(q * 0.005);
        huge.push_back(q * 25.0);
    }
    r = extrude(tiny, 0.01, p, ctx);
    solidOk(r, "1 cm part");
    checkNear(r.solid.Volume(), 3.0 * 0.005 * 0.005 * 0.01, 5e-2, "1 cm part volume");
    solidOk(extrude(huge, 50.0, p, ctx), "50 m part");
}

void testSweep()
{
    const Context ctx;
    ShapeParams p;
    p.sweepProfile = static_cast<int>(SweepProfile::Rectangle);
    p.profileWidth = 0.2f;
    p.profileHeight = 0.1f;
    Result r = sweep({{0, 0}, {3, 0}}, {}, p, ctx);
    solidOk(r, "straight sweep");
    checkNear(r.solid.Volume(), 0.06, 1e-6, "straight sweep volume");
    size(r, {0, -0.05, -0.1}, {3, 0.05, 0.1}, "straight sweep");

    r = sweep({{0, 0}, {3, 0}, {3, 2}}, {}, p, ctx);
    solidOk(r, "mitred corner");
    checkNear(r.solid.Volume(), 0.02 * 5.0, 1e-6, "mitred corner volume");
    size(r, {0, -0.05, -2}, {3.1, 0.05, 0.1}, "mitred corner");

    p.pathClosed = 1;
    r = sweep({{0, 0}, {3, 0}, {3, 2}, {0, 2}}, {}, p, ctx);
    solidOk(r, "frame");
    checkNear(r.solid.Volume(), 0.02 * 10.0, 1e-6, "frame volume");
    check(r.solid.Genus() == 1, "a frame has one hole");
    p.pathSmooth = 1;
    solidOk(sweep({{0, 0}, {3, 0}, {3, 2}, {0, 2}}, {}, p, ctx), "smooth ring");
    p.pathClosed = 0;
    p.pathRise = 1.0f;
    r = sweep({{0, 0}, {3, 0}, {3, 2}, {0, 2}}, {}, p, ctx);
    solidOk(r, "ramp");
    check(r.solid.BoundingBox().max.y > 1.0 && r.solid.BoundingBox().max.y < 1.06, "ramp height");

    p = ShapeParams();
    p.sweepProfile = static_cast<int>(SweepProfile::Sketch);
    r = sweep({{0, 0}, {1, 0}}, {{5, 5}, {5.2, 5}, {5, 5.2}}, p, ctx);
    solidOk(r, "sketched profile");
    size(r, {0, -0.1, -0.1}, {1, 0.1, 0.1}, "sketched profile is centred");
    refused(sweep({{0, 0}, {1, 0}}, kBowTie, p, ctx), "crossing profile");

    p = ShapeParams();
    p.sweepPath = static_cast<int>(SweepPath::Helix);
    p.profileWidth = 0.1f;
    p.helixRadius = 0.5f;
    p.helixPitch = 0.2f;
    p.helixTurns = 6.0f;
    r = sweep({}, {}, p, ctx);
    solidOk(r, "spring");
    const double wire = 32.0 / 2.0 * 0.05 * 0.05 * std::sin(2.0 * kPi / 32.0);
    checkNear(r.solid.Volume(), wire * 6.0 * std::hypot(kPi, 0.2), 1e-2, "spring volume");
    p.helixLeft = 1;
    Result left = sweep({}, {}, p, ctx);
    solidOk(left, "left spring");
    checkNear(left.solid.Volume(), r.solid.Volume(), 1e-6, "left spring volume");

    p.sweepProfile = static_cast<int>(SweepProfile::Triangle);
    p.profileWidth = 0.19f;
    p.profileHeight = 0.1f;
    r = sweep({}, {}, p, ctx);
    solidOk(r, "thread");
    // The point of the triangle is on the outside
    checkNear(r.solid.BoundingBox().max.x, 0.55, 1e-3, "thread points outwards");
    p.profileWidth = 0.25f;
    refused(sweep({}, {}, p, ctx), "thread wider than the pitch");
    p.helixPitch = 0.0f;
    refused(sweep({}, {}, p, ctx), "flat helix of many turns");

    p = ShapeParams();
    refused(sweep({}, {}, p, ctx), "no path");
    refused(sweep({{0, 0}}, {}, p, ctx), "1-point path");
    refused(sweep({{0, 0}, {1, 0}, {0, 0}}, {}, p, ctx), "path straight back");
    refused(sweep({{0, 0}, {2, 0}, {2, 1}, {1, 1}, {1, -1}}, {}, p, ctx), "crossing path");
    p.profileWidth = 2.0f;
    refused(sweep({{0, 0}, {0.3, 0}, {0.3, 0.3}, {0.6, 0.3}}, {}, p, ctx), "profile over bends");
}

void testLoft()
{
    const Context ctx;
    ShapeParams p;
    Result r = loft({}, {}, 2.0, p, ctx);  // rectangle to circle
    solidOk(r, "rectangle to circle");
    size(r, {-0.5, 0, -0.5}, {0.5, 2, 0.5}, "rectangle to circle");
    p.topShape = p.bottomShape;
    p.topWidth = p.bottomWidth;
    p.topDepth = p.bottomDepth;
    r = loft({}, {}, 2.0, p, ctx);
    solidOk(r, "box loft");
    checkNear(r.solid.Volume(), 2.0, 1e-9, "box loft doesn't twist");
    p.topShiftX = 1.0f;
    p.topShiftZ = 0.5f;
    r = loft({}, {}, 2.0, p, ctx);
    solidOk(r, "shifted loft");
    size(r, {-0.5, 0, -0.5}, {1.5, 2, 1.0}, "shifted loft");
    p.topTurn = 90.0f;
    solidOk(loft({}, {}, 2.0, p, ctx), "turned loft");

    // The four combinations of kinds, both ways round
    for (int a = 0; a < 4; ++a)
        for (int b = 0; b < 4; ++b)
        {
            p = ShapeParams();
            p.bottomShape = a;
            p.topShape = b;
            p.bottomDepth = 0.7f;
            solidOk(loft(kL, kL, 1.5, p, ctx),
                    "loft " + std::to_string(a) + " to " + std::to_string(b));
        }
    p = ShapeParams();
    p.bottomShape = p.topShape = static_cast<int>(LoftShape::Sketch);
    r = loft(kL, kL, 1.0, p, ctx);
    checkNear(r.solid.Volume(), 3.0, 1e-9, "L to L is a prism");
    refused(loft(kBowTie, kL, 1.0, p, ctx), "crossing bottom");
    refused(loft(kL, {}, 1.0, p, ctx), "missing top");
}

void testChanges()
{
    const Context ctx;
    const Solid cube = box(1, 1, 1);
    Pattern p;
    p.count = 4;
    p.spacing = {2, 0, 0};
    Result r = pattern(cube, p, ctx);
    solidOk(r, "line pattern");
    checkNear(r.solid.Volume(), 4.0, 1e-9, "line pattern volume");
    size(r, {-0.5, -0.5, -0.5}, {6.5, 0.5, 0.5}, "line pattern");
    p.spacing = {0.5, 0, 0};
    checkNear(pattern(cube, p, ctx).solid.Volume(), 2.5, 1e-9, "overlapping pattern volume");
    p.kind = Pattern::Grid;
    p.spacing = {2, 0, 0};
    p.count2 = 5;
    p.spacing2 = {0, 0, 2};
    checkNear(pattern(cube, p, ctx).solid.Volume(), 20.0, 1e-9, "grid volume");
    p.kind = Pattern::Circle;
    p.circleCount = 4;
    r = pattern(cube.Translate({3, 0, 0}), p, ctx);
    solidOk(r, "circle pattern");
    size(r, {-3.5, -0.5, -3.5}, {3.5, 0.5, 3.5}, "circle pattern");
    p.angle = 90.0;
    p.circleCount = 2;
    size(pattern(cube.Translate({3, 0, 0}), p, ctx), {-0.5, -0.5, -3.5}, {3.5, 0.5, 0.5},
         "quarter circle reaches its last angle");
    p.circleCount = 1;
    checkNear(pattern(cube, p, ctx).solid.Volume(), 1.0, 1e-9, "a pattern of one");

    r = mirror(cube.Translate({2, 0, 0}), 0, 0.0, false, ctx);
    solidOk(r, "mirror");
    size(r, {-2.5, -0.5, -0.5}, {-1.5, 0.5, 0.5}, "mirror");
    r = mirror(cube, 0, 0.5, true, ctx);
    solidOk(r, "mirror and join");
    checkNear(r.solid.Volume(), 2.0, 1e-9, "joined halves");
    check(r.solid.Decompose().size() == 1, "joined halves are one piece");

    r = hollow(cube, 0.1, OpenSide::None, ctx);
    solidOk(r, "hollow box");
    checkNear(r.solid.Volume(), 1.0 - 0.8 * 0.8 * 0.8, 1e-6, "hollow box volume");
    checkNear(hollow(cube, 0.1, OpenSide::Top, ctx).solid.Volume(), 1.0 - 0.8 * 0.8 * 0.9, 1e-6,
              "open box volume");
    checkNear(hollow(cube, 0.1, OpenSide::Bottom, ctx).solid.Volume(), 1.0 - 0.8 * 0.8 * 0.9, 1e-6,
              "box open below");
    r = hollow(cube, 0.1, OpenSide::Both, ctx);
    checkNear(r.solid.Volume(), 0.36, 1e-6, "tube volume");
    check(r.solid.Genus() == 1, "a tube has one hole");
    refused(hollow(cube, 0.5, OpenSide::None, ctx), "wall as thick as the part");
    refused(hollow(cube, 5.0, OpenSide::Top, ctx), "wall thicker than the part");
    r = hollow(box(0.01, 0.01, 0.01), 0.001, OpenSide::Top, ctx);
    solidOk(r, "1 cm box, 1 mm wall");
    refused(hollow(Manifold::Sphere(1.0, 256), 0.1, OpenSide::None, ctx), "heavy part");

    ShapeParams vase;
    vase.twistDeg = 60.0f;
    vase.topScale = 1.4f;
    r = hollow(extrude(kSquare, 1.5, vase, ctx).solid, 0.05, OpenSide::Top, ctx);
    solidOk(r, "twisted vase");

    Cut c;
    c.position = 0.25;
    SliceResult s = slice(cube, c, ctx);
    solidOk(s.above, "slice above");
    solidOk(s.below, "slice below");
    checkNear(s.above.solid.Volume(), 0.25, 1e-9, "slice above volume");
    checkNear(s.below.solid.Volume(), 0.75, 1e-9, "slice below volume");
    c.tilt1 = 30.0;
    c.tilt2 = -20.0;
    c.position = 0.0;
    s = slice(cube, c, ctx);
    checkNear(s.above.solid.Volume(), 0.5, 1e-6, "tilted cut through the middle");
    c.position = 4.0;
    s = slice(cube, c, ctx);
    check(!s.above.ok() || !s.below.ok(), "a cut beside the part leaves one side empty");
    for (int axis = 0; axis < 3; ++axis)
    {
        c = Cut();
        c.axis = axis;
        c.position = 0.1;
        checkNear(slice(cube, c, ctx).above.solid.Volume(), 0.4, 1e-9, "cut on each axis");
    }

    refused(subtract(cube, box(2, 2, 2), ctx), "subtracting everything");
    refused(pattern(Manifold(), p, ctx), "empty part");
    check(insideScene(cube) && !insideScene(cube.Translate({50, 0, 0})), "scene limit");
}

void testMeshes()
{
    // A box as 12 loose triangles, the way STL files store it
    const DrawMesh d = drawMesh(box(1, 2, 3));
    check(d.surfaceCount == 6, "a box has 6 faces");
    check(d.positions.size() / 3 == 24, "a box has 24 corners to draw");
    std::vector<float> loose;
    std::vector<uint32_t> indices;
    for (uint32_t i : d.indices)
    {
        indices.push_back(static_cast<uint32_t>(indices.size()));
        for (size_t a = 0; a < 3; ++a)
            loose.push_back(d.positions[i * 3 + a]);
    }
    const auto solid = [&] { return solidFromMesh(loose.data(), 3, loose.size() / 3, indices); };
    checkNear(solid().Volume(), 6.0, 1e-6, "box from loose triangles");
    std::vector<uint32_t> runs(12, 0);
    std::fill(runs.begin() + 6, runs.end(), 7u);
    std::vector<MeshRun> ids;
    const Solid tagged = solidFromMesh(loose.data(), 3, loose.size() / 3, indices, &runs, &ids);
    check(ids.size() == 2 && !tagged.IsEmpty(), "triangles keep their group");
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
        std::swap(indices[i], indices[i + 1]);
    checkNear(solid().Volume(), 6.0, 1e-6, "inside-out box");
    indices.resize(indices.size() - 3);
    check(solid().IsEmpty(), "a mesh with a hole isn't a solid");
    loose[4] = std::numeric_limits<float>::quiet_NaN();
    check(solid().IsEmpty(), "a mesh with NaN isn't a solid");
}

void testLimitsAndCancel()
{
    const Context ctx;
    const Solid ball = Manifold::Sphere(1.0, 256);
    Pattern p;
    p.count = 200;
    p.spacing = {0.1, 0, 0};
    refused(pattern(ball, p, ctx), "too many triangles");

    Context stop;
    stop.Cancel();
    check(pattern(box(1, 1, 1), p, stop).cancelled, "a cancelled pattern");
    check(hollow(box(1, 1, 1), 0.1, OpenSide::Top, stop).cancelled, "a cancelled hollow");

    // Cancel in the middle of a long job
    Context later;
    p.count = 60;
    p.spacing = {0.31, 0.01, 0.02};
    std::thread t(
        [&later]
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            later.Cancel();
        });
    const auto start = std::chrono::steady_clock::now();
    const Result r = pattern(ball, p, later);
    t.join();
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("  cancel after 100 ms: returned after %.0f ms\n", ms);
    check(r.cancelled || r.ok(), "cancel gives no half result");
}

void testRandom(int rounds, unsigned seed)
{
    std::mt19937 rng(seed);
    const auto real = [&rng](double lo, double hi)
    { return std::uniform_real_distribution<double>(lo, hi)(rng); };
    const auto whole = [&rng](int lo, int hi)
    { return std::uniform_int_distribution<int>(lo, hi)(rng); };
    const Context ctx;
    int made = 0;
    int refusals = 0;
    for (int i = 0; i < rounds; ++i)
    {
        const double scale = std::pow(10.0, real(-2.0, 1.3));
        const auto sketch = [&](bool star)
        {
            Outline o;
            const int n = whole(star ? 3 : 0, 12);
            for (int k = 0; k < n; ++k)
            {
                const double a = 2.0 * kPi * (k + real(0.0, 0.8)) / n;
                const double r = real(0.2, 1.0);
                o.push_back(star ? vec2(r * std::cos(a), r * std::sin(a)) * scale
                                 : vec2(real(-1, 1), real(-1, 1)) * scale);
            }
            return o;
        };
        ShapeParams p;
        p.twistDeg = static_cast<float>(whole(0, 1) ? real(-3600, 3600) : real(-90, 90));
        p.topScale = static_cast<float>(whole(0, 4) == 0 ? 0.0 : real(0, 3));
        p.turnAboutOrigin = whole(0, 1);
        p.sweepProfile = whole(0, 3);
        p.profileWidth = static_cast<float>(real(0.01, 0.5) * scale);
        p.profileHeight = static_cast<float>(real(0.01, 0.5) * scale);
        p.profileScale = static_cast<float>(real(0.01, 0.4));
        p.sweepPath = whole(0, 1);
        p.pathClosed = whole(0, 1);
        p.pathSmooth = whole(0, 1);
        p.pathRise = static_cast<float>(real(-1, 1) * scale);
        p.helixRadius = static_cast<float>(real(0.05, 1) * scale);
        p.helixPitch = static_cast<float>(real(0, 1) * scale);
        p.helixTurns = static_cast<float>(real(0.1, 12));
        p.helixLeft = whole(0, 1);
        p.bottomShape = whole(0, 3);
        p.topShape = whole(0, 3);
        p.bottomWidth = static_cast<float>(real(0.1, 2) * scale);
        p.bottomDepth = static_cast<float>(real(0.1, 2) * scale);
        p.topWidth = static_cast<float>(real(0.1, 2) * scale);
        p.topDepth = static_cast<float>(real(0.1, 2) * scale);
        p.topShiftX = static_cast<float>(real(-1, 1) * scale);
        p.topShiftZ = static_cast<float>(real(-1, 1) * scale);
        p.topTurn = static_cast<float>(real(-360, 360));
        const double height = real(0.01, 2) * scale;
        const bool star = whole(0, 3) != 0;
        const std::string name = "random " + std::to_string(i);
        Result r;
        switch (i % 3)
        {
        case 0:
            r = extrude(sketch(star), height, p, ctx);
            break;
        case 1:
            r = sweep(sketch(star), sketch(star), p, ctx);
            break;
        default:
            r = loft(sketch(star), sketch(star), height, p, ctx);
            break;
        }
        if (!r.ok())
        {
            ++refusals;
            check(!r.error.empty(), name + " has a reason");
            continue;
        }
        ++made;
        solidOk(r, name);
        // A change on top of a random shape
        Pattern pat;
        pat.kind = whole(0, 2);
        pat.count = pat.count2 = pat.circleCount = whole(1, 3);
        pat.spacing = vec3(real(-1, 1), real(-1, 1), real(-1, 1)) * scale;
        pat.spacing2 = vec3(real(-1, 1), real(-1, 1), real(-1, 1)) * scale;
        pat.axis = whole(0, 2);
        pat.angle = real(-360, 360);
        Cut cut;
        cut.axis = whole(0, 2);
        cut.position = r.solid.BoundingBox().Center()[cut.axis];
        cut.tilt1 = real(-60, 60);
        cut.tilt2 = real(-60, 60);
        switch (whole(0, 3))
        {
        case 0:
            if (r.solid.NumTri() < 3000)
                check(pattern(r.solid, pat, ctx).ok(), name + " pattern");
            break;
        case 1:
            check(mirror(r.solid, whole(0, 2), real(-1, 1) * scale, whole(0, 1), ctx).ok(),
                  name + " mirror");
            break;
        case 2:
        {
            const SliceResult s = slice(r.solid, cut, ctx);
            check(s.above.ok() && s.below.ok(), name + " slice");
            if (s.above.ok() && s.below.ok())
                checkNear(s.above.solid.Volume() + s.below.solid.Volume(), r.solid.Volume(), 1e-4,
                          name + " slice volume");
            break;
        }
        default:
            if (r.solid.NumTri() < 200)
            {
                const Result h = hollow(r.solid, real(0.001, 0.1) * scale,
                                        static_cast<OpenSide>(whole(0, 3)), ctx);
                check(h.ok() || !h.error.empty(), name + " hollow");
                if (h.ok())
                    check(h.solid.Volume() < r.solid.Volume(), name + " hollow is lighter");
            }
            break;
        }
    }
    std::printf("  random: %d solids, %d refused with a reason\n", made, refusals);
    check(made > rounds / 3, "most random shapes can be made");
}

}  // namespace

// No arguments: the fixed cases. "random COUNT SEED": random shapes. "walls": how thick the walls
// of hollow parts are.
int main(int argc, char** argv)
{
    if (argc > 3 && std::string(argv[1]) == "random")
    {
        testRandom(std::atoi(argv[2]), static_cast<unsigned>(std::atoi(argv[3])));
        return report("model_ops random");
    }
    if (argc > 1 && std::string(argv[1]) == "walls")
    {
        testWalls();
        return report("model_ops walls");
    }
    testExtrude();
    testSweep();
    testLoft();
    testChanges();
    testMeshes();
    testLimitsAndCancel();
    return report("model_ops");
}

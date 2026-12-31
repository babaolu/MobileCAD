// Builds whole objects the way a user would, with the app's own steps: helical gear, fan, bolt,
// spring, mug, vase and city block. Prints how long each step takes.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "check.h"
#include "geometry/ModelOps.h"
#include "scene/PartBuilder.h"

using namespace app;
namespace ops = geometry::ops;
using utils::math::Vec3f;

namespace
{

template <typename... Args>
void check2(bool ok, const char* format, Args... args)
{
    char text[256];
    std::snprintf(text, sizeof(text), format, args...);
    check(ok, text);
}

using Points = std::vector<Vec3f>;

SceneObject make(const char* what, PrimitiveType type, const std::function<void(SceneObject&)>& set)
{
    SceneObject part;
    part.name = what;
    part.primitiveType = type;
    set(part);
    const auto t0 = std::chrono::steady_clock::now();
    const BuildOutcome built = buildPart(part);
    const auto ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0);
    check2(built.ok(), "%s: %s", what, built.error.c_str());
    check2(!worldSolid(part).solid.IsEmpty(), "%s: not closed", what);
    std::printf("  %-28s %8.0f ms %9zu triangles\n", what, ms.count(), part.cpuIndices.size() / 3);
    return part;
}

// A tool on solids in the scene, its result as a combined part
SceneObject tool(const char* what, const std::vector<const SceneObject*>& parts,
                 const std::function<ops::Result(const std::vector<ops::Solid>&)>& run)
{
    std::vector<SolidWithMaterials> from;
    std::vector<ops::Solid> solids;
    std::vector<const SolidWithMaterials*> sources;
    for (const SceneObject* p : parts)
        from.push_back(worldSolid(*p));
    for (const auto& f : from)
    {
        solids.push_back(f.solid);
        sources.push_back(&f);
    }
    const auto t0 = std::chrono::steady_clock::now();
    const ops::Result r = run(solids);
    check2(r.ok(), "%s: %s", what, r.error.c_str());
    if (!r.ok())
        return SceneObject(static_cast<const PartData&>(*parts.front()));
    SceneObject out = combinedPart(*parts.front(), r.solid, sources);
    const auto ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0);
    std::printf("  %-28s %8.0f ms %9zu triangles\n", what, ms.count(), out.cpuIndices.size() / 3);

    // As after Undo: the solid has to come back from the mesh alone
    SceneObject undone(static_cast<const PartData&>(out));
    const ops::Solid again = worldSolid(undone).solid;
    check2(!again.IsEmpty(), "%s: no solid from its mesh", what);
    const double volume = r.solid.Volume();
    check2(std::abs(again.Volume() - volume) <= 1e-3 * std::abs(volume) + 1e-9,
           "%s: volume %.6f after undo, was %.6f", what, again.Volume(), volume);
    return out;
}

ops::Result join(const std::vector<ops::Solid>& s)
{
    return ops::unite(s, {});
}
ops::Result cut(const std::vector<ops::Solid>& s)
{
    const ops::Result cutters = ops::unite({s.begin() + 1, s.end()}, {});
    return cutters.ok() ? ops::subtract(s.front(), cutters.solid, {}) : cutters;
}
std::function<ops::Result(const std::vector<ops::Solid>&)> around(int count)
{
    return [count](const std::vector<ops::Solid>& s)
    {
        ops::Pattern p;
        p.kind = ops::Pattern::Circle;
        p.circleCount = count;
        return ops::pattern(s.front(), p, {});
    };
}
std::function<void(SceneObject&)> cylinder(float radius, float height, int segments,
                                           Vec3f at = {0.0f, 0.0f, 0.0f})
{
    return [=](SceneObject& o)
    {
        o.params.radius = radius;
        o.params.height = height;
        o.params.segments = segments;
        o.position = at;
    };
}

void gear()
{
    std::printf("helical gear\n");
    const auto disc = make("disc", PrimitiveType::Cylinder, cylinder(1.0f, 0.4f, 112));
    const auto tooth = make("tooth", PrimitiveType::Extrude,
                            [](SceneObject& o)
                            {
                                o.sketchPoints = Points{{0.95f, 0.0f, -0.08f},
                                                        {1.15f, 0.0f, -0.04f},
                                                        {1.15f, 0.0f, 0.04f},
                                                        {0.95f, 0.0f, 0.08f}};
                                o.params.height = 0.4f;
                                o.params.shape.twistDeg = 20.0f;
                                o.params.shape.turnAboutOrigin = 1;
                            });
    const auto teeth = tool("28 teeth", {&tooth}, around(28));
    const auto hub = make("hub", PrimitiveType::Cylinder, cylinder(0.35f, 0.6f, 64));
    const auto body = tool("union", {&disc, &teeth, &hub}, join);
    const auto hole =
        make("hole", PrimitiveType::Cylinder, cylinder(0.12f, 1.0f, 48, {0.65f, -0.2f, 0.0f}));
    const auto holes = tool("6 holes", {&hole}, around(6));
    const auto bore =
        make("bore", PrimitiveType::Cylinder, cylinder(0.15f, 1.0f, 48, {0.0f, -0.2f, 0.0f}));
    tool("subtract", {&body, &holes, &bore}, cut);
}

void fan()
{
    std::printf("fan\n");
    const auto blade = make("blade", PrimitiveType::Loft,
                            [](SceneObject& o)
                            {
                                auto& s = o.params.shape;
                                s.bottomShape = static_cast<int>(ops::LoftShape::Ellipse);
                                s.bottomWidth = 0.5f;
                                s.bottomDepth = 0.08f;
                                s.topShape = static_cast<int>(ops::LoftShape::Ellipse);
                                s.topWidth = 0.7f;
                                s.topDepth = 0.03f;
                                s.topTurn = 35.0f;
                                o.params.height = 1.2f;
                                o.rotationDeg = {-90.0f, 0.0f, 0.0f};
                                o.position = {0.0f, 0.3f, -0.25f};
                            });
    const auto blades = tool("9 blades", {&blade}, around(9));
    const auto hub = make("hub", PrimitiveType::Cylinder, cylinder(0.4f, 0.6f, 96));
    const auto outer = make("ring", PrimitiveType::Cylinder, cylinder(1.5f, 0.6f, 128));
    const auto inner =
        make("ring cut", PrimitiveType::Cylinder, cylinder(1.4f, 1.0f, 128, {0.0f, -0.2f, 0.0f}));
    const auto ring = tool("outer ring", {&outer, &inner}, cut);
    tool("union", {&blades, &hub, &ring}, join);
}

void bolt()
{
    std::printf("bolt\n");
    const auto head = make("6-sided head", PrimitiveType::Cylinder, cylinder(0.5f, 0.3f, 6));
    const auto shaft =
        make("shaft", PrimitiveType::Cylinder, cylinder(0.25f, 1.5f, 64, {0.0f, 0.25f, 0.0f}));
    const auto thread = make("thread", PrimitiveType::Sweep,
                             [](SceneObject& o)
                             {
                                 auto& s = o.params.shape;
                                 s.sweepPath = static_cast<int>(ops::SweepPath::Helix);
                                 s.sweepProfile = static_cast<int>(ops::SweepProfile::Triangle);
                                 s.helixRadius = 0.27f;
                                 s.helixPitch = 0.1f;
                                 s.helixTurns = 10.0f;
                                 s.profileWidth = 0.09f;
                                 s.profileHeight = 0.08f;
                                 o.position = {0.0f, 0.6f, 0.0f};
                             });
    tool("union", {&head, &shaft, &thread}, join);
}

void springMugVase()
{
    std::printf("spring, mug and vase\n");
    make("spring", PrimitiveType::Sweep,
         [](SceneObject& o)
         {
             o.params.shape.sweepPath = static_cast<int>(ops::SweepPath::Helix);
             o.params.shape.helixTurns = 8.0f;
             o.params.shape.profileWidth = 0.1f;
         });
    const auto body = make("mug body", PrimitiveType::Cylinder, cylinder(0.4f, 1.0f, 64));
    const auto cup = tool("hollow mug", {&body}, [](const std::vector<ops::Solid>& s)
                          { return ops::hollow(s.front(), 0.05, ops::OpenSide::Top, {}); });
    const auto handle = make("handle", PrimitiveType::Sweep,
                             [](SceneObject& o)
                             {
                                 o.sketchPoints = Points{{0.37f, 0.0f, -0.8f},
                                                         {0.7f, 0.0f, -0.75f},
                                                         {0.7f, 0.0f, -0.3f},
                                                         {0.37f, 0.0f, -0.25f}};
                                 o.params.shape.pathSmooth = 1;
                                 o.params.shape.profileWidth = 0.08f;
                                 o.rotationDeg = {90.0f, 0.0f, 0.0f};
                             });
    tool("mug", {&cup, &handle}, join);
    const auto vase =
        make("twisted vase", PrimitiveType::Extrude,
             [](SceneObject& o)
             {
                 for (int i = 0; i < 10; ++i)
                 {
                     const float r = i % 2 ? 0.5f : 0.4f;
                     const float a = 0.6283185f * static_cast<float>(i);
                     o.sketchPoints.push_back({r * std::cos(a), 0.0f, r * std::sin(a)});
                 }
                 o.params.height = 1.5f;
                 o.params.shape.twistDeg = 90.0f;
                 o.params.shape.topScale = 1.3f;
             });
    tool("hollow vase", {&vase}, [](const std::vector<ops::Solid>& s)
         { return ops::hollow(s.front(), 0.04, ops::OpenSide::Top, {}); });
}

void city()
{
    std::printf("city block\n");
    const auto house = make("building", PrimitiveType::Box,
                            [](SceneObject& o)
                            {
                                o.params.width = 6.0f;
                                o.params.height = 15.0f;
                                o.params.depth = 6.0f;
                                o.position = {-30.0f, 0.0f, -30.0f};
                            });
    tool("grid of 25", {&house},
         [](const std::vector<ops::Solid>& s)
         {
             ops::Pattern p;
             p.kind = ops::Pattern::Grid;
             p.count = 5;
             p.count2 = 5;
             p.spacing = {12.0, 0.0, 0.0};
             p.spacing2 = {0.0, 0.0, 12.0};
             return ops::pattern(s.front(), p, {});
         });
    const Points curve{
        {-40.0f, 0.0f, 34.0f}, {-15.0f, 0.0f, 28.0f}, {10.0f, 0.0f, 36.0f}, {40.0f, 0.0f, 30.0f}};
    const auto road = [&](float width, float height)
    {
        return [&curve, width, height](SceneObject& o)
        {
            o.sketchPoints = curve;
            o.params.shape.pathSmooth = 1;
            o.params.shape.sweepProfile = static_cast<int>(ops::SweepProfile::Rectangle);
            o.params.shape.profileWidth = width;
            o.params.shape.profileHeight = height;
        };
    };
    make("curved road", PrimitiveType::Sweep, road(5.0f, 0.2f));
    const auto ground = make("ground", PrimitiveType::Box,
                             [](SceneObject& o)
                             {
                                 o.params.width = 50.0f;
                                 o.params.depth = 50.0f;
                                 o.position = {0.0f, -0.5f, 24.0f};
                             });
    const auto trench = make("trench", PrimitiveType::Sweep, road(2.0f, 1.5f));
    tool("trench cut", {&ground, &trench}, cut);
}

}  // namespace

int main()
{
    gear();
    fan();
    bolt();
    springMugVase();
    city();
    return report("objects");
}

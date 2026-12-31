#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>

#include "check.h"
#include "io/ArchFormat.h"
#include "io/SceneSerializer.h"
#include "scene/PartBuilder.h"

using namespace app;
using utils::math::Vec3f;

namespace
{

std::string g_dir;

SceneObject madePart(PrimitiveType type)
{
    SceneObject o;
    o.name = "Part of type " + std::to_string(static_cast<int>(type));
    o.primitiveType = type;
    o.sketchPoints = {{0, 0, 0}, {2, 0, 0}, {2, 0, 1}, {1, 0, 1}, {1, 0, 2}, {0, 0, 2}};
    o.sketchPoints2 = {{0, 0, 0}, {0.1f, 0, 0}, {0, 0, 0.1f}};
    if (type == PrimitiveType::Extrude)
    {
        o.params.shape.twistDeg = 33.0f;
        o.params.shape.topScale = 0.5f;
        o.params.shape.turnAboutOrigin = 1;
    }
    if (type == PrimitiveType::Loft)
        o.params.shape.bottomShape = 3;
    o.position = {1, 2, 3};
    o.rotationDeg = {10, 20, 30};
    o.scale = {1, 1.5f, 2};
    return o;
}

// Every value of the shape gets its own number, so a swapped or missing one shows
void fillShape(geometry::ops::ShapeParams& s)
{
    float n = 0.0f;
    geometry::ops::forEachField(
        s, [&n](auto& v) { v = static_cast<std::remove_reference_t<decltype(v)>>(n += 0.01f); });
    s.sweepProfile = 3;
    s.sweepPath = 1;
    s.pathClosed = 1;
    s.helixTurns = 5.5f;
    s.topShape = 2;
}

std::string shapeText(const geometry::ops::ShapeParams& s)
{
    std::ostringstream out;
    geometry::ops::forEachField(s, [&out](const auto& v) { out << v << ' '; });
    return out.str();
}

std::vector<SceneObject> allTypes()
{
    std::vector<SceneObject> parts;
    for (int t = 0; t <= static_cast<int>(PrimitiveType::Loft); ++t)
    {
        parts.push_back(madePart(static_cast<PrimitiveType>(t)));
        const BuildOutcome r = buildPart(parts.back());
        check(r.ok(), parts.back().name + " is built: " + r.error);
    }
    return parts;
}

bool sameMesh(const PartData& a, const PartData& b)
{
    return a.cpuIndices == b.cpuIndices && a.cpuVertices.size() == b.cpuVertices.size() &&
           (a.cpuVertices.empty() || std::memcmp(a.cpuVertices.data(), b.cpuVertices.data(),
                                                 a.cpuVertices.size() * sizeof(Vertex)) == 0);
}

struct Format
{
    const char* name;
    std::function<bool(const std::string&, const std::vector<SceneObject>&)> save;
    std::function<bool(const std::string&, std::vector<SceneObject>&)> load;
};

const Format kFormats[] = {
    {"mcad", [](const std::string& f, const std::vector<SceneObject>& o)
     { return io::SceneSerializer::saveWorkspace(f, o); },
     [](const std::string& f, std::vector<SceneObject>& o)
     { return io::SceneSerializer::loadWorkspace(f, o); }},
    {"mcadx", [](const std::string& f, const std::vector<SceneObject>& o)
     { return io::ArchFormat::saveMCADX(f, o, "e_test", "tests", rendering::Camera()); },
     [](const std::string& f, std::vector<SceneObject>& o)
     {
         rendering::Camera camera;
         return io::ArchFormat::loadMCADX(f, o, camera);
     }}};

void testRoundTrip()
{
    std::vector<SceneObject> parts = allTypes();
    for (auto& p : parts)
        fillShape(p.params.shape);
    for (const Format& format : kFormats)
    {
        const std::string file = g_dir + "/round." + format.name;
        std::vector<SceneObject> back;
        check(format.save(file, parts) && format.load(file, back), std::string(format.name));
        if (!check(back.size() == parts.size(), "all parts come back"))
            continue;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const std::string what = std::string(format.name) + " " + parts[i].name;
            check(back[i].name == parts[i].name && back[i].primitiveType == parts[i].primitiveType,
                  what + ": name and type");
            check(shapeText(back[i].params.shape) == shapeText(parts[i].params.shape),
                  what + ": twist, taper, sweep and loft values");
            check(back[i].sketchPoints.size() == 6 && back[i].sketchPoints2.size() == 3 &&
                      back[i].sketchPoints2[1].x == 0.1f && back[i].sketchPoints2[2].z == 0.1f,
                  what + ": both outlines");
            check(sameMesh(back[i], parts[i]), what + ": mesh");
            check(back[i].surfaceMaterials.size() == parts[i].surfaceMaterials.size(),
                  what + ": materials");
        }
    }
}

// Rebuilding a part that was loaded gives the same mesh, and Undo's mesh-only part a solid
void testRebuild()
{
    std::vector<SceneObject> parts = allTypes();
    const std::string file = g_dir + "/rebuild.mcad";
    std::vector<SceneObject> back;
    io::SceneSerializer::saveWorkspace(file, parts);
    io::SceneSerializer::loadWorkspace(file, back);
    for (size_t i = 0; i < back.size(); ++i)
    {
        const double fromMesh = back[i].getWorldManifold().Volume();
        checkNear(fromMesh, parts[i].getWorldManifold().Volume(), 2e-2,
                  parts[i].name + ": solid from the mesh");
        check(buildPart(back[i]).ok() && sameMesh(back[i], parts[i]),
              parts[i].name + ": the same after rebuilding");
    }
}

// --- Older versions, written the way the older apps did ------------------------------------------

template <typename T>
void put(std::ostream& out, T value)
{
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}
void put(std::ostream& out, const std::string& s)
{
    put(out, static_cast<uint32_t>(s.size()));
    out.write(s.data(), static_cast<std::streamsize>(s.size()));
}
void put(std::ostream& out, const Vec3f& v)
{
    put(out, v.x);
    put(out, v.y);
    put(out, v.z);
}

void putShapeValues(std::ostream& out, const PrimitiveParams& p)
{
    for (float v : {p.width, p.height, p.depth, p.radius, p.holeRadius})
        put(out, v);
    put(out, static_cast<int32_t>(p.segments));
    put(out, static_cast<int32_t>(p.csgMode));
    put(out, p.bevelWidth);
    put(out, static_cast<int32_t>(p.bevelSegments));
    put(out, p.revolveAngle);
    put(out, static_cast<int32_t>(p.revolveSegments));
    put(out, p.revolveOffset);
}
void putBuildingValues(std::ostream& out, const PrimitiveParams& p)
{
    for (float v : {p.wallLength, p.wallThickness, p.wallHeight, p.doorWidth, p.doorHeight,
                    p.doorSwingAngle, p.windowWidth, p.windowHeight, p.windowSillHeight})
        put(out, v);
    put(out, static_cast<int32_t>(p.stairSteps));
    for (float v : {p.stairRise, p.stairRun, p.stairWidth, p.roofWidth, p.roofLength,
                    p.roofRidgeHeight, p.roofOverhang})
        put(out, v);
}
void putMaterials(std::ostream& out, const PartData& o)
{
    put(out, static_cast<uint32_t>(o.surfaceMaterials.size()));
    for (const auto& m : o.surfaceMaterials)
    {
        put(out, m.color);
        put(out, m.metallic);
        put(out, m.roughness);
        put(out, static_cast<int32_t>(m.preset));
    }
}
void putPoints(std::ostream& out, const PartData& o)
{
    put(out, static_cast<uint32_t>(o.sketchPoints.size()));
    for (const auto& p : o.sketchPoints)
        put(out, p);
}
void putMesh(std::ostream& out, const PartData& o)
{
    put(out, static_cast<uint32_t>(o.cpuVertices.size()));
    for (const Vertex& v : o.cpuVertices)
        put(out, v);
    put(out, static_cast<uint32_t>(o.cpuIndices.size()));
    for (uint32_t i : o.cpuIndices)
        put(out, i);
}
void putFlagsAndMaterial(std::ostream& out, const PartData& o, bool material)
{
    put(out, static_cast<uint8_t>(o.isSelected));
    put(out, static_cast<uint8_t>(o.isNegative));
    if (!material)
        return;
    put(out, static_cast<int32_t>(o.materialPreset));
    put(out, o.materialColor);
    put(out, o.metallic);
    put(out, o.roughness);
}

void writeOldMcad(const std::string& file, uint32_t version, const std::vector<SceneObject>& parts)
{
    std::ofstream out(file, std::ios::binary);
    put(out, io::SceneSerializer::MCAD_MAGIC);
    put(out, version);
    put(out, static_cast<uint32_t>(parts.size()));
    for (const auto& o : parts)
    {
        put(out, o.name);
        put(out, static_cast<int32_t>(o.primitiveType));
        putShapeValues(out, o.params);
        put(out, o.position);
        put(out, o.rotationDeg);
        put(out, o.scale);
        putFlagsAndMaterial(out, o, version >= 2);
        put(out, o.aabbMin);
        put(out, o.aabbMax);
        putPoints(out, o);
        putMesh(out, o);
        if (version >= 3)
        {
            putBuildingValues(out, o.params);
            put(out, o.params.bimLayer);
            putMaterials(out, o);
            put(out, static_cast<int32_t>(o.selectedSurfaceId));
        }
        if (version >= 4)
        {
            put(out, o.params.doorOffset);
            put(out, o.params.windowOffset);
            put(out, o.params.openingFrameWidth);
        }
    }
}

void writeOldMcadx(const std::string& file, uint32_t version, const std::vector<SceneObject>& parts)
{
    std::ostringstream out;
    put(out, std::string("e_test"));
    put(out, std::string("tests"));
    put(out, std::string("m"));
    put(out, 0.5f);
    const rendering::Camera c;
    put(out, c.m_target);
    for (float v : {c.m_yaw, c.m_pitch, c.m_distance, c.m_fovY})
        put(out, v);
    put(out, uint32_t{1});
    put(out, std::string("A-WALL"));
    for (int i = 0; i < 5; ++i)
        put(out, 1.0f);
    put(out, uint8_t{1});
    put(out, static_cast<uint32_t>(parts.size()));
    for (const auto& o : parts)
    {
        put(out, o.name);
        put(out, static_cast<int32_t>(o.primitiveType));
        put(out, o.params.bimLayer);
        putShapeValues(out, o.params);
        putBuildingValues(out, o.params);
        if (version >= 2)
        {
            put(out, o.params.doorOffset);
            put(out, o.params.windowOffset);
            put(out, o.params.openingFrameWidth);
        }
        put(out, o.position);
        put(out, o.rotationDeg);
        put(out, o.scale);
        putFlagsAndMaterial(out, o, true);
        putMaterials(out, o);
        putPoints(out, o);
        putMesh(out, o);
        while (out.str().size() % 16 != 0)
            put(out, uint8_t{0});
    }
    const std::string payload = out.str();
    std::ofstream f(file, std::ios::binary);
    f.write(io::ArchFormat::MCADX_MAGIC, 8);
    put(f, version);
    put(f, io::ArchFormat::calculateCRC32(reinterpret_cast<const uint8_t*>(payload.data()),
                                          payload.size()));
    put(f, static_cast<uint64_t>(payload.size()));
    f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
}

void testOldVersions()
{
    std::vector<SceneObject> parts;
    for (int t = 0; t <= static_cast<int>(PrimitiveType::ArchRoof); ++t)
    {
        parts.push_back(madePart(static_cast<PrimitiveType>(t)));
        parts.back().params.shape = {};
        parts.back().params.doorOffset = 0.25f;
        buildPart(parts.back());
    }
    const auto verify = [&parts](const std::vector<SceneObject>& back, const std::string& what)
    {
        if (!check(back.size() == parts.size(), what + ": all parts"))
            return;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            check(sameMesh(back[i], parts[i]) && back[i].position.z == 3.0f &&
                      back[i].sketchPoints.size() == 6 && back[i].sketchPoints2.empty(),
                  what + ": " + parts[i].name);
            check(shapeText(back[i].params.shape) == shapeText({}), what + ": no twist or taper");
        }
    };
    for (uint32_t v = 1; v <= 4; ++v)
    {
        const std::string file = g_dir + "/old" + std::to_string(v) + ".mcad";
        writeOldMcad(file, v, parts);
        std::vector<SceneObject> back;
        check(io::SceneSerializer::loadWorkspace(file, back), file);
        verify(back, "mcad version " + std::to_string(v));
        if (v >= 4 && !back.empty())
            check(back[0].params.doorOffset == 0.25f, "version 4 keeps the door's place");
    }
    for (uint32_t v = 1; v <= 2; ++v)
    {
        const std::string file = g_dir + "/old" + std::to_string(v) + ".mcadx";
        writeOldMcadx(file, v, parts);
        std::vector<SceneObject> back;
        rendering::Camera camera;
        check(io::ArchFormat::loadMCADX(file, back, camera), file);
        verify(back, "mcadx version " + std::to_string(v));
    }
}

// The case that lost work: more than 4096 surfaces could be saved but not opened
void testManySurfaces()
{
    std::vector<SceneObject> parts(1);
    SceneObject& p = parts[0];
    p.params.csgMode = -1;
    // 1,200 loose cubes: 7,200 faces
    std::vector<manifold::Manifold> cubes;
    for (int i = 0; i < 1200; ++i)
        cubes.push_back(
            manifold::Manifold::Cube({0.5, 0.5, 0.5}).Translate({i % 40 * 1.0, 0.0, i / 40 * 1.0}));
    p = combinedPart(p, manifold::Manifold::BatchBoolean(cubes, manifold::OpType::Add), {});
    check(p.surfaceMaterials.size() == 7200, "7,200 surfaces");
    std::vector<SceneObject> back;
    const std::string old = g_dir + "/surfaces_old.mcad";
    writeOldMcad(old, 4, parts);
    check(io::SceneSerializer::loadWorkspace(old, back) && back.size() == 1 &&
              back[0].surfaceMaterials.size() == 7200,
          "a version 4 file with 7,200 surfaces opens");
    for (const Format& format : kFormats)
    {
        const std::string file = g_dir + "/surfaces." + format.name;
        back.clear();
        check(format.save(file, parts) && format.load(file, back) && back.size() == 1 &&
                  back[0].surfaceMaterials.size() == 7200,
              std::string("7,200 surfaces in .") + format.name);

        // Materials that belong to no surface are left out instead of making the file unreadable
        parts[0].surfaceMaterials.resize(200000);
        check(format.save(file, parts) && format.load(file, back) &&
                  back[0].surfaceMaterials.size() == parts[0].cpuVertices.size(),
              std::string("too many materials in .") + format.name);
        parts[0].surfaceMaterials.resize(7200);

        // What can't be opened isn't saved
        const std::string name = parts[0].name;
        parts[0].name.assign(5000, 'x');
        check(!format.save(file, parts), "a name that is too long isn't saved");
        parts[0].name = name;
    }
}

// Damaged files are refused or read, but never crash or ask for absurd amounts of memory
void testDamaged()
{
    std::vector<SceneObject> parts;
    parts.push_back(madePart(PrimitiveType::Loft));
    parts.push_back(madePart(PrimitiveType::Box));
    for (auto& p : parts)
        buildPart(p);
    std::mt19937 rng(7);
    for (const Format& format : kFormats)
    {
        const std::string file = g_dir + "/damaged." + format.name;
        format.save(file, parts);
        std::ifstream in(file, std::ios::binary);
        const std::string good((std::istreambuf_iterator<char>(in)), {});
        for (int i = 0; i < 600; ++i)
        {
            std::string bad = good;
            const bool cut = i % 2 == 0;
            if (cut)
                bad.resize(rng() % good.size());
            else
                for (int k = 0; k < 4; ++k)
                    bad[rng() % (k < 2 ? 300 : bad.size())] = static_cast<char>(rng());
            if (!cut && std::string(format.name) == "mcadx" && bad.size() > 24)
            {
                // A right checksum, so that the reader itself is tested
                const uint32_t crc = io::ArchFormat::calculateCRC32(
                    reinterpret_cast<const uint8_t*>(bad.data()) + 24, bad.size() - 24);
                const uint64_t size = bad.size() - 24;
                std::memcpy(&bad[0], good.data(), 12);
                std::memcpy(&bad[12], &crc, 4);
                std::memcpy(&bad[16], &size, 8);
            }
            std::ofstream(file, std::ios::binary | std::ios::trunc) << bad;
            std::vector<SceneObject> back;
            bool ok = false;
            try
            {
                ok = format.load(file, back);
            }
            catch (const std::exception& e)
            {
                check(false, std::string("damaged ") + format.name + ": " + e.what());
            }
            if (cut)
                check(!ok, std::string("a cut-off .") + format.name + " is refused");
        }
    }
}

// Sizes from 1 cm to 50 m, and 3 to 128 sides
void testSizes()
{
    for (int t = 0; t <= static_cast<int>(PrimitiveType::Revolve); ++t)
        for (float size : {0.01f, 0.05f, 1.0f, 50.0f})
            for (int segments : {3, 6, 128})
                for (float bevel : {0.0f, 0.1f})
                {
                    SceneObject o;
                    o.primitiveType = static_cast<PrimitiveType>(t);
                    if (o.primitiveType == PrimitiveType::Sphere && segments < 8)
                        continue;
                    if (bevel > 0.0f && o.primitiveType != PrimitiveType::Extrude)
                        continue;
                    auto& p = o.params;
                    p.width = p.height = p.depth = size;
                    p.radius = size * 0.5f;
                    p.segments = segments;
                    p.bevelWidth = bevel * size;
                    p.revolveOffset = size * 0.1f;
                    for (int i = 0; i < segments; ++i)
                    {
                        const float a = 6.2831853f * static_cast<float>(i) / segments;
                        o.sketchPoints.push_back(
                            {size * 0.5f * std::cos(a), 0, size * 0.5f * std::sin(a)});
                    }
                    const std::string what =
                        "type " + std::to_string(t) + " size " + std::to_string(size) + " sides " +
                        std::to_string(segments) + " bevel " + std::to_string(bevel);
                    check(buildPart(o).ok(), what);
                    const double exact = o.getWorldManifold().Volume();
                    check(exact > 0.0, what + ": solid");
                    o.localManifold = {};
                    checkNear(o.getWorldManifold().Volume(), exact,
                              o.primitiveType == PrimitiveType::Sphere ? 0.1 : 1e-3,
                              what + ": mesh");
                    if (o.primitiveType == PrimitiveType::Cylinder && segments == 6)
                        checkNear(exact, 1.5 * std::sqrt(3.0) * p.radius * p.radius * size, 1e-4,
                                  what + ": hexagon");
                }
}

void testMaterials()
{
    SceneObject box;
    buildPart(box);
    check(box.surfaceMaterials.size() == 6, "a box has 6 materials");
    box.surfaceMaterials[4] = getPresetMaterial(5, {});  // +X: red
    buildPart(box);
    const SolidWithMaterials s = worldSolid(box);
    check(s.faces.size() == 6, "every face is known");
    SceneObject drill;
    drill.primitiveType = PrimitiveType::Cylinder;
    drill.params.radius = 0.3f;
    drill.params.height = 3.0f;
    drill.isNegative = true;
    buildPart(drill);
    const SolidWithMaterials d = worldSolid(drill);
    const auto r = geometry::ops::subtract(s.solid, d.solid, {});
    const SceneObject cut = combinedPart(box, r.solid, {&s});
    int red = 0;
    for (const auto& m : cut.surfaceMaterials)
        red += m.preset == 5;
    check(red == 1, "the red face stays red after Subtract");
    check(cut.surfaceMaterials.size() >= 7, "the hole is a surface of its own");
    check(cut.params.csgMode == -1 && !cut.isNegative, "the result is a combined part");

    SceneObject open = SceneObject(static_cast<const PartData&>(box));
    open.params.csgMode = -1;
    open.cpuIndices.resize(open.cpuIndices.size() - 3);
    check(worldSolid(open).solid.IsEmpty(), "an open mesh has no solid");
}

}  // namespace

int main()
{
    g_dir = std::filesystem::temp_directory_path() / "mobilecad_tests";
    std::filesystem::create_directories(g_dir);
    testRoundTrip();
    testRebuild();
    testOldVersions();
    testManySurfaces();
    testDamaged();
    testSizes();
    testMaterials();
    std::filesystem::remove_all(g_dir);
    return report("files");
}

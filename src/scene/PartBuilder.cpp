#include "scene/PartBuilder.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace app
{

namespace ops = geometry::ops;
using geometry::Primitives;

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

ops::Outline toOutline(const std::vector<utils::math::Vec3f>& points)
{
    ops::Outline outline;
    outline.reserve(points.size());
    for (const auto& p : points)
        outline.push_back({p.x, -p.z});
    return outline;
}

namespace
{

// Extrude, Sweep and Loft: colours of the top (or end), bottom (or start) and sides
constexpr float kFaceColors[3][3] = {
    {0.92f, 0.76f, 0.35f}, {0.50f, 0.52f, 0.58f}, {0.20f, 0.72f, 0.85f}};

bool usesModelOps(const PartData& part)
{
    const ops::ShapeParams& s = part.params.shape;
    return part.primitiveType == PrimitiveType::Sweep ||
           part.primitiveType == PrimitiveType::Loft ||
           (part.primitiveType == PrimitiveType::Extrude &&
            (part.params.bevelWidth <= 0.0f || s.twistDeg != 0.0f || s.topScale != 1.0f));
}

ops::Result buildWithModelOps(const PartData& part, const ops::Context& ctx)
{
    const ops::Outline first = toOutline(part.sketchPoints);
    const ops::Outline second = toOutline(part.sketchPoints2);
    const auto& p = part.params;
    if (part.primitiveType == PrimitiveType::Sweep)
        return ops::sweep(first, second, p.shape, ctx);
    if (part.primitiveType == PrimitiveType::Loft)
        return ops::loft(first, second, p.height, p.shape, ctx);
    return ops::extrude(first, p.height, p.shape, ctx);
}

// The bevel and revolve builders have fixed tolerances made for parts of about a metre, so small
// outlines are built larger and shrunk afterwards
template <typename Build>
Primitives::MeshData buildEnlarged(const std::vector<utils::math::Vec3f>& outline,
                                   manifold::Manifold* solid, Build&& build)
{
    float x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f;
    if (!outline.empty())
    {
        x0 = x1 = outline[0].x;
        z0 = z1 = outline[0].z;
    }
    for (const auto& p : outline)
    {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        z0 = std::min(z0, p.z);
        z1 = std::max(z1, p.z);
    }
    const float extent = std::max(x1 - x0, z1 - z0);
    const float scale = extent > 1e-6f && extent < 0.5f ? 1.0f / extent : 1.0f;
    std::vector<utils::math::Vec3f> points = outline;
    for (auto& p : points)
        p = p * scale;
    Primitives::MeshData data = build(points, scale);
    if (scale != 1.0f)
    {
        for (auto& v : data.first)
            for (float& c : v.position)
                c /= scale;
        const double back = 1.0 / static_cast<double>(scale);
        *solid = solid->Scale({back, back, back});
    }
    return data;
}

Primitives::MeshData buildFromValues(PartData& part, manifold::Manifold& solid)
{
    const PrimitiveParams& p = part.params;
    switch (part.primitiveType)
    {
    case PrimitiveType::Box:
        solid = manifold::Manifold::Cube({p.width, p.height, p.depth}, true)
                    .Translate({0.0, p.height * 0.5, 0.0});
        return Primitives::createBox(p.width, p.height, p.depth);
    case PrimitiveType::Cylinder:
        solid = manifold::Manifold::Cylinder(p.height, p.radius, p.radius, p.segments, false)
                    .Rotate(-90.0, 0.0, 0.0);
        return Primitives::createCylinder(p.radius, p.height, static_cast<uint32_t>(p.segments));
    case PrimitiveType::Sphere:
        solid = manifold::Manifold::Sphere(p.radius, p.segments).Translate({0.0, p.radius, 0.0});
        return Primitives::createSphere(p.radius, static_cast<uint32_t>(p.segments * 3 / 4),
                                        static_cast<uint32_t>(p.segments));
    case PrimitiveType::Extrude:
        return buildEnlarged(part.sketchPoints, &solid,
                             [&](const auto& points, float scale)
                             {
                                 return Primitives::createExtrudedPolygon(points, p.height * scale,
                                                                          p.bevelWidth * scale,
                                                                          p.bevelSegments, &solid);
                             });
    case PrimitiveType::Revolve:
        if (part.sketchPoints.size() < 3)
        {
            part.sketchPoints = {
                {-0.4f, 0.0f, -0.6f}, {0.4f, 0.0f, -0.6f}, {0.4f, 0.0f, 0.6f}, {-0.4f, 0.0f, 0.6f}};
        }
        return buildEnlarged(part.sketchPoints, &solid,
                             [&](const auto& points, float scale)
                             {
                                 return Primitives::createRevolvedPolygon(
                                     points, p.revolveAngle, p.revolveSegments,
                                     p.revolveOffset * scale, &solid);
                             });
    case PrimitiveType::ArchWall:
        return Primitives::createArchWall(p.wallLength, p.wallThickness, p.wallHeight, &solid);
    case PrimitiveType::ArchDoor:
        return Primitives::createArchWallWithDoor(p.wallLength, p.wallThickness, p.wallHeight,
                                                  p.doorWidth, p.doorHeight, p.doorSwingAngle,
                                                  p.doorOffset, p.openingFrameWidth, &solid);
    case PrimitiveType::ArchWindow:
        return Primitives::createArchWallWithWindow(
            p.wallLength, p.wallThickness, p.wallHeight, p.windowWidth, p.windowHeight,
            p.windowSillHeight, p.windowOffset, p.openingFrameWidth, &solid);
    case PrimitiveType::ArchStair:
        return Primitives::createArchStaircase(p.stairSteps, p.stairRise, p.stairRun, p.stairWidth,
                                               &solid);
    case PrimitiveType::ArchRoof:
        return Primitives::createArchRoof(p.roofWidth, p.roofLength, p.roofRidgeHeight,
                                          p.roofOverhang, &solid);
    case PrimitiveType::Sweep:
    case PrimitiveType::Loft:
        break;  // buildWithModelOps()
    }
    return {};
}

// Parts of early versions that are a fixed combination of two shapes
Primitives::MeshData buildLegacyCombination(const PrimitiveParams& p)
{
    switch (p.csgMode)
    {
    case 1:
        return Primitives::createCsgDifference(p.width, p.height, p.depth, p.holeRadius,
                                               p.segments);
    case 2:
        return Primitives::createCsgUnion(p.width, p.height, p.depth, p.radius, p.segments);
    case 3:
        return Primitives::createCsgIntersection(p.width, p.height, p.depth, p.radius, p.segments);
    default:
        return Primitives::createHollowCylinder(p.radius, p.holeRadius, p.height, p.segments);
    }
}

void setMaterial(Vertex& v, const SurfaceMaterial& m)
{
    v.color[0] = m.color.x;
    v.color[1] = m.color.y;
    v.color[2] = m.color.z;
    v.pbr[0] = m.metallic;
    v.pbr[1] = m.roughness;
}

// Colours of the part and its surfaces on a fresh mesh
void paint(SceneObject& part)
{
    auto& materials = part.surfaceMaterials;
    const auto materialOf = [&materials](const Vertex& v) -> SurfaceMaterial*
    {
        const size_t sid = static_cast<size_t>(SceneObject::surfaceOf(v));
        return sid < materials.size() ? &materials[sid] : nullptr;
    };
    const SurfaceMaterial whole = getPresetMaterial(part.materialPreset, part.materialColor);
    for (Vertex& v : part.cpuVertices)
    {
        SurfaceMaterial* own = materialOf(v);
        // "Default (Multi-Face)" keeps the geometry's own colour
        if (part.materialPreset > 0 && !(own && own->preset == 0))
            setMaterial(v, whole);
        if (!own)
            continue;
        if (own->preset == 0)
            own->color = {v.color[0], v.color[1], v.color[2]};  // what the panel shows
        setMaterial(v, *own);
    }
    part.ensureSurfaceMaterials();
    if (part.isNegative)
        for (Vertex& v : part.cpuVertices)
        {
            v.color[0] = 0.95f;
            v.color[1] = 0.35f;
            v.color[2] = 0.30f;
        }
}

}  // namespace

static bool hasCurrentMesh(const SceneObject& part)
{
    return part.builtParams && *part.builtParams == part.params && !part.cpuVertices.empty();
}

bool isSlowToBuild(const SceneObject& part)
{
    if (part.params.csgMode != 0 || !usesModelOps(part) || hasCurrentMesh(part))
        return false;
    const ops::ShapeParams& s = part.params.shape;
    const size_t triangles =
        part.primitiveType == PrimitiveType::Sweep
            ? ops::estimateSweep(part.sketchPoints.size(), part.sketchPoints2.size(), s)
            : ops::estimateExtrude(part.sketchPoints.size(), s);
    return triangles > 6000;
}

BuildOutcome buildPart(SceneObject& part, const ops::Context& ctx)
{
    manifold::Manifold solid;
    Primitives::MeshData data;
    const int mode = part.params.csgMode;
    if (mode == 0 && usesModelOps(part) && hasCurrentMesh(part))
    {
        // Only the colours or Solid/Cut have changed
        solid = part.localManifold;
        data = {std::move(part.cpuVertices), std::move(part.cpuIndices)};
        for (Vertex& v : data.first)
            std::copy_n(kFaceColors[std::clamp(SceneObject::surfaceOf(v), 0, 2)], 3, v.color);
    }
    else if (mode == 0 && usesModelOps(part))
    {
        ops::Result r = buildWithModelOps(part, ctx);
        if (!r.ok())
            return {r.error, r.cancelled};
        const ops::DrawMesh mesh = ops::drawMesh(r.solid, r.faceIds);
        data = {Primitives::verticesOf(mesh, kFaceColors[2]), mesh.indices};
        for (Vertex& v : data.first)
            std::copy_n(kFaceColors[std::clamp(SceneObject::surfaceOf(v), 0, 2)], 3, v.color);
        solid = r.solid;
    }
    else if (mode == 0)
    {
        data = buildFromValues(part, solid);
        if (data.first.empty())
            return {"The outline needs at least 3 points that aren't on one line.", false};
    }
    else if (mode > 0)
    {
        data = buildLegacyCombination(part.params);
    }
    else
    {
        // A combined or imported part is its mesh. That still carries earlier paint: put the
        // default colour under "Default" surfaces.
        solid = part.localManifold;
        data = {std::move(part.cpuVertices), std::move(part.cpuIndices)};
        for (Vertex& v : data.first)
        {
            const size_t sid = static_cast<size_t>(SceneObject::surfaceOf(v));
            if (sid < part.surfaceMaterials.size() && part.surfaceMaterials[sid].preset == 0)
                std::copy_n(Primitives::kDefaultMeshColor, 3, v.color);
        }
    }
    part.localManifold = solid;
    part.cpuVertices = std::move(data.first);
    part.cpuIndices = std::move(data.second);
    part.builtParams = part.params;
    paint(part);
    part.updateAABB();
    buildWireframe(part);
    return {};
}

void buildWireframe(SceneObject& part)
{
    part.wireVertices.clear();
    part.wireIndices.clear();
    if (part.cpuVertices.empty())
        return;
    ops::EdgeMesh edges =
        ops::edgeMesh(part.cpuVertices[0].position, sizeof(Vertex) / sizeof(float),
                      part.cpuVertices.size(), part.cpuIndices);
    part.wireVertices.resize(edges.positions.size() / 3);
    for (size_t i = 0; i < part.wireVertices.size(); ++i)
    {
        Vertex& v = part.wireVertices[i];
        std::copy_n(&edges.positions[i * 3], 3, v.position);
        std::fill_n(v.normal, 3, 0.0f);  // drawn without light
        std::fill_n(v.color, 3, 0.95f);
    }
    part.wireIndices = std::move(edges.indices);
}

SolidWithMaterials worldSolid(const SceneObject& part)
{
    SolidWithMaterials out;
    const auto same = [](const SurfaceMaterial& a, const SurfaceMaterial& b)
    {
        return a.color.x == b.color.x && a.color.y == b.color.y && a.color.z == b.color.z &&
               a.metallic == b.metallic && a.roughness == b.roughness;
    };
    // Combined parts have no geometry colour to go back to, so a "Default" face takes the colour it
    // shows
    const auto fixed = [](SurfaceMaterial m)
    {
        if (m.preset == 0)
            m.preset = 8;
        return m;
    };
    const auto& materials = part.surfaceMaterials;
    const bool uniform = std::all_of(materials.begin(), materials.end(),
                                     [&](const auto& m) { return same(m, materials.front()); });
    if (!uniform && !part.cpuVertices.empty())
    {
        std::vector<uint32_t> surface(part.cpuIndices.size() / 3);
        for (size_t t = 0; t < surface.size(); ++t)
            surface[t] = static_cast<uint32_t>(
                SceneObject::surfaceOf(part.cpuVertices[part.cpuIndices[t * 3]]));
        std::vector<ops::MeshRun> runs;
        const ops::Solid local =
            ops::solidFromMesh(part.cpuVertices[0].position, sizeof(Vertex) / sizeof(float),
                               part.cpuVertices.size(), part.cpuIndices, &surface, &runs);
        if (!local.IsEmpty())
        {
            out.solid = part.toWorld(local);
            for (const ops::MeshRun& r : runs)
                if (r.value < materials.size())
                    out.faces.push_back({r.id, fixed(materials[r.value])});
            return out;
        }
    }
    const ops::Solid world = part.getWorldManifold();
    if (world.IsEmpty() || world.Status() != manifold::Manifold::Error::NoError)
        return out;
    out.solid = world.AsOriginal();
    if (!materials.empty())
        out.faces.push_back(
            {static_cast<uint32_t>(out.solid.OriginalID()), fixed(materials.front())});
    return out;
}

SceneObject combinedPart(const PartData& like, const ops::Solid& solid,
                         const std::vector<const SolidWithMaterials*>& sources)
{
    SceneObject part;
    part.name = like.name;
    part.isNegative = like.isNegative;
    part.isSelected = true;
    part.materialPreset = like.materialPreset;
    part.materialColor = like.materialColor;
    part.metallic = like.metallic;
    part.roughness = like.roughness;
    part.params.csgMode = -1;
    part.params.bimLayer = like.params.bimLayer;
    part.localManifold = solid;
    part.builtParams = part.params;

    std::unordered_map<uint32_t, SurfaceMaterial> known;
    for (const SolidWithMaterials* s : sources)
        for (const auto& f : s->faces)
            known[f.id] = f.material;
    SurfaceMaterial other = getPresetMaterial(8, like.materialColor);
    if (like.materialPreset > 0)
        other = getPresetMaterial(like.materialPreset, like.materialColor);
    else if (!sources.empty() && !sources.front()->faces.empty())
        other = sources.front()->faces.back().material;

    const ops::DrawMesh mesh = ops::drawMesh(solid);
    part.cpuVertices = Primitives::verticesOf(mesh, Primitives::kDefaultMeshColor);
    part.cpuIndices = mesh.indices;
    part.surfaceMaterials.assign(mesh.surfaceCount, other);
    for (size_t i = 0; i < mesh.surface.size(); ++i)
    {
        const auto it = known.find(mesh.originalId[i]);
        if (it != known.end())
            part.surfaceMaterials[mesh.surface[i]] = it->second;
    }
    paint(part);
    part.updateAABB();
    buildWireframe(part);
    return part;
}

bool insideScene(const SceneObject& part)
{
    const auto model = part.getModelMatrix();
    for (const Vertex& v : part.cpuVertices)
    {
        const auto p = model * utils::math::Vec3f(v.position[0], v.position[1], v.position[2]);
        const float far = std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
        if (!(far <= static_cast<float>(ops::kSceneLimit) + 0.001f))
            return false;
    }
    return true;
}

std::string notClosedMessage(const std::string& partName)
{
    return partName + " isn't a closed solid (its mesh has holes), so this tool can't change it.";
}

}  // namespace app

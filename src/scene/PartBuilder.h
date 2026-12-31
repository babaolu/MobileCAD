#pragma once

// Builds the mesh of a part and applies the modelling tools to parts. No Vulkan and no ImGui: all
// of it may run on the worker thread, and tests/ runs it on a laptop.

#include <cstdint>
#include <string>
#include <vector>

#include "geometry/ModelOps.h"
#include "scene/SceneTypes.h"

namespace app
{

// Material preset table; used by geometry rebuilds and the material panel
SurfaceMaterial getPresetMaterial(int preset, const utils::math::Vec3f& currentColor);

struct BuildOutcome
{
    std::string error;
    bool cancelled{false};
    bool ok() const { return error.empty() && !cancelled; }
};

// Mesh, bounds, materials and wireframe lines from the part's values. If that isn't possible the
// part keeps the mesh it had.
BuildOutcome buildPart(SceneObject& part, const geometry::ops::Context& ctx = {});
// Wireframe lines of the mesh the part has
void buildWireframe(SceneObject& part);
// Building it can take longer than a frame or two
bool isSlowToBuild(const SceneObject& part);

// Sketch points (x, z on the ground) as an outline for geometry::ops
geometry::ops::Outline toOutline(const std::vector<utils::math::Vec3f>& points);

// A part's solid in the scene. Its faces keep their materials through the modelling tools: each
// triangle of a result still knows the original ID of the face it came from.
struct SolidWithMaterials
{
    geometry::ops::Solid solid;  // empty: the part's mesh isn't closed
    struct Face
    {
        uint32_t id;
        SurfaceMaterial material;
    };
    std::vector<Face> faces;
};
SolidWithMaterials worldSolid(const SceneObject& part);

// The result of a tool as a combined part at the scene's centre. Name, material and Solid/Cut come
// from `like`; faces that belong to none of `sources` (a cut, the inside of a hollow part) get its
// material.
SceneObject combinedPart(const PartData& like, const geometry::ops::Solid& solid,
                         const std::vector<const SolidWithMaterials*>& sources);

// All of the part is within the 50 m the scene reaches from its centre
bool insideScene(const SceneObject& part);
inline constexpr const char* kOutsideScene =
    "The result would leave the scene, which ends 50 m from its centre.";

std::string notClosedMessage(const std::string& partName);

}  // namespace app

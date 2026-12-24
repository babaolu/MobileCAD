#pragma once

// 2D plan geometry of a part, in its local space. Shared by the blueprint overlay (Overlays.cpp)
// and the DXF export (ArchFormat.h) so that both always match the mesh.

#include <algorithm>
#include <cmath>

#include "scene/BimRules.h"
#include "scene/SceneTypes.h"

namespace app
{

// Door leaf and swing arc. The leaf mesh is hinged at the left jamb of the opening and turns
// towards local -Z.
struct DoorSwing
{
    float hingeX;
    float width;
    float angle;  // open angle in radians; the arc spans 0 to this

    // End of the leaf when it is open by `a` radians
    utils::math::Vec3f tip(float a) const
    {
        return {hingeX + width * std::cos(a), 0.0f, -width * std::sin(a)};
    }
};

inline DoorSwing doorSwing(const PrimitiveParams& p)
{
    constexpr float degToRad = 3.14159265358979323846f / 180.0f;
    const float width = p.doorWidth > 0.1f ? p.doorWidth : 0.90f;
    return {p.doorOffset - width * 0.5f, width, p.doorSwingAngle * degToRad};
}

}  // namespace app

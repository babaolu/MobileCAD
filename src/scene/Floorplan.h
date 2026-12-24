#pragma once

// 2D plan geometry of a part, in its local space. Shared by the blueprint overlay (Overlays.cpp)
// and the DXF export (ArchFormat.h) so that both always match the mesh.

#include <cmath>
#include <cstdio>
#include <string>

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

// Rectangle a part covers on the plan. Walls, door walls and window walls use their wall size (not
// the open leaf or the sill); every other part uses its bounds, which may be off-centre.
struct Footprint
{
    float x0;
    float x1;
    float z0;
    float z1;
    float y;            // lowest point of the part
    bool wall;          // an editable wall, door wall or window wall
    const char* layer;  // CAD layer of the part itself
};

inline const char* planLayer(PrimitiveType type)
{
    switch (type)
    {
    case PrimitiveType::ArchWall:
        return "A-WALL";
    case PrimitiveType::ArchDoor:
        return "A-DOOR";
    case PrimitiveType::ArchWindow:
        return "A-WIND";
    case PrimitiveType::ArchStair:
        return "A-STAIR";
    case PrimitiveType::ArchRoof:
        return "A-ROOF";
    default:
        return "3D-MESH";
    }
}

inline Footprint partFootprint(const SceneObject& obj)
{
    const PrimitiveType t = obj.primitiveType;
    const char* layer = planLayer(t);
    if (isEditableBim(obj) && (t == PrimitiveType::ArchWall || t == PrimitiveType::ArchDoor ||
                               t == PrimitiveType::ArchWindow))
    {
        const float hw = obj.params.wallLength * 0.5f;
        const float ht = obj.params.wallThickness * 0.5f;
        return {-hw, hw, -ht, ht, 0.0f, true, layer};
    }
    return {obj.aabbMin.x, obj.aabbMax.x, obj.aabbMin.z, obj.aabbMax.z,
            obj.aabbMin.y, false,         layer};
}

// "4.00 m" for a wall, "1.60 x 1.20 m" for any other part, with the part's scale applied
inline std::string footprintLabel(const Footprint& f, const SceneObject& obj)
{
    char buf[48];
    const float w = (f.x1 - f.x0) * obj.scale.x;
    if (f.wall)
        snprintf(buf, sizeof(buf), "%.2f m", w);
    else
        snprintf(buf, sizeof(buf), "%.2f x %.2f m", w, (f.z1 - f.z0) * obj.scale.z);
    return buf;
}

}  // namespace app

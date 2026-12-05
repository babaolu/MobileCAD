#include "scene/BimRules.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace app
{

namespace
{

// Smallest opening each wall type must be able to hold
constexpr float kDoorMinWidth = 0.40f;
constexpr float kDoorMinHeight = 1.50f;
constexpr float kWindowMinWidth = 0.30f;
constexpr float kWindowMinHeight = 0.30f;

BimRange range(float lo, float hi)
{
    return {lo, std::max(lo, hi)};  // never empty: the lower bound wins
}

bool isWallType(PrimitiveType t)
{
    return t == PrimitiveType::ArchWall || t == PrimitiveType::ArchDoor ||
           t == PrimitiveType::ArchWindow;
}

struct FieldInfo
{
    BimField field;
    const char* name;
    const char* unit;
};

float* fieldPtr(PrimitiveParams& p, BimField f)
{
    switch (f)
    {
    case BimField::WallLength:
        return &p.wallLength;
    case BimField::WallThickness:
        return &p.wallThickness;
    case BimField::WallHeight:
        return &p.wallHeight;
    case BimField::DoorWidth:
        return &p.doorWidth;
    case BimField::DoorHeight:
        return &p.doorHeight;
    case BimField::DoorOffset:
        return &p.doorOffset;
    case BimField::DoorSwing:
        return &p.doorSwingAngle;
    case BimField::WindowWidth:
        return &p.windowWidth;
    case BimField::WindowHeight:
        return &p.windowHeight;
    case BimField::WindowSill:
        return &p.windowSillHeight;
    case BimField::WindowOffset:
        return &p.windowOffset;
    case BimField::FrameWidth:
        return &p.openingFrameWidth;
    case BimField::StairRise:
        return &p.stairRise;
    case BimField::StairRun:
        return &p.stairRun;
    case BimField::StairWidth:
        return &p.stairWidth;
    case BimField::RoofWidth:
        return &p.roofWidth;
    case BimField::RoofLength:
        return &p.roofLength;
    case BimField::RoofRidge:
        return &p.roofRidgeHeight;
    case BimField::RoofOverhang:
        return &p.roofOverhang;
    case BimField::StairSteps:
        return nullptr;  // int field, handled separately
    }
    return nullptr;
}

// Fields of each type, in clamp order (each range depends only on fields listed before it)
std::vector<FieldInfo> fieldsFor(PrimitiveType t)
{
    std::vector<FieldInfo> f;
    if (isWallType(t))
    {
        f.push_back({BimField::WallLength, "wall length", "m"});
        f.push_back({BimField::WallThickness, "wall thickness", "m"});
        f.push_back({BimField::WallHeight, "wall height", "m"});
    }
    if (t == PrimitiveType::ArchDoor)
    {
        f.push_back({BimField::DoorWidth, "door width", "m"});
        f.push_back({BimField::DoorHeight, "door height", "m"});
        f.push_back({BimField::DoorOffset, "door offset", "m"});
        f.push_back({BimField::DoorSwing, "swing angle", "deg"});
    }
    if (t == PrimitiveType::ArchWindow)
    {
        f.push_back({BimField::WindowWidth, "window width", "m"});
        // sill before height: the sill keeps its place and the height gives way
        f.push_back({BimField::WindowSill, "sill height", "m"});
        f.push_back({BimField::WindowHeight, "window height", "m"});
        f.push_back({BimField::WindowOffset, "window offset", "m"});
    }
    if (t == PrimitiveType::ArchDoor || t == PrimitiveType::ArchWindow)
        f.push_back({BimField::FrameWidth, "frame width", "m"});
    if (t == PrimitiveType::ArchStair)
    {
        f.push_back({BimField::StairRise, "total rise", "m"});
        f.push_back({BimField::StairRun, "total run", "m"});
        f.push_back({BimField::StairWidth, "stair width", "m"});
    }
    if (t == PrimitiveType::ArchRoof)
    {
        f.push_back({BimField::RoofWidth, "roof width", "m"});
        f.push_back({BimField::RoofLength, "roof length", "m"});
        f.push_back({BimField::RoofRidge, "ridge height", "m"});
        f.push_back({BimField::RoofOverhang, "overhang", "m"});
    }
    return f;
}

}  // namespace

bool isBimType(PrimitiveType type)
{
    return isWallType(type) || type == PrimitiveType::ArchStair || type == PrimitiveType::ArchRoof;
}

bool isEditableBim(const SceneObject& obj)
{
    return isBimType(obj.primitiveType) && obj.params.csgMode != -1;
}

bool normalizeLegacyBim(SceneObject& obj)
{
    if (!isBimType(obj.primitiveType) || obj.params.csgMode <= 0)
        return false;
    obj.params.csgMode = 0;
    return true;
}

BimRange bimLimits(PrimitiveType type, const PrimitiveParams& p, BimField field)
{
    const float L = p.wallLength;
    const float H = p.wallHeight;
    switch (field)
    {
    case BimField::WallLength:
    {
        // long enough for the smallest opening of this wall type plus a pier on each side
        float lo = 0.30f;
        if (type == PrimitiveType::ArchDoor)
            lo = kDoorMinWidth + 2.0f * kBimPier;
        else if (type == PrimitiveType::ArchWindow)
            lo = kWindowMinWidth + 2.0f * kBimPier;
        return range(lo, 50.0f);
    }
    case BimField::WallThickness:
        return range(0.05f, 1.00f);
    case BimField::WallHeight:
    {
        float lo = 1.0f;
        if (type == PrimitiveType::ArchDoor)
            lo = std::max(lo, kDoorMinHeight + kBimLintel);
        return range(lo, 20.0f);
    }
    case BimField::DoorWidth:
        return range(kDoorMinWidth, L - 2.0f * kBimPier);
    case BimField::DoorHeight:
        return range(kDoorMinHeight, H - kBimLintel);
    case BimField::DoorOffset:
    {
        float b = std::max(0.0f, (L - p.doorWidth) * 0.5f - kBimPier);
        return range(-b, b);
    }
    case BimField::DoorSwing:
        return range(0.0f, 180.0f);
    case BimField::WindowWidth:
        return range(kWindowMinWidth, L - 2.0f * kBimPier);
    case BimField::WindowSill:
        return range(0.0f, H - kBimLintel - p.windowHeight);
    case BimField::WindowHeight:
        return range(kWindowMinHeight, H - kBimLintel - p.windowSillHeight);
    case BimField::WindowOffset:
    {
        float b = std::max(0.0f, (L - p.windowWidth) * 0.5f - kBimPier);
        return range(-b, b);
    }
    case BimField::FrameWidth:
    {
        float opening = type == PrimitiveType::ArchWindow ? p.windowWidth : p.doorWidth;
        return range(0.02f, std::min(0.15f, opening * 0.25f));
    }
    case BimField::StairSteps:
        return range(2.0f, 40.0f);
    case BimField::StairRise:
        return range(0.5f, 10.0f);
    case BimField::StairRun:
        return range(0.5f, 15.0f);
    case BimField::StairWidth:
        return range(0.6f, 5.0f);
    case BimField::RoofWidth:
        return range(1.0f, 30.0f);
    case BimField::RoofLength:
        return range(1.0f, 50.0f);
    case BimField::RoofRidge:
        return range(0.2f, 10.0f);
    case BimField::RoofOverhang:
        return range(0.0f, std::min(2.0f, std::min(p.roofWidth, p.roofLength) * 0.5f));
    }
    return {0.0f, 0.0f};
}

bool clampBimParams(PrimitiveType type, PrimitiveParams& p, std::vector<std::string>* notes)
{
    if (!isBimType(type))
        return false;
    bool changed = false;
    auto note = [&](const char* name, double from, double to, const char* unit, const char* fmt)
    {
        if (!notes)
            return;
        char buf[96];
        char a[24];
        char b[24];
        snprintf(a, sizeof(a), fmt, from);
        snprintf(b, sizeof(b), fmt, to);
        snprintf(buf, sizeof(buf), "%s %s -> %s %s", name, a, b, unit);
        notes->push_back(buf);
    };

    // Window sill special case: before the generic pass, leave room for the minimum height so
    // a shrinking wall lowers the window height rather than pushing the sill to zero
    if (type == PrimitiveType::ArchWindow)
    {
        float maxSill = std::max(0.0f, p.wallHeight - kBimLintel - kWindowMinHeight);
        if (p.windowSillHeight > maxSill)
        {
            note("sill height", p.windowSillHeight, maxSill, "m", "%.2f");
            p.windowSillHeight = maxSill;
            changed = true;
        }
    }

    for (const FieldInfo& f : fieldsFor(type))
    {
        float* v = fieldPtr(p, f.field);
        BimRange r = bimLimits(type, p, f.field);
        float c = std::clamp(*v, r.min, r.max);
        if (!std::isfinite(*v))
            c = r.min;
        // ignore float noise from the steppers (values are shown with 2-3 decimals)
        if (std::fabs(c - *v) > 1e-4f || !std::isfinite(*v))
        {
            note(f.name, *v, c, f.unit, f.field == BimField::DoorSwing ? "%.0f" : "%.2f");
            *v = c;
            changed = true;
        }
    }

    if (type == PrimitiveType::ArchStair)
    {
        BimRange r = bimLimits(type, p, BimField::StairSteps);
        int c = std::clamp(p.stairSteps, static_cast<int>(r.min), static_cast<int>(r.max));
        if (c != p.stairSteps)
        {
            note("step count", p.stairSteps, c, "", "%.0f");
            p.stairSteps = c;
            changed = true;
        }
    }
    return changed;
}

bool stairInComfortRange(const PrimitiveParams& p, float* riser, float* going)
{
    const int steps = std::max(1, p.stairSteps);
    *riser = p.stairRise / static_cast<float>(steps);
    *going = p.stairRun / static_cast<float>(steps);
    return *riser >= 0.15f && *riser <= 0.20f && *going >= 0.25f && *going <= 0.35f;
}

}  // namespace app

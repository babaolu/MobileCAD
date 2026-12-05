#pragma once

// Limits for architectural (BIM) element parameters, in one place: the UI steppers use
// bimLimits() for their ranges and clampBimParams() enforces the same rules on every change,
// load and restore. Primitives.h guards its builders independently so geometry stays valid.

#include <string>
#include <vector>

#include "scene/SceneTypes.h"

namespace app
{

constexpr float kBimPier = 0.10f;    // minimum wall left on each side of an opening (m)
constexpr float kBimLintel = 0.10f;  // minimum wall above an opening (m)

enum class BimField
{
    WallLength,
    WallThickness,
    WallHeight,
    DoorWidth,
    DoorHeight,
    DoorOffset,
    DoorSwing,
    WindowWidth,
    WindowHeight,
    WindowSill,
    WindowOffset,
    FrameWidth,
    StairSteps,
    StairRise,
    StairRun,
    StairWidth,
    RoofWidth,
    RoofLength,
    RoofRidge,
    RoofOverhang
};

struct BimRange
{
    float min;
    float max;
};

bool isBimType(PrimitiveType type);
// Editable BIM element: a BIM type whose geometry is still built from its parameters (not baked)
bool isEditableBim(const SceneObject& obj);

// Legacy files could store a BIM part with a CSG op (csgMode > 0), which the BIM inspector can't
// edit; reset it to a plain BIM element (csgMode 0). Returns true if it was changed.
bool normalizeLegacyBim(SceneObject& obj);

// Current allowed range of a field, given the element's other parameters (min <= max always)
BimRange bimLimits(PrimitiveType type, const PrimitiveParams& p, BimField field);

// Clamp every BIM field of `type` into its range (walls first, then openings). Appends one note
// per changed value, e.g. "door width 1.40 -> 1.20 m". Returns true if anything changed.
bool clampBimParams(PrimitiveType type, PrimitiveParams& p,
                    std::vector<std::string>* notes = nullptr);

// Comfort-range check for stairs: true when riser and going are inside the typical range
// (riser 0.15-0.20 m, going 0.25-0.35 m)
bool stairInComfortRange(const PrimitiveParams& p, float* riser, float* going);

}  // namespace app

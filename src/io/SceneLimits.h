#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace io
{

// Largest counts a project file may hold. Both formats check them when saving and when loading, so
// that nothing is ever saved that can't be opened again.
struct SceneLimits
{
    static constexpr size_t kMaxNameLength = 4095;
    static constexpr size_t kMaxPoints = 999'999;
    static constexpr size_t kMaxVertices = 4'999'999;
    static constexpr size_t kMaxIndices = 14'999'999;

    // A surface has at least one vertex of its own; 4096 were always allowed
    static constexpr size_t maxSurfaceMaterials(size_t vertexCount)
    {
        return std::max<size_t>(4096, vertexCount);
    }

    // Surface materials past the limit belong to no surface, so they are left out
    template <typename Part>
    static uint32_t savedSurfaceMaterials(const Part& part)
    {
        return static_cast<uint32_t>(
            std::min(part.surfaceMaterials.size(), maxSurfaceMaterials(part.cpuVertices.size())));
    }

    template <typename Part>
    static bool canSave(const Part& part)
    {
        return part.name.size() <= kMaxNameLength &&
               part.params.bimLayer.size() <= kMaxNameLength &&
               part.sketchPoints.size() <= kMaxPoints && part.sketchPoints2.size() <= kMaxPoints &&
               part.cpuVertices.size() <= kMaxVertices && part.cpuIndices.size() <= kMaxIndices;
    }

    // Every triangle corner must be a vertex of the part
    template <typename Part>
    static bool validMesh(const Part& part)
    {
        const size_t n = part.cpuVertices.size();
        return std::all_of(part.cpuIndices.begin(), part.cpuIndices.end(),
                           [n](uint32_t i) { return i < n; });
    }
};

}  // namespace io

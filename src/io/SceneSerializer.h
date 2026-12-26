#pragma once

#include <android/log.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "geometry/ModelOps.h"
#include "io/SceneLimits.h"

namespace io
{

class SceneSerializer
{
   public:
    static constexpr uint32_t MCAD_MAGIC = 0x4441434D;  // 'M', 'C', 'A', 'D'
    static constexpr uint32_t MCAD_VERSION = 5;
    static constexpr uint32_t kMaxStringLen = SceneLimits::kMaxNameLength + 1;

    template <typename SceneObjectType>
    static bool saveWorkspace(const std::string& filepath,
                              const std::vector<SceneObjectType>& objects)
    {
        if (!std::all_of(objects.begin(), objects.end(),
                         [](const auto& o) { return SceneLimits::canSave(o); }))
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                                "SceneSerializer: a part is too large for a project file");
            return false;
        }
        try
        {
            std::filesystem::path p(filepath);
            if (p.has_parent_path())
            {
                std::filesystem::create_directories(p.parent_path());
            }
        }
        catch (const std::exception& e)
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD", "Failed to create directory: %s",
                                e.what());
        }

        std::ofstream file(filepath, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                                "SceneSerializer: Cannot open %s for saving", filepath.c_str());
            return false;
        }

        // 1. Header
        file.write(reinterpret_cast<const char*>(&MCAD_MAGIC), sizeof(MCAD_MAGIC));
        file.write(reinterpret_cast<const char*>(&MCAD_VERSION), sizeof(MCAD_VERSION));

        // 2. Object Count
        uint32_t objCount = static_cast<uint32_t>(objects.size());
        file.write(reinterpret_cast<const char*>(&objCount), sizeof(objCount));

        // 3. Serialize each object
        for (const auto& obj : objects)
        {
            // Name
            uint32_t nameLen = static_cast<uint32_t>(obj.name.size());
            file.write(reinterpret_cast<const char*>(&nameLen), sizeof(nameLen));
            if (nameLen > 0)
            {
                file.write(obj.name.data(), nameLen);
            }

            // Primitive Type
            int32_t primType = static_cast<int32_t>(obj.primitiveType);
            file.write(reinterpret_cast<const char*>(&primType), sizeof(primType));

            // Params (Field-by-field for binary stability)
            file.write(reinterpret_cast<const char*>(&obj.params.width), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.params.height), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.params.depth), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.params.radius), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.params.holeRadius), sizeof(float));
            int32_t segs = static_cast<int32_t>(obj.params.segments);
            file.write(reinterpret_cast<const char*>(&segs), sizeof(int32_t));
            int32_t csg = static_cast<int32_t>(obj.params.csgMode);
            file.write(reinterpret_cast<const char*>(&csg), sizeof(int32_t));
            file.write(reinterpret_cast<const char*>(&obj.params.bevelWidth), sizeof(float));
            int32_t bSegs = static_cast<int32_t>(obj.params.bevelSegments);
            file.write(reinterpret_cast<const char*>(&bSegs), sizeof(int32_t));
            file.write(reinterpret_cast<const char*>(&obj.params.revolveAngle), sizeof(float));
            int32_t rSegs = static_cast<int32_t>(obj.params.revolveSegments);
            file.write(reinterpret_cast<const char*>(&rSegs), sizeof(int32_t));
            file.write(reinterpret_cast<const char*>(&obj.params.revolveOffset), sizeof(float));

            // Position, Rotation, Scale
            file.write(reinterpret_cast<const char*>(&obj.position.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.position.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.position.z), sizeof(float));

            file.write(reinterpret_cast<const char*>(&obj.rotationDeg.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.rotationDeg.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.rotationDeg.z), sizeof(float));

            file.write(reinterpret_cast<const char*>(&obj.scale.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.scale.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.scale.z), sizeof(float));

            // Flags
            uint8_t flags[2] = {static_cast<uint8_t>(obj.isSelected ? 1 : 0),
                                static_cast<uint8_t>(obj.isNegative ? 1 : 0)};
            file.write(reinterpret_cast<const char*>(flags), 2);

            // Material properties (MCAD_VERSION >= 2)
            int32_t matPreset = static_cast<int32_t>(obj.materialPreset);
            file.write(reinterpret_cast<const char*>(&matPreset), sizeof(matPreset));
            file.write(reinterpret_cast<const char*>(&obj.materialColor.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.materialColor.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.materialColor.z), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.metallic), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.roughness), sizeof(float));

            // AABB
            file.write(reinterpret_cast<const char*>(&obj.aabbMin.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.aabbMin.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.aabbMin.z), sizeof(float));

            file.write(reinterpret_cast<const char*>(&obj.aabbMax.x), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.aabbMax.y), sizeof(float));
            file.write(reinterpret_cast<const char*>(&obj.aabbMax.z), sizeof(float));

            // Sketch points
            uint32_t spCount = static_cast<uint32_t>(obj.sketchPoints.size());
            file.write(reinterpret_cast<const char*>(&spCount), sizeof(spCount));
            for (const auto& sp : obj.sketchPoints)
            {
                file.write(reinterpret_cast<const char*>(&sp.x), sizeof(float));
                file.write(reinterpret_cast<const char*>(&sp.y), sizeof(float));
                file.write(reinterpret_cast<const char*>(&sp.z), sizeof(float));
            }

            // CPU Vertices
            uint32_t vCount = static_cast<uint32_t>(obj.cpuVertices.size());
            file.write(reinterpret_cast<const char*>(&vCount), sizeof(vCount));
            if (vCount > 0)
            {
                file.write(reinterpret_cast<const char*>(obj.cpuVertices.data()),
                           vCount * sizeof(obj.cpuVertices[0]));
            }

            // CPU Indices
            uint32_t idxCount = static_cast<uint32_t>(obj.cpuIndices.size());
            file.write(reinterpret_cast<const char*>(&idxCount), sizeof(idxCount));
            if (idxCount > 0)
            {
                file.write(reinterpret_cast<const char*>(obj.cpuIndices.data()),
                           idxCount * sizeof(uint32_t));
            }

            // Architectural BIM params (MCAD_VERSION >= 3)
            const auto& prm = obj.params;
            writePod(file, prm.wallLength);
            writePod(file, prm.wallThickness);
            writePod(file, prm.wallHeight);
            writePod(file, prm.doorWidth);
            writePod(file, prm.doorHeight);
            writePod(file, prm.doorSwingAngle);
            writePod(file, prm.windowWidth);
            writePod(file, prm.windowHeight);
            writePod(file, prm.windowSillHeight);
            writePod(file, static_cast<int32_t>(prm.stairSteps));
            writePod(file, prm.stairRise);
            writePod(file, prm.stairRun);
            writePod(file, prm.stairWidth);
            writePod(file, prm.roofWidth);
            writePod(file, prm.roofLength);
            writePod(file, prm.roofRidgeHeight);
            writePod(file, prm.roofOverhang);
            writeString(file, prm.bimLayer);

            // Per-surface materials (MCAD_VERSION >= 3)
            const uint32_t materialCount = SceneLimits::savedSurfaceMaterials(obj);
            writePod(file, materialCount);
            for (uint32_t m = 0; m < materialCount; ++m)
            {
                const auto& sm = obj.surfaceMaterials[m];
                writePod(file, sm.color.x);
                writePod(file, sm.color.y);
                writePod(file, sm.color.z);
                writePod(file, sm.metallic);
                writePod(file, sm.roughness);
                writePod(file, static_cast<int32_t>(sm.preset));
            }
            writePod(file, static_cast<int32_t>(obj.selectedSurfaceId));

            // Opening placement (MCAD_VERSION >= 4)
            writePod(file, prm.doorOffset);
            writePod(file, prm.windowOffset);
            writePod(file, prm.openingFrameWidth);

            // Twist, taper, Sweep, Loft and the second outline (MCAD_VERSION >= 5)
            geometry::ops::forEachField(prm.shape,
                                        [&file](const auto& value) { writePod(file, value); });
            writePod(file, static_cast<uint32_t>(obj.sketchPoints2.size()));
            for (const auto& sp : obj.sketchPoints2)
            {
                writePod(file, sp.x);
                writePod(file, sp.y);
                writePod(file, sp.z);
            }
        }

        file.close();
        if (!file)
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                                "SceneSerializer: Write error while saving %s", filepath.c_str());
            return false;
        }
        __android_log_print(ANDROID_LOG_INFO, "MobileCAD",
                            "SceneSerializer: Saved %u objects to %s", objCount, filepath.c_str());
        return true;
    }

    template <typename SceneObjectType>
    static bool loadWorkspace(const std::string& filepath, std::vector<SceneObjectType>& outObjects)
    {
        std::ifstream file(filepath, std::ios::binary);
        if (!file.is_open())
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                                "SceneSerializer: Cannot open %s for loading", filepath.c_str());
            return false;
        }

        uint32_t magic = 0;
        uint32_t version = 0;
        file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
        file.read(reinterpret_cast<char*>(&version), sizeof(version));

        if (!file || magic != MCAD_MAGIC || version < 1 || version > MCAD_VERSION)
        {
            __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                                "SceneSerializer: Invalid MCAD file (magic=0x%08X ver=%u)", magic,
                                version);
            return false;
        }

        uint32_t objCount = 0;
        if (!readPod(file, objCount))
        {
            return failTruncated(filepath);
        }

        std::vector<SceneObjectType> loadedObjects;
        loadedObjects.reserve(std::min<uint32_t>(objCount, 4096));

        for (uint32_t i = 0; i < objCount; ++i)
        {
            SceneObjectType obj;

            // Name
            uint32_t nameLen = 0;
            file.read(reinterpret_cast<char*>(&nameLen), sizeof(nameLen));
            if (!file || nameLen >= kMaxStringLen)
            {
                return failTruncated(filepath);
            }
            if (nameLen > 0)
            {
                obj.name.resize(nameLen);
                file.read(&obj.name[0], nameLen);
            }

            // Primitive Type
            int32_t primType = 0;
            file.read(reinterpret_cast<char*>(&primType), sizeof(primType));
            obj.primitiveType = static_cast<decltype(obj.primitiveType)>(primType);

            // Params
            file.read(reinterpret_cast<char*>(&obj.params.width), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.params.height), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.params.depth), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.params.radius), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.params.holeRadius), sizeof(float));
            int32_t segs = 32;
            file.read(reinterpret_cast<char*>(&segs), sizeof(int32_t));
            obj.params.segments = segs;
            int32_t csg = 0;
            file.read(reinterpret_cast<char*>(&csg), sizeof(int32_t));
            obj.params.csgMode = csg;
            file.read(reinterpret_cast<char*>(&obj.params.bevelWidth), sizeof(float));
            int32_t bSegs = 1;
            file.read(reinterpret_cast<char*>(&bSegs), sizeof(int32_t));
            obj.params.bevelSegments = bSegs;
            file.read(reinterpret_cast<char*>(&obj.params.revolveAngle), sizeof(float));
            int32_t rSegs = 36;
            file.read(reinterpret_cast<char*>(&rSegs), sizeof(int32_t));
            obj.params.revolveSegments = rSegs;
            file.read(reinterpret_cast<char*>(&obj.params.revolveOffset), sizeof(float));

            // Position, Rotation, Scale
            file.read(reinterpret_cast<char*>(&obj.position.x), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.position.y), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.position.z), sizeof(float));

            file.read(reinterpret_cast<char*>(&obj.rotationDeg.x), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.rotationDeg.y), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.rotationDeg.z), sizeof(float));

            file.read(reinterpret_cast<char*>(&obj.scale.x), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.scale.y), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.scale.z), sizeof(float));

            // Flags
            uint8_t flags[2] = {0, 0};
            file.read(reinterpret_cast<char*>(flags), 2);
            obj.isSelected = (flags[0] != 0);
            obj.isNegative = (flags[1] != 0);

            // Material properties (MCAD_VERSION >= 2)
            if (version >= 2)
            {
                int32_t matPreset = 0;
                file.read(reinterpret_cast<char*>(&matPreset), sizeof(matPreset));
                obj.materialPreset = static_cast<int>(matPreset);
                file.read(reinterpret_cast<char*>(&obj.materialColor.x), sizeof(float));
                file.read(reinterpret_cast<char*>(&obj.materialColor.y), sizeof(float));
                file.read(reinterpret_cast<char*>(&obj.materialColor.z), sizeof(float));
                file.read(reinterpret_cast<char*>(&obj.metallic), sizeof(float));
                file.read(reinterpret_cast<char*>(&obj.roughness), sizeof(float));
            }
            else
            {
                obj.materialPreset = 0;
                obj.materialColor = {0.75f, 0.78f, 0.82f};
                obj.metallic = 0.35f;
                obj.roughness = 0.40f;
            }

            // AABB
            file.read(reinterpret_cast<char*>(&obj.aabbMin.x), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.aabbMin.y), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.aabbMin.z), sizeof(float));

            file.read(reinterpret_cast<char*>(&obj.aabbMax.x), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.aabbMax.y), sizeof(float));
            file.read(reinterpret_cast<char*>(&obj.aabbMax.z), sizeof(float));

            // Sketch points
            uint32_t spCount = 0;
            file.read(reinterpret_cast<char*>(&spCount), sizeof(spCount));
            if (!file || spCount > SceneLimits::kMaxPoints)
            {
                return failTruncated(filepath);
            }
            if (spCount > 0)
            {
                obj.sketchPoints.resize(spCount);
                for (size_t s = 0; s < spCount; ++s)
                {
                    file.read(reinterpret_cast<char*>(&obj.sketchPoints[s].x), sizeof(float));
                    file.read(reinterpret_cast<char*>(&obj.sketchPoints[s].y), sizeof(float));
                    file.read(reinterpret_cast<char*>(&obj.sketchPoints[s].z), sizeof(float));
                }
            }

            // CPU Vertices
            uint32_t vCount = 0;
            file.read(reinterpret_cast<char*>(&vCount), sizeof(vCount));
            if (!file || vCount > SceneLimits::kMaxVertices)
            {
                return failTruncated(filepath);
            }
            if (vCount > 0)
            {
                obj.cpuVertices.resize(vCount);
                file.read(reinterpret_cast<char*>(obj.cpuVertices.data()),
                          vCount * sizeof(obj.cpuVertices[0]));
            }

            // CPU Indices
            uint32_t idxCount = 0;
            file.read(reinterpret_cast<char*>(&idxCount), sizeof(idxCount));
            if (!file || idxCount > SceneLimits::kMaxIndices)
            {
                return failTruncated(filepath);
            }
            if (idxCount > 0)
            {
                obj.cpuIndices.resize(idxCount);
                file.read(reinterpret_cast<char*>(obj.cpuIndices.data()),
                          idxCount * sizeof(uint32_t));
            }

            // Architectural BIM params + per-surface materials (MCAD_VERSION >= 3).
            // v1/v2 files keep the PrimitiveParams defaults.
            if (version >= 3)
            {
                auto& prm = obj.params;
                int32_t stairSteps = 0;
                uint32_t smCount = 0;
                bool ok = readPod(file, prm.wallLength) && readPod(file, prm.wallThickness) &&
                          readPod(file, prm.wallHeight) && readPod(file, prm.doorWidth) &&
                          readPod(file, prm.doorHeight) && readPod(file, prm.doorSwingAngle) &&
                          readPod(file, prm.windowWidth) && readPod(file, prm.windowHeight) &&
                          readPod(file, prm.windowSillHeight) && readPod(file, stairSteps) &&
                          readPod(file, prm.stairRise) && readPod(file, prm.stairRun) &&
                          readPod(file, prm.stairWidth) && readPod(file, prm.roofWidth) &&
                          readPod(file, prm.roofLength) && readPod(file, prm.roofRidgeHeight) &&
                          readPod(file, prm.roofOverhang) && readString(file, prm.bimLayer) &&
                          readPod(file, smCount) &&
                          smCount <= SceneLimits::maxSurfaceMaterials(vCount);
                if (!ok)
                {
                    return failTruncated(filepath);
                }
                prm.stairSteps = static_cast<int>(stairSteps);

                obj.surfaceMaterials.resize(smCount);
                for (auto& sm : obj.surfaceMaterials)
                {
                    int32_t preset = 0;
                    if (!(readPod(file, sm.color.x) && readPod(file, sm.color.y) &&
                          readPod(file, sm.color.z) && readPod(file, sm.metallic) &&
                          readPod(file, sm.roughness) && readPod(file, preset)))
                    {
                        return failTruncated(filepath);
                    }
                    sm.preset = static_cast<int>(preset);
                }

                int32_t selectedSurfaceId = -1;
                if (!readPod(file, selectedSurfaceId))
                {
                    return failTruncated(filepath);
                }
                obj.selectedSurfaceId = static_cast<int>(selectedSurfaceId);
            }

            // Opening placement (MCAD_VERSION >= 4); older files keep the defaults 0, 0, 0.05
            if (version >= 4)
            {
                auto& prm = obj.params;
                if (!(readPod(file, prm.doorOffset) && readPod(file, prm.windowOffset) &&
                      readPod(file, prm.openingFrameWidth)))
                {
                    return failTruncated(filepath);
                }
            }

            // Twist, taper, Sweep, Loft and the second outline (MCAD_VERSION >= 5)
            if (version >= 5)
            {
                bool ok = true;
                geometry::ops::forEachField(obj.params.shape,
                                            [&](auto& value) { ok = ok && readPod(file, value); });
                uint32_t count = 0;
                if (!ok || !readPod(file, count) || count > SceneLimits::kMaxPoints)
                {
                    return failTruncated(filepath);
                }
                obj.sketchPoints2.resize(count);
                for (auto& sp : obj.sketchPoints2)
                {
                    if (!(readPod(file, sp.x) && readPod(file, sp.y) && readPod(file, sp.z)))
                    {
                        return failTruncated(filepath);
                    }
                }
                geometry::ops::clampShapeParams(obj.params.shape);
            }

            if (!file || !SceneLimits::validMesh(obj))
            {
                return failTruncated(filepath);
            }
            loadedObjects.push_back(std::move(obj));
        }

        file.close();
        outObjects = std::move(loadedObjects);
        __android_log_print(ANDROID_LOG_INFO, "MobileCAD",
                            "SceneSerializer: Loaded %u objects from %s", objCount,
                            filepath.c_str());
        return true;
    }

   private:
    template <typename T>
    static void writePod(std::ostream& os, const T& value)
    {
        os.write(reinterpret_cast<const char*>(&value), sizeof(T));
    }

    template <typename T>
    static bool readPod(std::istream& is, T& value)
    {
        is.read(reinterpret_cast<char*>(&value), sizeof(T));
        return static_cast<bool>(is);
    }

    static void writeString(std::ostream& os, const std::string& str)
    {
        uint32_t len = static_cast<uint32_t>(str.size());
        writePod(os, len);
        if (len > 0)
            os.write(str.data(), len);
    }

    static bool readString(std::istream& is, std::string& str)
    {
        uint32_t len = 0;
        if (!readPod(is, len) || len >= kMaxStringLen)
            return false;
        str.resize(len);
        if (len > 0)
            is.read(&str[0], len);
        return static_cast<bool>(is);
    }

    static bool failTruncated(const std::string& filepath)
    {
        __android_log_print(ANDROID_LOG_ERROR, "MobileCAD",
                            "SceneSerializer: Truncated or corrupt MCAD file %s", filepath.c_str());
        return false;
    }
};

}  // namespace io

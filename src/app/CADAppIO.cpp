#include <android/asset_manager.h>
#include <android/input.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_vulkan.h"
#include "imgui_internal.h"
#include "io/MeshImporter.h"
#include "io/SceneSerializer.h"
#include "scene/BimRules.h"
#include "utils/math/Mat4.h"

namespace app
{

// Write a project file without ever touching the existing one until the new one is complete:
// write(<path>.tmp), then rename over path. On any failure the old file stays and the .tmp is
// removed.
static bool writeProjectFile(const std::string& path,
                             const std::function<bool(const std::string&)>& write)
{
    const std::string tmpPath = path + ".tmp";
    try
    {
        if (write(tmpPath))
        {
            if (std::rename(tmpPath.c_str(), path.c_str()) == 0)
                return true;
            LOGE("Save: rename %s -> %s failed: %s", tmpPath.c_str(), path.c_str(),
                 strerror(errno));
        }
    }
    catch (const std::exception& e)
    {
        LOGE("Save: writing %s failed: %s", tmpPath.c_str(), e.what());
    }
    std::remove(tmpPath.c_str());
    return false;
}

bool CADApp::exportSTL()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No geometry";
        return false;
    }

    std::vector<Vertex> combinedVertices;
    std::vector<uint32_t> combinedIndices;

    for (const auto& obj : m_objects)
    {
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        uint32_t baseIndex = static_cast<uint32_t>(combinedVertices.size());
        auto model = obj.getModelMatrix();
        auto normalMatrix = model.inverted().transposed();

        for (const auto& v : obj.cpuVertices)
        {
            Vertex tv = v;
            utils::math::Vec3f pos{v.position[0], v.position[1], v.position[2]};
            auto tPos = model * pos;
            tv.position[0] = tPos.x;
            tv.position[1] = tPos.y;
            tv.position[2] = tPos.z;

            utils::math::Vec3f norm{v.normal[0], v.normal[1], v.normal[2]};
            auto tNorm = normalMatrix.transformDirection(norm).normalized();
            tv.normal[0] = tNorm.x;
            tv.normal[1] = tNorm.y;
            tv.normal[2] = tNorm.z;

            combinedVertices.push_back(tv);
        }

        for (uint32_t idx : obj.cpuIndices)
        {
            combinedIndices.push_back(baseIndex + idx);
        }
    }

    if (combinedVertices.empty() || combinedIndices.size() < 3)
    {
        m_exportStatus = "Export error: Empty assembly";
        return false;
    }

    uint32_t triCount = static_cast<uint32_t>(combinedIndices.size() / 3);
    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".stl";
    const std::string internalPath = m_uiConfig.dataDir + "/" + m_customFileName + ".stl";

    std::remove(downloadPath.c_str());
    bool ok = io::MeshExporter::exportBinarySTL(downloadPath, combinedVertices, combinedIndices);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %u tris (%zu parts) -> %s", triCount, m_objects.size(),
                 downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary export to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::MeshExporter::exportBinarySTL(internalPath, combinedVertices, combinedIndices);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %u tris (%zu parts) -> %s", triCount, m_objects.size(),
                 internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "Export failed (check permissions)";
    LOGE("Failed to export STL to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportOBJ()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    std::vector<io::MeshExporter::OBJMeshPart> parts;
    parts.reserve(m_objects.size());

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const auto& obj = m_objects[i];
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        io::MeshExporter::OBJMeshPart part;
        part.name = obj.name.empty() ? ("Part_" + std::to_string(i + 1)) : obj.name;
        part.indices = obj.cpuIndices;
        part.vertices.reserve(obj.cpuVertices.size());

        auto model = obj.getModelMatrix();
        auto normalMatrix = model.inverted().transposed();

        for (const auto& v : obj.cpuVertices)
        {
            Vertex tv = v;
            utils::math::Vec3f pos{v.position[0], v.position[1], v.position[2]};
            auto tPos = model * pos;
            tv.position[0] = tPos.x;
            tv.position[1] = tPos.y;
            tv.position[2] = tPos.z;

            utils::math::Vec3f norm{v.normal[0], v.normal[1], v.normal[2]};
            auto tNorm = normalMatrix.transformDirection(norm).normalized();
            tv.normal[0] = tNorm.x;
            tv.normal[1] = tNorm.y;
            tv.normal[2] = tNorm.z;

            part.vertices.push_back(tv);
        }

        parts.push_back(std::move(part));
    }

    if (parts.empty())
    {
        m_exportStatus = "Export error: Empty assembly";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".obj";
    const std::string internalPath = m_uiConfig.dataDir + "/" + m_customFileName + ".obj";

    std::remove(downloadPath.c_str());
    bool ok = io::MeshExporter::exportWavefrontOBJ(downloadPath, parts);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %zu OBJ parts -> %s", parts.size(),
                 downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary OBJ export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::MeshExporter::exportWavefrontOBJ(internalPath, parts);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %zu OBJ parts -> %s", parts.size(),
                 internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "OBJ export failed (check permissions)";
    LOGE("Failed to export OBJ to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportSTEP()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".step";
    const std::string internalPath = m_uiConfig.dataDir + "/" + m_customFileName + ".step";

    std::remove(downloadPath.c_str());
    bool ok = io::StepExporter::exportSTEP(downloadPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported ISO STEP -> %s", downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary STEP export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::StepExporter::exportSTEP(internalPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported ISO STEP -> %s", internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "STEP export failed (check permissions)";
    LOGE("Failed to export STEP to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportDXF()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".dxf";
    const std::string internalPath = m_uiConfig.dataDir + "/" + m_customFileName + ".dxf";

    std::remove(downloadPath.c_str());
    bool ok = io::ArchFormat::exportDXF(downloadPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported AutoCAD DXF -> %s", downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary DXF export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::ArchFormat::exportDXF(internalPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported AutoCAD DXF -> %s", internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "DXF export failed (check permissions)";
    LOGE("Failed to export DXF to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

static bool fileExists(const std::string& path)
{
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

CADApp::ProjectFormat CADApp::currentFormat() const
{
    return m_projectFile.ends_with(".mcadx") ? ProjectFormat::Mcadx : ProjectFormat::Mcad;
}

void CADApp::requestSave(ProjectFormat format)
{
    const std::string file =
        std::string(m_customFileName) + (format == ProjectFormat::Mcadx ? ".mcadx" : ".mcad");
    const std::string downloadPath = "/sdcard/Download/" + file;
    const std::string internalPath = m_uiConfig.dataDir + "/" + file;
    const bool ownFile = downloadPath == m_projectFile;
    const bool replacesOther =
        fileExists(downloadPath) || (fileExists(internalPath) && internalPath != m_projectFile);
    if (!m_objects.empty() && !ownFile && replacesOther)
    {
        m_pendingSave = format;
        m_replaceConfirmNeedOpen = true;
        return;
    }
    saveProject(format, false);
}

bool CADApp::saveWorkspace(bool replaceConfirmed)
{
    return saveProject(ProjectFormat::Mcad, replaceConfirmed);
}

bool CADApp::saveMCADX(bool replaceConfirmed)
{
    return saveProject(ProjectFormat::Mcadx, replaceConfirmed);
}

bool CADApp::saveProject(ProjectFormat format, bool replaceConfirmed)
{
    if (m_objects.empty())
    {
        m_projectStatus = "Save error: Scene is empty";
        showToast("Nothing to save: the scene is empty", true);
        return false;
    }

    const bool mcadx = format == ProjectFormat::Mcadx;
    const std::string file = std::string(m_customFileName) + (mcadx ? ".mcadx" : ".mcad");
    const std::string downloadPath = "/sdcard/Download/" + file;
    const std::string internalPath = m_uiConfig.dataDir + "/" + file;

    auto write = [this, mcadx](const std::string& path)
    {
        return mcadx ? io::ArchFormat::saveMCADX(path, m_objects, m_customFileName,
                                                 "MobileCAD User", settledCamera())
                     : io::SceneSerializer::saveWorkspace(path, m_objects);
    };
    auto saved = [&](const std::string& path)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Saved %zu %s -> %s", m_objects.size(),
                 mcadx ? "BIM parts" : "parts", path.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        m_projectFile = path;
        m_dirty = false;
        showToast(path == downloadPath ? "Saved " + file + " to Download"
                                       : "Saved " + file + " in the app's own storage",
                  false);
        return true;
    };

    if (writeProjectFile(downloadPath, write))
        return saved(downloadPath);

    LOGI("Primary save to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());

    if (!replaceConfirmed && internalPath != m_projectFile && fileExists(internalPath))
    {
        // An older internal copy with this name: ask before replacing it as well
        m_projectStatus = "Not saved: cannot write to Download";
        m_pendingSave = format;
        m_replaceConfirmNeedOpen = true;
        return false;
    }
    if (writeProjectFile(internalPath, write))
        return saved(internalPath);

    m_projectStatus =
        mcadx ? "MCADX Save failed (check permissions)" : "Save failed (check permissions)";
    showToast(m_projectStatus, true);
    LOGE("Failed to save project to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

// Replaces every part and rebuilds their meshes. If that throws, the old parts are put back.
void CADApp::replaceScene(std::vector<SceneObject> objects)
{
    const int oldSelected = m_selectedIndex;
    const bool oldDirty = m_dirty;
    std::swap(m_objects, objects);
    m_selectedIndex = m_objects.empty() ? -1 : 0;
    try
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (normalizeLegacyBim(m_objects[i]))
                LOGI("load: %s reset to an editable BIM part", m_objects[i].name.c_str());
            rebuildObjectGeometry(i);
        }
    }
    catch (...)
    {
        std::swap(m_objects, objects);
        m_selectedIndex = oldSelected;
        m_dirty = oldDirty;
        throw;
    }
    m_dirty = false;
}

bool CADApp::loadScene(const std::string& filepath)
{
    if (!m_vkContext)
        return false;

    std::vector<SceneObject> objects;
    if (!io::SceneSerializer::loadWorkspace(filepath, objects))
        return false;
    replaceScene(std::move(objects));
    m_projectStatus = "Loaded " + std::to_string(m_objects.size()) + " parts <- " + filepath;
    LOGI("%s", m_projectStatus.c_str());
    requestFitIfHidden(0);
    return true;
}

void CADApp::requestLoad(ProjectFormat format)
{
    const std::string file =
        std::string(m_customFileName) + (format == ProjectFormat::Mcadx ? ".mcadx" : ".mcad");
    std::vector<std::string> paths = {"/sdcard/Download/" + file, m_uiConfig.dataDir + "/" + file};

    // After a save that fell back to internal storage, the Download copy is the older one
    std::error_code downloadError;
    std::error_code internalError;
    const auto downloadTime = std::filesystem::last_write_time(paths[0], downloadError);
    const auto internalTime = std::filesystem::last_write_time(paths[1], internalError);
    if (!downloadError && !internalError && internalTime > downloadTime)
        std::swap(paths[0], paths[1]);
    requestLoad({format, std::move(paths), {}});
}

static std::string lowerExtension(const std::string& path)
{
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext;
}

void CADApp::requestLoadFile(const std::string& path)
{
    const bool mcadx = lowerExtension(path) == ".mcadx";
    requestLoad({mcadx ? ProjectFormat::Mcadx : ProjectFormat::Mcad, {path}, {}});
}

void CADApp::requestLoad(LoadRequest request)
{
    if (m_dirty)
    {
        m_pendingLoad = std::move(request);
        m_loadConfirmNeedOpen = true;
        return;
    }
    loadProject(request);
    discardTemporaryCopy(request);
}

void CADApp::discardTemporaryCopy(const LoadRequest& request)
{
    if (!request.pickedName.empty())
        std::remove(request.paths.front().c_str());
}

bool CADApp::hasOpenPopup() const
{
    return ImGui::GetCurrentContext() && !GImGui->OpenPopupStack.empty();
}

void CADApp::openPickedFile(const std::string& path, const std::string& displayName,
                            const std::string& error)
{
    const std::string ext = lowerExtension(displayName);
    if (error.empty() && (ext == ".mcad" || ext == ".mcadx"))
    {
        requestLoad(
            {ext == ".mcadx" ? ProjectFormat::Mcadx : ProjectFormat::Mcad, {path}, displayName});
        return;
    }
    // The window was recreated behind the picker: show the result again
    m_showProjectStatus = true;
    if (!error.empty())
    {
        m_projectStatus = error;
        return;
    }
    if (ext == ".stl" || ext == ".obj")
    {
        importMeshFile(path);
        m_projectStatus = m_importStatus;  // shown next to the button
    }
    else
    {
        m_projectStatus =
            "Can't open " + displayName + ". Choose a .mcad, .mcadx, .stl or .obj file.";
    }
    std::remove(path.c_str());
}

bool CADApp::loadProject(const LoadRequest& request)
{
    if (!m_vkContext)
        return false;

    m_showProjectStatus = !request.pickedName.empty();
    const bool mcadx = request.format == ProjectFormat::Mcadx;
    std::string error;  // of the first copy that exists
    auto fail = [&error](const std::string& path, const char* message)
    {
        LOGE("load: %s: %s", path.c_str(), message);
        if (error.empty())
            error = message;
    };
    for (const std::string& path : request.paths)
    {
        if (!fileExists(path))
            continue;
        if (!std::ifstream(path, std::ios::binary).is_open())
        {
            fail(path, "Can't read this file. Use Open file... to choose it.");
            continue;
        }
        try
        {
            std::vector<SceneObject> objects;
            rendering::Camera camera = m_camera;
            const bool ok = mcadx ? io::ArchFormat::loadMCADX(path, objects, camera)
                                  : io::SceneSerializer::loadWorkspace(path, objects);
            if (!ok)
            {
                fail(path, mcadx ? "Load failed: Invalid .mcadx container"
                                 : "Load failed: Cannot parse .mcad file");
                continue;
            }
            replaceScene(std::move(objects));
            stopCameraMove();
            m_camera = camera;
            requestFitIfHidden(0);
        }
        catch (const std::exception& e)  // a damaged file can ask for absurd sizes
        {
            LOGE("load: %s: %s", path.c_str(), e.what());
            fail(path, "Load failed: The file is damaged");
            continue;
        }

        // Undo must not bring the previous project back under this one's name
        m_undoStack.clear();
        m_redoStack.clear();
        // A picked file is only a temporary copy, so the next save must ask before replacing
        // anything
        const bool picked = !request.pickedName.empty();
        const std::string& source = picked ? request.pickedName : path;
        setCustomFileName(std::filesystem::path(source).stem().string().c_str());
        m_projectFile = picked ? "" : path;

        char buf[256];
        snprintf(buf, sizeof(buf), "Loaded %zu %s <- %s", m_objects.size(),
                 mcadx ? "BIM parts" : "parts", source.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        return true;
    }
    if (error.empty())
        fail(request.paths.empty() ? "" : request.paths.front(), "Load failed: File not found");
    m_projectStatus = error;
    return false;
}

bool CADApp::importMeshFile(const std::string& filepath)
{
    if (!m_vkContext)
        return false;

    if (!std::filesystem::exists(filepath))
    {
        m_importStatus = "Import failed: File not found";
        LOGE("importMeshFile: file not found: %s", filepath.c_str());
        return false;
    }

    std::vector<rendering::Vertex> vertices;
    std::vector<uint32_t> indices;

    bool ok = io::MeshImporter::importMesh(filepath, vertices, indices);
    if (!ok || vertices.empty() || indices.size() < 3)
    {
        m_importStatus = "Import failed: Invalid or empty mesh";
        LOGE("importMeshFile: failed to parse %s", filepath.c_str());
        return false;
    }

    // Auto-Centering and Millimeter Auto-Scaling
    float minX = 1e9f, maxX = -1e9f;
    float minY = 1e9f, maxY = -1e9f;
    float minZ = 1e9f, maxZ = -1e9f;

    for (const auto& v : vertices)
    {
        minX = std::min(minX, v.position[0]);
        maxX = std::max(maxX, v.position[0]);
        minY = std::min(minY, v.position[1]);
        maxY = std::max(maxY, v.position[1]);
        minZ = std::min(minZ, v.position[2]);
        maxZ = std::max(maxZ, v.position[2]);
    }

    float dimX = maxX - minX;
    float dimY = maxY - minY;
    float dimZ = maxZ - minZ;
    float maxDim = std::max({dimX, dimY, dimZ});

    float scaleFactor = 1.0f;
    if (maxDim > 15.0f)
    {
        scaleFactor = 3.0f / maxDim;
        LOGI("importMeshFile: auto-scaling millimeter model (maxDim=%.1f, scaleFactor=%.4f)",
             maxDim, scaleFactor);
    }

    float centerX = (minX + maxX) * 0.5f;
    float centerZ = (minZ + maxZ) * 0.5f;
    float baseY = minY;

    for (auto& v : vertices)
    {
        v.position[0] = (v.position[0] - centerX) * scaleFactor;
        v.position[1] = (v.position[1] - baseY) * scaleFactor;
        v.position[2] = (v.position[2] - centerZ) * scaleFactor;
    }

    geometry::Primitives::assignSurfaceClusters(vertices, indices);

    pushUndoState();

    for (auto& obj : m_objects)
    {
        obj.isSelected = false;
    }

    SceneObject newObj;
    std::string stem = std::filesystem::path(filepath).stem().string();
    if (stem.empty())
        stem = "Imported_" + std::to_string(m_objects.size() + 1);
    newObj.name = stem;
    newObj.primitiveType = PrimitiveType::Box;
    newObj.params.csgMode = -1;  // Baked / Custom mesh
    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.materialPreset = 0;
    newObj.materialColor = {0.75f, 0.78f, 0.82f};
    newObj.metallic = 0.35f;
    newObj.roughness = 0.40f;

    newObj.cpuVertices = std::move(vertices);
    newObj.cpuIndices = std::move(indices);
    newObj.ensureSurfaceMaterials();
    newObj.updateAABB();

    // Watertight manifold building for CSG & Caliper compatibility
    newObj.localManifold = newObj.buildManifoldFromMesh();

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
        device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
    auto wireLines =
        geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
    newObj.wireframeMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

    auto selectedWireLines = wireLines;
    for (auto& v : selectedWireLines)
    {
        v.color[0] = 1.0f;
        v.color[1] = 0.78f;
        v.color[2] = 0.10f;
    }
    newObj.selectedWireframeMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    requestFitIfHidden(m_objects.size() - 1);

    uint32_t numTris = static_cast<uint32_t>(m_objects.back().cpuIndices.size() / 3);
    char outBuf[256];
    snprintf(outBuf, sizeof(outBuf), "Imported %s (%u tris)", stem.c_str(), numTris);
    m_importStatus = outBuf;
    LOGI("%s", outBuf);
    return true;
}

void CADApp::refreshDiscoveredFiles()
{
    m_discoveredMeshFiles.clear();
    const std::vector<std::string> scanDirs = {"/sdcard/Download", m_uiConfig.dataDir};

    for (const auto& dirPath : scanDirs)
    {
        try
        {
            if (std::filesystem::exists(dirPath))
            {
                for (const auto& entry : std::filesystem::directory_iterator(dirPath))
                {
                    if (entry.is_regular_file())
                    {
                        const std::string ext = lowerExtension(entry.path().string());
                        if (ext == ".stl" || ext == ".obj" || ext == ".mcad" || ext == ".mcadx")
                        {
                            m_discoveredMeshFiles.push_back(entry.path().string());
                        }
                    }
                }
            }
        }
        catch (const std::exception& e)
        {
            LOGE("refreshDiscoveredFiles: error scanning %s: %s", dirPath.c_str(), e.what());
        }
    }

    std::sort(m_discoveredMeshFiles.begin(), m_discoveredMeshFiles.end());
    m_selectedMeshFileIdx = 0;

    if (!m_discoveredMeshFiles.empty())
    {
        m_importStatus =
            "Found " + std::to_string(m_discoveredMeshFiles.size()) + " CAD / mesh file(s)";
    }
    else
    {
        m_importStatus = "No .mcad, .mcadx, .stl, or .obj files found in /sdcard/Download/";
    }
    LOGI("%s", m_importStatus.c_str());
}

void CADApp::setCustomFileName(const char* name)
{
    if (!name || name[0] == '\0')
    {
        strncpy(m_customFileName, "my_cad_project", sizeof(m_customFileName) - 1);
        m_customFileName[sizeof(m_customFileName) - 1] = '\0';
        return;
    }

    std::string sanitized;
    sanitized.reserve(strlen(name));
    for (const char* p = name; *p != '\0'; ++p)
    {
        char c = *p;
        if (c == ' ' || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
            c == '<' || c == '>' || c == '|')
        {
            sanitized += '_';
        }
        else
        {
            sanitized += c;
        }
    }
    if (sanitized.empty())
        sanitized = "my_cad_project";

    strncpy(m_customFileName, sanitized.c_str(), sizeof(m_customFileName) - 1);
    m_customFileName[sizeof(m_customFileName) - 1] = '\0';
    LOGI("project name: %s", m_customFileName);
}

}  // namespace app

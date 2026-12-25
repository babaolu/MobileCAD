// Exports: STL, OBJ, STEP and DXF into Download, or into the app's own storage if that fails

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "io/ArchFormat.h"
#include "io/MeshExporter.h"
#include "io/StepExporter.h"

namespace app
{

const char* CADApp::exportExtension(ExportFormat format)
{
    switch (format)
    {
    case ExportFormat::Stl:
        return ".stl";
    case ExportFormat::Obj:
        return ".obj";
    case ExportFormat::Step:
        return ".step";
    case ExportFormat::Dxf:
        return ".dxf";
    case ExportFormat::None:
        break;
    }
    return "";
}

// The part's vertices in world space
static std::vector<Vertex> worldVertices(const SceneObject& obj)
{
    const auto model = obj.getModelMatrix();
    const auto normalMatrix = model.inverted().transposed();
    std::vector<Vertex> vertices = obj.cpuVertices;
    for (Vertex& v : vertices)
    {
        const auto pos = model * utils::math::Vec3f{v.position[0], v.position[1], v.position[2]};
        v.position[0] = pos.x;
        v.position[1] = pos.y;
        v.position[2] = pos.z;

        const auto norm =
            normalMatrix.transformDirection({v.normal[0], v.normal[1], v.normal[2]}).normalized();
        v.normal[0] = norm.x;
        v.normal[1] = norm.y;
        v.normal[2] = norm.z;
    }
    return vertices;
}

static bool hasMesh(const SceneObject& obj)
{
    return !obj.cpuVertices.empty() && obj.cpuIndices.size() >= 3;
}

// All parts as one mesh
static bool writeSTL(const std::string& path, const std::vector<SceneObject>& objects)
{
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    for (const auto& obj : objects)
    {
        if (!hasMesh(obj))
            continue;
        const uint32_t base = static_cast<uint32_t>(vertices.size());
        const std::vector<Vertex> part = worldVertices(obj);
        vertices.insert(vertices.end(), part.begin(), part.end());
        for (uint32_t index : obj.cpuIndices)
            indices.push_back(base + index);
    }
    return io::MeshExporter::exportBinarySTL(path, vertices, indices);
}

static bool writeOBJ(const std::string& path, const std::vector<SceneObject>& objects)
{
    std::vector<io::MeshExporter::OBJMeshPart> parts;
    parts.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const auto& obj = objects[i];
        if (hasMesh(obj))
            parts.push_back({obj.name.empty() ? "Part_" + std::to_string(i + 1) : obj.name,
                             worldVertices(obj), obj.cpuIndices});
    }
    return io::MeshExporter::exportWavefrontOBJ(path, parts);
}

// Where an export goes in Download: the file with the project's name, or the one saved beside it
// earlier in this session because that one can't be replaced
std::string CADApp::exportDownloadPath(ExportFormat format) const
{
    const std::string wanted =
        "/sdcard/Download/" + std::string(m_customFileName) + exportExtension(format);
    const auto it = m_exportedBeside.find(wanted);
    return it == m_exportedBeside.end() ? wanted : it->second;
}

void CADApp::requestExport(ExportFormat format)
{
    const std::string file = m_customFileName + std::string(exportExtension(format));
    const std::string downloadPath = exportDownloadPath(format);
    const std::string internalPath = m_uiConfig.dataDir + "/" + file;
    const bool replacesOther =
        (fileExists(downloadPath) && !m_exportedFiles.contains(downloadPath)) ||
        (fileExists(internalPath) && !m_exportedFiles.contains(internalPath));
    // Nothing to ask when the file can't be replaced: exportFile() then exports beside it
    if (!m_objects.empty() && !m_exportedFiles.contains(downloadPath) && replacesOther &&
        !ownedByAnotherApp(downloadPath))
    {
        m_pendingExport = format;
        m_replaceConfirmNeedOpen = true;
        return;
    }
    exportFile(format, false);
}

bool CADApp::exportFile(ExportFormat format, bool replaceConfirmed)
{
    size_t triangles = 0;
    for (const auto& obj : m_objects)
        triangles += hasMesh(obj) ? obj.cpuIndices.size() / 3 : 0;
    if (triangles == 0)
    {
        m_exportStatus = "Export error: Nothing to export";
        return false;
    }

    const std::string extension = exportExtension(format);
    const std::string file = m_customFileName + extension;
    const std::string internalPath = m_uiConfig.dataDir + "/" + file;
    const std::string wantedPath = exportDownloadPath(format);
    std::string downloadPath = wantedPath;
    const bool beside = ownedByAnotherApp(wantedPath);
    if (beside)
        downloadPath = "/sdcard/Download/" +
                       freeNameBeside("/sdcard/Download", m_customFileName, extension) + extension;
    const std::string modelName = std::filesystem::path(downloadPath).stem().string();

    auto write = [this, format, &modelName](const std::string& path)
    {
        switch (format)
        {
        case ExportFormat::Stl:
            return writeSTL(path, m_objects);
        case ExportFormat::Obj:
            return writeOBJ(path, m_objects);
        case ExportFormat::Step:
            return io::StepExporter::exportSTEP(path, m_objects, modelName);
        case ExportFormat::Dxf:
            return io::ArchFormat::exportDXF(path, m_objects, modelName);
        case ExportFormat::None:
            break;
        }
        return false;
    };
    auto exported = [&](const std::string& path)
    {
        m_exportedFiles.insert(path);
        m_exportStatus = "Exported " + std::to_string(m_objects.size()) + " parts (" +
                         std::to_string(triangles) + " triangles) -> " + path;
        LOGI("%s", m_exportStatus.c_str());
        if (beside && path == downloadPath)
        {
            m_exportedBeside["/sdcard/Download/" + file] = path;
            m_exportStatus = "Saved as " + std::filesystem::path(path).filename().string() +
                             ", because the app can't replace " +
                             std::filesystem::path(wantedPath).filename().string();
            LOGI("%s", m_exportStatus.c_str());
        }
        return true;
    };

    if (writeFileSafely(downloadPath, write))
        return exported(downloadPath);

    LOGI("Export to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());
    if (!replaceConfirmed && !m_exportedFiles.contains(internalPath) && fileExists(internalPath))
    {
        // An older internal copy with this name: ask before replacing it as well
        m_exportStatus = "Export error: Cannot write to Download";
        m_pendingExport = format;
        m_replaceConfirmNeedOpen = true;
        return false;
    }
    if (writeFileSafely(internalPath, write))
        return exported(internalPath);

    m_exportStatus = "Export failed (check permissions). Existing files were not changed.";
    LOGE("Failed to export to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

}  // namespace app

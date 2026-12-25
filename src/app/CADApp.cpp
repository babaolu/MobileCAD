#include "app/CADApp.h"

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

CADApp::CADApp(ANativeWindow* window, const UiConfig& ui) : m_uiConfig(ui)
{
    loadUiPrefs();  // before init(): the first frame already uses the saved UI size
    m_uiScale = m_uiConfig.densityScale * m_uiSize;
    m_camera.m_target = {0.0f, 0.75f, 0.0f};
    m_camera.m_yaw = 0.785398f;    // 45 deg
    m_camera.m_pitch = 0.523599f;  // 30 deg
    m_camera.m_distance = 7.0f;

    init(window);
}

CADApp::~CADApp()
{
    cleanup();
}

void CADApp::init(ANativeWindow* window)
{
    LOGI("CADApp::init: starting");
    try
    {
        LOGI("Creating VulkanContext");
        m_vkContext = std::make_unique<rendering::VulkanContext>(window);
        LOGI("VulkanContext created");

        LOGI("Initializing swapchain");
        initSwapchain();
        LOGI("Swapchain initialized");

        LOGI("Initializing render pass");
        initRenderPass();
        LOGI("Render pass initialized");

        LOGI("Initializing pipeline layout");
        initPipelineLayout();
        LOGI("Pipeline layout initialized");

        LOGI("Initializing graphics pipeline (shader loading & pipeline creation)");
        initGraphicsPipeline();
        LOGI("Graphics pipeline initialized");

        LOGI("Initializing framebuffers");
        initFramebuffers();
        LOGI("Framebuffers initialized");

        LOGI("Initializing scene geometry (grid, XYZ triad, solid block)");
        initSceneGeometry();
        LOGI("Scene geometry initialized");

        LOGI("Initializing Dear ImGui");
        initImGui(window);
        LOGI("Dear ImGui initialized");

        m_initialized = true;
        LOGI("CADApp::init: done");
    }
    catch (const std::exception& e)
    {
        LOGE("CADApp::init failed: %s", e.what());
        throw;
    }
}

HistoryState CADApp::captureCurrentState() const
{
    HistoryState state;
    state.selectedIndex = m_selectedIndex;
    state.wallChainPoints = m_wallChainPoints;
    state.objects.reserve(m_objects.size());
    for (const auto& obj : m_objects)
    {
        SceneObjectSnapshot snap;
        snap.name = obj.name;
        snap.primitiveType = obj.primitiveType;
        snap.params = obj.params;
        snap.sketchPoints = obj.sketchPoints;
        snap.position = obj.position;
        snap.rotationDeg = obj.rotationDeg;
        snap.scale = obj.scale;
        snap.isSelected = obj.isSelected;
        snap.isNegative = obj.isNegative;
        snap.materialPreset = obj.materialPreset;
        snap.materialColor = obj.materialColor;
        snap.metallic = obj.metallic;
        snap.roughness = obj.roughness;
        snap.aabbMin = obj.aabbMin;
        snap.aabbMax = obj.aabbMax;
        snap.cpuVertices = obj.cpuVertices;
        snap.cpuIndices = obj.cpuIndices;
        snap.surfaceMaterials = obj.surfaceMaterials;
        snap.selectedSurfaceId = obj.selectedSurfaceId;
        state.objects.push_back(std::move(snap));
    }
    return state;
}

void CADApp::restoreState(const HistoryState& state)
{
    if (!m_vkContext)
        return;
    m_dirty = true;

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    m_objects.clear();
    m_objects.reserve(state.objects.size());

    for (const auto& snap : state.objects)
    {
        SceneObject obj;
        obj.name = snap.name;
        obj.primitiveType = snap.primitiveType;
        obj.params = snap.params;
        obj.sketchPoints = snap.sketchPoints;
        obj.position = snap.position;
        obj.rotationDeg = snap.rotationDeg;
        obj.scale = snap.scale;
        obj.isSelected = snap.isSelected;
        obj.isNegative = snap.isNegative;
        obj.materialPreset = snap.materialPreset;
        obj.materialColor = snap.materialColor;
        obj.metallic = snap.metallic;
        obj.roughness = snap.roughness;
        obj.aabbMin = snap.aabbMin;
        obj.aabbMax = snap.aabbMax;
        obj.cpuVertices = snap.cpuVertices;
        obj.cpuIndices = snap.cpuIndices;
        obj.surfaceMaterials = snap.surfaceMaterials;
        obj.selectedSurfaceId = snap.selectedSurfaceId;

        if (!obj.cpuVertices.empty() && obj.cpuIndices.size() >= 3)
        {
            obj.solidMesh = std::make_unique<rendering::MeshBuffer>(
                device, physDevice, obj.cpuVertices, obj.cpuIndices);

            auto wireLines =
                geometry::Primitives::createWireframeLines(obj.cpuVertices, obj.cpuIndices);
            obj.wireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

            auto selectedWireLines = wireLines;
            for (auto& v : selectedWireLines)
            {
                v.color[0] = 1.0f;
                v.color[1] = 0.78f;
                v.color[2] = 0.10f;
            }
            obj.selectedWireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

            obj.localManifold = obj.buildManifoldFromMesh();
        }

        m_objects.push_back(std::move(obj));
        // The snapshot mesh of a legacy BIM part with a CSG op is stale once it is reset
        if (normalizeLegacyBim(m_objects.back()))
        {
            LOGI("restore: %s reset to an editable BIM part", m_objects.back().name.c_str());
            rebuildObjectGeometry(m_objects.size() - 1);
        }
    }

    m_selectedIndex = state.selectedIndex;
    if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = m_objects.empty() ? -1 : static_cast<int>(m_objects.size() - 1);
    }

    // The next wall starts at the end of the last one that is left. Outside the mode there is no
    // chain to continue: starting the mode begins a new one.
    if (m_mode == ToolMode::WallChain)
        m_wallChainPoints = state.wallChainPoints;
}

void CADApp::pushUndoState()
{
    m_dirty = true;  // every undoable edit pushes here first
    m_undoStack.push_back(captureCurrentState());
    if (m_undoStack.size() > kMaxHistory)
    {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_redoStack.clear();
}

void CADApp::undo()
{
    if (m_undoStack.empty())
        return;

    m_redoStack.push_back(captureCurrentState());
    HistoryState prev = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    restoreState(prev);
    LOGI("Undo executed. History stack: %zu undo, %zu redo", m_undoStack.size(),
         m_redoStack.size());
}

void CADApp::redo()
{
    if (m_redoStack.empty())
        return;

    m_undoStack.push_back(captureCurrentState());
    HistoryState next = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    restoreState(next);
    LOGI("Redo executed. History stack: %zu undo, %zu redo", m_undoStack.size(),
         m_redoStack.size());
}

SessionState CADApp::exportSession() const
{
    SessionState s;
    s.scene = captureCurrentState();
    s.undoStack = m_undoStack;
    s.redoStack = m_redoStack;
    s.selectedIndex = m_selectedIndex;
    s.camera = settledCamera();

    s.sketchPoints = m_sketchPoints;
    s.mode = m_mode;
    s.sketchTool = m_sketchTool;
    s.sketchDimX = m_sketchDimX;
    s.sketchDimZ = m_sketchDimZ;
    s.sketchSegments = m_sketchSegments;
    s.extrudeHeight = m_extrudeHeight;
    s.bevelWidth = m_bevelWidth;
    s.bevelSegments = m_bevelSegments;
    s.revolveAngle = m_revolveAngle;
    s.revolveSegments = m_revolveSegments;
    s.revolveOffset = m_revolveOffset;
    s.snapToGrid = m_snapToGrid;

    s.wallChainPoints = m_wallChainPoints;
    s.archWallThickness = m_archWallThickness;
    s.archWallHeight = m_archWallHeight;
    s.archBlueprintMode = m_archBlueprintMode;

    s.measureSnapVertex = m_measureSnapVertex;
    s.measurePointCount = m_measurePointCount;
    s.measurePtA = m_measurePtA;
    s.measurePtB = m_measurePtB;

    s.customFileName = m_customFileName;
    s.projectFile = m_projectFile;
    s.exportedFiles = m_exportedFiles;
    s.exportedBeside = m_exportedBeside;
    s.tab = m_tab;
    s.addPage = m_addPage;
    s.editPage = m_editPage;
    s.sheet = m_sheet;
    s.showGrid = m_showGrid;
    s.showSolid = m_showSolid;
    s.showWireframe = m_showWireframe;
    s.vsync = m_vsync;
    s.dirty = m_dirty;
    return s;
}

void CADApp::importSession(const SessionState& s)
{
    if (!m_initialized)
        return;

    // restoreState() recreates MeshBuffers from the snapshot's CPU data
    restoreState(s.scene);
    m_undoStack = s.undoStack;
    m_redoStack = s.redoStack;
    m_selectedIndex = s.selectedIndex;
    if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = m_objects.empty() ? -1 : static_cast<int>(m_objects.size() - 1);
    }
    stopCameraMove();
    m_camera = s.camera;

    m_sketchPoints = s.sketchPoints;
    m_mode = s.mode;
    m_sketchTool = s.sketchTool;
    m_sketchDimX = s.sketchDimX;
    m_sketchDimZ = s.sketchDimZ;
    m_sketchSegments = s.sketchSegments;
    m_extrudeHeight = s.extrudeHeight;
    m_bevelWidth = s.bevelWidth;
    m_bevelSegments = s.bevelSegments;
    m_revolveAngle = s.revolveAngle;
    m_revolveSegments = s.revolveSegments;
    m_revolveOffset = s.revolveOffset;
    m_snapToGrid = s.snapToGrid;

    m_wallChainPoints = s.wallChainPoints;
    m_archWallThickness = s.archWallThickness;
    m_archWallHeight = s.archWallHeight;
    m_archBlueprintMode = s.archBlueprintMode;

    m_measureSnapVertex = s.measureSnapVertex;
    m_measurePointCount = s.measurePointCount;
    m_measurePtA = s.measurePtA;
    m_measurePtB = s.measurePtB;

    setCustomFileName(s.customFileName.c_str());
    m_projectFile = s.projectFile;
    m_exportedFiles = s.exportedFiles;
    m_exportedBeside = s.exportedBeside;
    m_tab = s.tab;
    m_addPage = s.addPage;
    m_editPage = s.editPage;
    m_sheet = s.sheet;
    m_showGrid = s.showGrid;
    m_showSolid = s.showSolid;
    m_showWireframe = s.showWireframe;
    setVsync(s.vsync);  // flags a swapchain rebuild if it differs from the init default

    if (!m_sketchPoints.empty())
    {
        rebuildSketchMesh();
    }
    m_dirty = s.dirty;  // after the rebuilds above, which mark the scene dirty
}

bool CADApp::autosave(const std::string& path)
{
    try
    {
        // An empty scene is written as a 0-part file (not skipped) so a relaunch restores the
        // empty scene instead of the default Part_1 or a stale autosave.
        const std::string tmpPath = path + ".tmp";
        if (!io::SceneSerializer::saveWorkspace(tmpPath, m_objects))
        {
            LOGE("Autosave failed: cannot write %s", tmpPath.c_str());
            std::remove(tmpPath.c_str());
            return false;
        }
        // Never an old name next to a new scene: saving it would replace the wrong project
        std::remove(projectRecordPath(path).c_str());
        if (std::rename(tmpPath.c_str(), path.c_str()) != 0)
        {
            LOGE("Autosave failed: rename %s -> %s: %s", tmpPath.c_str(), path.c_str(),
                 strerror(errno));
            std::remove(tmpPath.c_str());
            return false;
        }
        if (!writeFileSafely(projectRecordPath(path),
                             [this](const std::string& file) { return writeProjectRecord(file); }))
            LOGE("Autosave: the project name was not saved");
        LOGI("Autosaved %zu parts -> %s", m_objects.size(), path.c_str());
        return true;
    }
    catch (const std::exception& e)
    {
        LOGE("Autosave failed: %s", e.what());
    }
    catch (...)
    {
        LOGE("Autosave failed: unknown exception");
    }
    return false;
}

// The record next to the autosave: this line, the project name, and the project file (may be empty)
static const char kProjectRecordHeader[] = "MobileCAD project 1";

std::string CADApp::projectRecordPath(const std::string& autosavePath)
{
    return autosavePath + ".name";
}

bool CADApp::writeProjectRecord(const std::string& path) const
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << kProjectRecordHeader << '\n' << m_customFileName << '\n' << m_projectFile << '\n';
    out.close();
    return static_cast<bool>(out);
}

void CADApp::restoreProjectRecord(const std::string& autosavePath)
{
    std::string text(4096, '\0');
    std::ifstream in(projectRecordPath(autosavePath), std::ios::binary);
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));

    std::vector<std::string> lines;
    for (size_t start = 0, end = 0; (end = text.find('\n', start)) != std::string::npos;
         start = end + 1)
        lines.push_back(text.substr(start, end - start));

    const bool printable = std::none_of(text.begin(), text.end(),
                                        [](char c)
                                        {
                                            const auto u = static_cast<unsigned char>(c);
                                            return (u < 0x20 && c != '\n') || u == 0x7f;
                                        });
    if (lines.size() != 3 || lines[0] != kProjectRecordHeader || !printable || lines[1].empty() ||
        lines[1].size() >= sizeof(m_customFileName))
    {
        LOGI("restore: no usable project name record");
        return;
    }
    setCustomFileName(lines[1].c_str());

    // Saving to the project file never asks, so accept only a project in the places saves go to
    const std::string& file = lines[2];
    const size_t slash = file.find_last_of('/');
    const std::string folder = slash == std::string::npos ? "" : file.substr(0, slash);
    const bool project = file.ends_with(".mcad") || file.ends_with(".mcadx");
    if (project && (folder == "/sdcard/Download" || folder == m_uiConfig.dataDir) &&
        fileExists(file))
        m_projectFile = file;
    LOGI("restore: project file %s", m_projectFile.empty() ? "none" : m_projectFile.c_str());
}

void CADApp::cleanup()
{
    if (!m_initialized)
        return;

    // If device was lost, all Vulkan handles are invalid — attempting vkDestroy* on them
    // can crash inside the driver (see tombstone crash chain in BUILD_FIXES.md §17).
    // Skip all cleanup; OS reclaims the address space on process exit.
    if (m_deviceLost)
    {
        LOGE("cleanup: device lost — skipping vkDestroy calls");
        // The member destructors would still make them: drop the handles instead
        m_objects.clear();
        m_sketchLineMesh.reset();
        m_gridMesh.reset();
        rendering::MeshBuffer::abandonRetired();
        (void)m_swapchain.release();
        (void)m_vkContext.release();
        return;
    }

    auto device = m_vkContext->getDevice();
    if (device != VK_NULL_HANDLE)
    {
        vkDeviceWaitIdle(device);
    }

    m_objects.clear();
    m_sketchLineMesh.reset();
    if (m_gridMesh)
    {
        m_gridMesh.reset();
    }
    if (m_imguiDescriptorPool != VK_NULL_HANDLE)
    {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplAndroid_Shutdown();
        ImGui::DestroyContext();
        vkDestroyDescriptorPool(device, m_imguiDescriptorPool, nullptr);
        m_imguiDescriptorPool = VK_NULL_HANDLE;
    }
    if (m_linePipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_linePipeline, nullptr);
        m_linePipeline = VK_NULL_HANDLE;
    }
    if (m_ghostPipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_ghostPipeline, nullptr);
        m_ghostPipeline = VK_NULL_HANDLE;
    }
    if (m_pipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_pipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(device, m_pipelineLayout, nullptr);
        m_pipelineLayout = VK_NULL_HANDLE;
    }
    if (m_renderPass != VK_NULL_HANDLE)
    {
        vkDestroyRenderPass(device, m_renderPass, nullptr);
        m_renderPass = VK_NULL_HANDLE;
    }

    cleanupSwapchain();
    m_swapchain.reset();
    m_vkContext.reset();

    m_initialized = false;
}

}  // namespace app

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
    vkDeviceWaitIdle(device);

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
    }

    m_selectedIndex = state.selectedIndex;
    if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = m_objects.empty() ? -1 : static_cast<int>(m_objects.size() - 1);
    }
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
    s.camera = m_camera;

    s.sketchPoints = m_sketchPoints;
    s.sketchMode = m_sketchMode;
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
    s.archWallDrawMode = m_archWallDrawMode;
    s.archWallThickness = m_archWallThickness;
    s.archWallHeight = m_archWallHeight;
    s.archBlueprintMode = m_archBlueprintMode;

    s.measureMode = m_measureMode;
    s.measureSnapVertex = m_measureSnapVertex;
    s.measurePointCount = m_measurePointCount;
    s.measurePtA = m_measurePtA;
    s.measurePtB = m_measurePtB;

    s.customFileName = m_customFileName;
    s.showMenu = m_showMenu;
    s.fullWidth = m_fullWidth;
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
    m_camera = s.camera;

    m_sketchPoints = s.sketchPoints;
    m_sketchMode = s.sketchMode;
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
    m_archWallDrawMode = s.archWallDrawMode;
    m_archWallThickness = s.archWallThickness;
    m_archWallHeight = s.archWallHeight;
    m_archBlueprintMode = s.archBlueprintMode;

    m_measureMode = s.measureMode;
    m_measureSnapVertex = s.measureSnapVertex;
    m_measurePointCount = s.measurePointCount;
    m_measurePtA = s.measurePtA;
    m_measurePtB = s.measurePtB;

    setCustomFileName(s.customFileName.c_str());
    m_showMenu = s.showMenu;
    m_fullWidth = s.fullWidth;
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
        if (std::rename(tmpPath.c_str(), path.c_str()) != 0)
        {
            LOGE("Autosave failed: rename %s -> %s: %s", tmpPath.c_str(), path.c_str(),
                 strerror(errno));
            std::remove(tmpPath.c_str());
            return false;
        }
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

void CADApp::onTouchEvent(int32_t action, int32_t pointerCount, float x0, float y0, float x1,
                          float y1)
{
    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        m_activePointers = 1;
        m_downX = x0;
        m_downY = y0;
        m_maxDragDist = 0.0f;
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        m_lastPinchDist = 0.0f;

        if (m_sketchMode && m_sketchTool == SketchTool::Freehand && m_swapchain)
        {
            float screenW = static_cast<float>(getSwapchainExtentW());
            float screenH = static_cast<float>(getSwapchainExtentH());
            if (screenW > 0.0f && screenH > 0.0f)
            {
                float aspect = screenW / screenH;
                auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                auto ray = utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);
                if (std::abs(ray.dir.y) > 1e-4f)
                {
                    float t = -ray.origin.y / ray.dir.y;
                    if (t > 0.0f)
                    {
                        float hitX = ray.origin.x + t * ray.dir.x;
                        float hitZ = ray.origin.z + t * ray.dir.z;
                        if (m_sketchPoints.empty())
                        {
                            m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                            rebuildSketchMesh();
                        }
                        else
                        {
                            float dx = hitX - m_sketchPoints.back().x;
                            float dz = hitZ - m_sketchPoints.back().z;
                            if (std::hypot(dx, dz) >= 0.10f)
                            {
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                            }
                        }
                    }
                }
            }
        }
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_DOWN)
    {
        m_activePointers = pointerCount;
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        if (pointerCount >= 2)
        {
            m_lastPinchDist = std::hypot(x1 - x0, y1 - y0);
            m_lastMidX = (x0 + x1) * 0.5f;
            m_lastMidY = (y0 + y1) * 0.5f;
        }
        return;
    }

    if (action == AMOTION_EVENT_ACTION_UP)
    {
        // 3D Ray-Picking / 2D Sketch Tap on clean tap (< 12.0f movement)
        if (m_activePointers == 1 && m_maxDragDist < 12.0f && m_swapchain)
        {
            float screenW = static_cast<float>(getSwapchainExtentW());
            float screenH = static_cast<float>(getSwapchainExtentH());
            if (screenW > 0.0f && screenH > 0.0f)
            {
                float aspect = screenW / screenH;
                auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                auto ray = utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);

                if (m_measureMode)
                {
                    bool hitSurface = false;
                    float closestDist = 1e30f;
                    utils::math::Vec3f bestWorldHit{0.0f, 0.0f, 0.0f};
                    utils::math::Vec3f hitTriVerts[3];
                    bool hasHitTriangle = false;

                    for (const auto& obj : m_objects)
                    {
                        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
                            continue;

                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tAABB = 0.0f;
                        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                             tAABB))
                            continue;

                        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
                        {
                            uint32_t i0 = obj.cpuIndices[ti];
                            uint32_t i1 = obj.cpuIndices[ti + 1];
                            uint32_t i2 = obj.cpuIndices[ti + 2];

                            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                                i2 >= obj.cpuVertices.size())
                                continue;

                            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0],
                                                   obj.cpuVertices[i0].position[1],
                                                   obj.cpuVertices[i0].position[2]};
                            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0],
                                                   obj.cpuVertices[i1].position[1],
                                                   obj.cpuVertices[i1].position[2]};
                            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0],
                                                   obj.cpuVertices[i2].position[1],
                                                   obj.cpuVertices[i2].position[2]};

                            float tTri = 0.0f;
                            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
                            {
                                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                                utils::math::Vec3f worldHit = model * localHit;
                                float dist = (worldHit - ray.origin).length();
                                if (dist < closestDist)
                                {
                                    closestDist = dist;
                                    bestWorldHit = worldHit;
                                    hitSurface = true;
                                    hasHitTriangle = true;
                                    hitTriVerts[0] = model * lv0;
                                    hitTriVerts[1] = model * lv1;
                                    hitTriVerts[2] = model * lv2;
                                }
                            }
                        }
                    }

                    if (hitSurface && hasHitTriangle && m_measureSnapVertex)
                    {
                        float bestSnapDist = 0.18f;
                        for (int vi = 0; vi < 3; ++vi)
                        {
                            float d = (hitTriVerts[vi] - bestWorldHit).length();
                            if (d < bestSnapDist)
                            {
                                bestSnapDist = d;
                                bestWorldHit = hitTriVerts[vi];
                            }
                        }
                    }

                    if (!hitSurface)
                    {
                        // Fallback to ground plane Y = 0
                        if (std::abs(ray.dir.y) > 1e-4f)
                        {
                            float t = -ray.origin.y / ray.dir.y;
                            if (t > 0.0f)
                            {
                                bestWorldHit = {ray.origin.x + t * ray.dir.x, 0.0f,
                                                ray.origin.z + t * ray.dir.z};
                                if (m_snapToGrid)
                                {
                                    bestWorldHit.x = std::round(bestWorldHit.x / 0.25f) * 0.25f;
                                    bestWorldHit.z = std::round(bestWorldHit.z / 0.25f) * 0.25f;
                                }
                                hitSurface = true;
                            }
                        }
                    }

                    if (hitSurface)
                    {
                        if (m_measurePointCount == 0 || m_measurePointCount == 2)
                        {
                            m_measurePtA = bestWorldHit;
                            m_measurePointCount = 1;
                            LOGI("3D Caliper: Placed Point A at (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                 m_measurePtA.y, m_measurePtA.z);
                        }
                        else if (m_measurePointCount == 1)
                        {
                            m_measurePtB = bestWorldHit;
                            m_measurePointCount = 2;
                            float dist = (m_measurePtB - m_measurePtA).length();
                            LOGI(
                                "3D Caliper: Placed Point B at (%.3f, %.3f, %.3f), Distance L = "
                                "%.3f",
                                m_measurePtB.x, m_measurePtB.y, m_measurePtB.z, dist);
                        }
                    }
                }
                else if (m_archWallDrawMode)
                {
                    // Intersect with ground plane Y = 0 to place wall chain points
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_snapToGrid)
                            {
                                hitX = std::round(hitX / 0.25f) * 0.25f;
                                hitZ = std::round(hitZ / 0.25f) * 0.25f;
                            }
                            addWallChainPoint({hitX, 0.0f, hitZ});
                        }
                    }
                }
                else if (m_sketchMode)
                {
                    // Intersect with ground plane Y = 0
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_snapToGrid)
                            {
                                hitX = std::round(hitX / 0.25f) * 0.25f;
                                hitZ = std::round(hitZ / 0.25f) * 0.25f;
                            }

                            switch (m_sketchTool)
                            {
                            case SketchTool::Polyline:
                            case SketchTool::SmoothCurve:
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                                LOGI("Sketch tap -> placed point (%.2f, 0.005, %.2f) [%zu pts]",
                                     hitX, hitZ, m_sketchPoints.size());
                                break;
                            case SketchTool::Freehand:
                                if (m_sketchPoints.empty())
                                {
                                    m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                    rebuildSketchMesh();
                                }
                                else
                                {
                                    float dx = hitX - m_sketchPoints.back().x;
                                    float dz = hitZ - m_sketchPoints.back().z;
                                    if (std::hypot(dx, dz) >= 0.10f)
                                    {
                                        m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                        rebuildSketchMesh();
                                    }
                                }
                                break;
                            case SketchTool::Circle:
                                m_sketchPoints = geometry::Primitives::create2DCircle(
                                    hitX, hitZ, m_sketchDimX * 0.5f, m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Circle at (%.2f, %.2f) rad=%.2f", hitX, hitZ,
                                     m_sketchDimX * 0.5f);
                                break;
                            case SketchTool::Ellipse:
                                m_sketchPoints = geometry::Primitives::create2DEllipse(
                                    hitX, hitZ, m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f,
                                    m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Ellipse at (%.2f, %.2f) rx=%.2f, rz=%.2f", hitX, hitZ,
                                     m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f);
                                break;
                            case SketchTool::Square:
                                m_sketchPoints =
                                    geometry::Primitives::create2DSquare(hitX, hitZ, m_sketchDimX);
                                rebuildSketchMesh();
                                LOGI("Stamped Square at (%.2f, %.2f) side=%.2f", hitX, hitZ,
                                     m_sketchDimX);
                                break;
                            case SketchTool::Rectangle:
                                m_sketchPoints = geometry::Primitives::create2DRectangle(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ);
                                rebuildSketchMesh();
                                LOGI("Stamped Rectangle at (%.2f, %.2f) w=%.2f, d=%.2f", hitX, hitZ,
                                     m_sketchDimX, m_sketchDimZ);
                                break;
                            case SketchTool::Triangle:
                                m_sketchPoints = geometry::Primitives::create2DTriangle(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ);
                                rebuildSketchMesh();
                                LOGI("Stamped Triangle at (%.2f, %.2f) base=%.2f, h=%.2f", hitX,
                                     hitZ, m_sketchDimX, m_sketchDimZ);
                                break;
                            case SketchTool::Wave:
                                m_sketchPoints = geometry::Primitives::create2DWave(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ, m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Wave at (%.2f, %.2f) len=%.2f, amp=%.2f", hitX, hitZ,
                                     m_sketchDimX, m_sketchDimZ * 0.3f);
                                break;
                            }
                        }
                    }
                }
                else if (m_pickSurfaceMode)
                {
                    int hitObjIndex = -1;
                    int hitSurfaceId = -1;
                    float closestDist = 1e30f;

                    for (size_t oi = 0; oi < m_objects.size(); ++oi)
                    {
                        const auto& obj = m_objects[oi];
                        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
                            continue;

                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tAABB = 0.0f;
                        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                             tAABB))
                            continue;

                        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
                        {
                            uint32_t i0 = obj.cpuIndices[ti];
                            uint32_t i1 = obj.cpuIndices[ti + 1];
                            uint32_t i2 = obj.cpuIndices[ti + 2];
                            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                                i2 >= obj.cpuVertices.size())
                                continue;

                            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0],
                                                   obj.cpuVertices[i0].position[1],
                                                   obj.cpuVertices[i0].position[2]};
                            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0],
                                                   obj.cpuVertices[i1].position[1],
                                                   obj.cpuVertices[i1].position[2]};
                            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0],
                                                   obj.cpuVertices[i2].position[1],
                                                   obj.cpuVertices[i2].position[2]};

                            float tTri = 0.0f;
                            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
                            {
                                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                                utils::math::Vec3f worldHit = model * localHit;
                                float dist = (worldHit - ray.origin).length();
                                if (dist < closestDist)
                                {
                                    closestDist = dist;
                                    hitObjIndex = static_cast<int>(oi);
                                    hitSurfaceId =
                                        static_cast<int>(std::round(obj.cpuVertices[i0].pbr[2]));
                                }
                            }
                        }
                    }

                    if (hitObjIndex >= 0)
                    {
                        m_selectedIndex = hitObjIndex;
                        for (size_t i = 0; i < m_objects.size(); ++i)
                        {
                            m_objects[i].isSelected = (static_cast<int>(i) == hitObjIndex);
                        }
                        m_objects[hitObjIndex].selectedSurfaceId = hitSurfaceId;
                        m_objects[hitObjIndex].ensureSurfaceMaterials();
                        LOGI("Picked Surface #%d on object %s", hitSurfaceId,
                             m_objects[hitObjIndex].name.c_str());
                    }
                }
                else
                {
                    int closestIndex = -1;
                    float minHit = 1e30f;

                    for (size_t i = 0; i < m_objects.size(); ++i)
                    {
                        const auto& obj = m_objects[i];
                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tHit = 0.0f;
                        if (utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                            tHit))
                        {
                            auto hitLocal = localRay.origin + localRay.dir * tHit;
                            auto hitWorld = model * hitLocal;
                            float hitDist = (hitWorld - ray.origin).length();

                            if (hitDist < minHit)
                            {
                                minHit = hitDist;
                                closestIndex = static_cast<int>(i);
                            }
                        }
                    }

                    if (closestIndex >= 0)
                    {
                        if (m_multiSelectTapMode)
                        {
                            m_objects[closestIndex].isSelected =
                                !m_objects[closestIndex].isSelected;
                            m_selectedIndex = closestIndex;
                        }
                        else
                        {
                            for (auto& obj : m_objects)
                            {
                                obj.isSelected = false;
                            }
                            m_objects[closestIndex].isSelected = true;
                            m_selectedIndex = closestIndex;
                        }
                    }
                    else
                    {
                        if (!m_multiSelectTapMode)
                        {
                            for (auto& obj : m_objects)
                            {
                                obj.isSelected = false;
                            }
                            m_selectedIndex = -1;
                        }
                    }

                    LOGI("Ray-picking tap at (%.1f, %.1f): selected object %d (%s)", x0, y0,
                         m_selectedIndex,
                         (m_selectedIndex >= 0 ? m_objects[m_selectedIndex].name.c_str()
                                               : "None / Background"));
                }
            }
        }
        m_activePointers = 0;
        m_lastPinchDist = 0.0f;
        m_maxDragDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_CANCEL)
    {
        m_activePointers = 0;
        m_lastPinchDist = 0.0f;
        m_maxDragDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_UP)
    {
        m_activePointers = std::max(0, pointerCount - 1);
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        m_lastPinchDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_MOVE)
    {
        if (pointerCount == 1)
        {
            float drag = std::hypot(x0 - m_downX, y0 - m_downY);
            m_maxDragDist = std::max(m_maxDragDist, drag);

            if (m_sketchMode && m_sketchTool == SketchTool::Freehand && m_swapchain)
            {
                float screenW = static_cast<float>(getSwapchainExtentW());
                float screenH = static_cast<float>(getSwapchainExtentH());
                if (screenW > 0.0f && screenH > 0.0f)
                {
                    float aspect = screenW / screenH;
                    auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                    auto ray =
                        utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_sketchPoints.empty())
                            {
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                            }
                            else
                            {
                                float dx = hitX - m_sketchPoints.back().x;
                                float dz = hitZ - m_sketchPoints.back().z;
                                if (std::hypot(dx, dz) >= 0.10f)
                                {
                                    m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                    rebuildSketchMesh();
                                }
                            }
                        }
                    }
                }
                m_lastTouchX = x0;
                m_lastTouchY = y0;
                return;
            }

            float dx = x0 - m_lastTouchX;
            float dy = y0 - m_lastTouchY;
            m_camera.orbit(dx, dy);
            m_lastTouchX = x0;
            m_lastTouchY = y0;
        }
        else if (pointerCount >= 2)
        {
            m_maxDragDist = 999.0f;  // Multi-touch gestures are never single-tap selections
            float dist = std::hypot(x1 - x0, y1 - y0);
            float midX = (x0 + x1) * 0.5f;
            float midY = (y0 + y1) * 0.5f;

            if (m_lastPinchDist > 10.0f && dist > 10.0f)
            {
                m_camera.zoom(m_lastPinchDist / dist);
                m_camera.pan(midX - m_lastMidX, midY - m_lastMidY,
                             static_cast<float>(getSwapchainExtentH()));
            }

            m_lastPinchDist = dist;
            m_lastMidX = midX;
            m_lastMidY = midY;
            m_lastTouchX = x0;
            m_lastTouchY = y0;
        }
    }
}

}  // namespace app

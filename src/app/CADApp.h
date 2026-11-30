#pragma once
#include <android/native_window.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "geometry/Primitives.h"
#include "imgui.h"
#include "io/ArchFormat.h"
#include "io/MeshExporter.h"
#include "io/StepExporter.h"
#include "rendering/Camera.h"
#include "rendering/MeshBuffer.h"
#include "rendering/Pipeline.h"
#include "rendering/Swapchain.h"
#include "rendering/VulkanContext.h"
#include "utils/math/Ray.h"

namespace app
{

using Vertex = rendering::Vertex;

enum class PrimitiveType
{
    Box,
    Cylinder,
    Sphere,
    Extrude,
    Revolve,
    ArchWall,
    ArchDoor,
    ArchWindow,
    ArchStair,
    ArchRoof
};

enum class SketchTool : int
{
    Polyline = 0,
    Freehand = 1,
    SmoothCurve = 2,
    Wave = 3,
    Circle = 4,
    Ellipse = 5,
    Square = 6,
    Rectangle = 7,
    Triangle = 8
};

struct PrimitiveParams
{
    float width{1.6f};
    float height{1.2f};
    float depth{1.6f};
    float radius{0.6f};
    float holeRadius{0.3f};
    int segments{32};
    int csgMode{
        0};  // 0 = Solid, 1 = Drill Hole, 2 = Union, 3 = Intersect, 4 = Hollow Pipe, -1 = Baked CSG
    float bevelWidth{0.0f};
    int bevelSegments{1};
    float revolveAngle{360.0f};
    int revolveSegments{36};
    float revolveOffset{0.35f};

    // Architectural BIM parameters
    float wallLength{4.0f};
    float wallThickness{0.225f};
    float wallHeight{3.0f};
    float doorWidth{0.90f};
    float doorHeight{2.10f};
    float doorSwingAngle{90.0f};
    float windowWidth{1.20f};
    float windowHeight{1.20f};
    float windowSillHeight{0.90f};
    int stairSteps{10};
    float stairRise{2.5f};
    float stairRun{2.8f};
    float stairWidth{1.2f};
    float roofWidth{4.5f};
    float roofLength{6.0f};
    float roofRidgeHeight{1.8f};
    float roofOverhang{0.3f};
    std::string bimLayer{"A-WALL"};
};

struct SurfaceMaterial
{
    utils::math::Vec3f color{0.8f, 0.8f, 0.8f};
    float metallic{0.35f};
    float roughness{0.35f};
    int preset{0};
};

struct SceneObject
{
    std::string name{"Part_1"};
    PrimitiveType primitiveType{PrimitiveType::Box};
    PrimitiveParams params;
    std::vector<utils::math::Vec3f> sketchPoints;
    utils::math::Vec3f position{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f rotationDeg{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f scale{1.0f, 1.0f, 1.0f};
    bool isSelected{false};
    bool isNegative{false};
    int materialPreset{0};
    utils::math::Vec3f materialColor{0.75f, 0.78f, 0.82f};
    float metallic{0.35f};
    float roughness{0.40f};
    manifold::Manifold localManifold;

    std::vector<SurfaceMaterial> surfaceMaterials;
    int selectedSurfaceId{-1};  // -1 = Whole Object, 0..K = specific surface

    int getSurfaceCount() const
    {
        int maxId = -1;
        for (const auto& v : cpuVertices)
        {
            int sid = static_cast<int>(std::round(v.pbr[2]));
            if (sid > maxId)
                maxId = sid;
        }
        return maxId + 1;
    }

    void ensureSurfaceMaterials()
    {
        int count = getSurfaceCount();
        if (count <= 0)
            return;
        if (static_cast<int>(surfaceMaterials.size()) < count)
        {
            size_t oldSize = surfaceMaterials.size();
            surfaceMaterials.resize(count);
            for (size_t sid = oldSize; sid < static_cast<size_t>(count); ++sid)
            {
                bool found = false;
                for (const auto& v : cpuVertices)
                {
                    if (static_cast<int>(std::round(v.pbr[2])) == static_cast<int>(sid))
                    {
                        surfaceMaterials[sid].color = {v.color[0], v.color[1], v.color[2]};
                        surfaceMaterials[sid].metallic = v.pbr[0];
                        surfaceMaterials[sid].roughness = v.pbr[1];
                        surfaceMaterials[sid].preset = 8;
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    surfaceMaterials[sid].color = materialColor;
                    surfaceMaterials[sid].metallic = metallic;
                    surfaceMaterials[sid].roughness = roughness;
                    surfaceMaterials[sid].preset = materialPreset;
                }
            }
        }
    }

    std::unique_ptr<rendering::MeshBuffer> solidMesh;
    std::unique_ptr<rendering::MeshBuffer> wireframeMesh;
    std::unique_ptr<rendering::MeshBuffer> selectedWireframeMesh;

    std::vector<Vertex> cpuVertices;
    std::vector<uint32_t> cpuIndices;
    utils::math::Vec3f aabbMin{-0.8f, -0.6f, -0.8f};
    utils::math::Vec3f aabbMax{0.8f, 0.6f, 0.8f};

    SceneObject() = default;
    SceneObject(SceneObject&&) noexcept = default;
    SceneObject& operator=(SceneObject&&) noexcept = default;

    SceneObject(const SceneObject&) = delete;
    SceneObject& operator=(const SceneObject&) = delete;

    utils::math::Mat4f getModelMatrix() const
    {
        constexpr float degToRad = 3.14159265358979323846f / 180.0f;
        return utils::math::Mat4f::translation(position) *
               utils::math::Mat4f::rotationX(rotationDeg.x * degToRad) *
               utils::math::Mat4f::rotationY(rotationDeg.y * degToRad) *
               utils::math::Mat4f::rotationZ(rotationDeg.z * degToRad) *
               utils::math::Mat4f::scaling(scale);
    }

    manifold::Manifold buildManifoldFromMesh() const
    {
        if (cpuVertices.empty() || cpuIndices.empty())
            return manifold::Manifold();

        std::map<std::tuple<int64_t, int64_t, int64_t>, uint32_t> coordMap;
        std::vector<uint32_t> remap(cpuVertices.size());
        std::vector<float> weldedVerts;

        for (size_t i = 0; i < cpuVertices.size(); ++i)
        {
            const auto& p = cpuVertices[i].position;
            int64_t qx = static_cast<int64_t>(std::round(p[0] * 100000.0f));
            int64_t qy = static_cast<int64_t>(std::round(p[1] * 100000.0f));
            int64_t qz = static_cast<int64_t>(std::round(p[2] * 100000.0f));
            auto key = std::make_tuple(qx, qy, qz);
            auto it = coordMap.find(key);
            if (it == coordMap.end())
            {
                uint32_t newIdx = static_cast<uint32_t>(weldedVerts.size() / 3);
                coordMap[key] = newIdx;
                remap[i] = newIdx;
                weldedVerts.push_back(p[0]);
                weldedVerts.push_back(p[1]);
                weldedVerts.push_back(p[2]);
            }
            else
            {
                remap[i] = it->second;
            }
        }

        std::vector<uint32_t> weldedIndices;
        weldedIndices.reserve(cpuIndices.size());
        for (size_t i = 0; i + 2 < cpuIndices.size(); i += 3)
        {
            uint32_t i0 = remap[cpuIndices[i]];
            uint32_t i1 = remap[cpuIndices[i + 1]];
            uint32_t i2 = remap[cpuIndices[i + 2]];
            if (i0 != i1 && i1 != i2 && i2 != i0)
            {
                weldedIndices.push_back(i0);
                weldedIndices.push_back(i1);
                weldedIndices.push_back(i2);
            }
        }

        manifold::MeshGL gl;
        gl.numProp = 3;
        gl.vertProperties = std::move(weldedVerts);
        gl.triVerts = std::move(weldedIndices);
        manifold::Manifold result(gl);
        return result;
    }

    manifold::Manifold getWorldManifold() const
    {
        manifold::Manifold m = localManifold;
        if (m.IsEmpty())
        {
            m = buildManifoldFromMesh();
        }
        m = m.Scale({scale.x, scale.y, scale.z});
        if (std::abs(rotationDeg.z) > 1e-4f)
            m = m.Rotate(0.0, 0.0, rotationDeg.z);
        if (std::abs(rotationDeg.y) > 1e-4f)
            m = m.Rotate(0.0, rotationDeg.y, 0.0);
        if (std::abs(rotationDeg.x) > 1e-4f)
            m = m.Rotate(rotationDeg.x, 0.0, 0.0);
        m = m.Translate({position.x, position.y, position.z});
        return m;
    }

    void updateAABB()
    {
        if (cpuVertices.empty())
        {
            aabbMin = {-0.5f, -0.5f, -0.5f};
            aabbMax = {0.5f, 0.5f, 0.5f};
            return;
        }
        aabbMin = {cpuVertices[0].position[0], cpuVertices[0].position[1],
                   cpuVertices[0].position[2]};
        aabbMax = aabbMin;
        for (const auto& v : cpuVertices)
        {
            aabbMin.x = std::min(aabbMin.x, v.position[0]);
            aabbMin.y = std::min(aabbMin.y, v.position[1]);
            aabbMin.z = std::min(aabbMin.z, v.position[2]);
            aabbMax.x = std::max(aabbMax.x, v.position[0]);
            aabbMax.y = std::max(aabbMax.y, v.position[1]);
            aabbMax.z = std::max(aabbMax.z, v.position[2]);
        }
    }
};

struct SceneObjectSnapshot
{
    std::string name;
    PrimitiveType primitiveType{PrimitiveType::Box};
    PrimitiveParams params;
    std::vector<utils::math::Vec3f> sketchPoints;
    utils::math::Vec3f position;
    utils::math::Vec3f rotationDeg;
    utils::math::Vec3f scale;
    bool isSelected{false};
    bool isNegative{false};
    int materialPreset{0};
    utils::math::Vec3f materialColor{0.75f, 0.78f, 0.82f};
    float metallic{0.35f};
    float roughness{0.40f};
    utils::math::Vec3f aabbMin;
    utils::math::Vec3f aabbMax;
    std::vector<Vertex> cpuVertices;
    std::vector<uint32_t> cpuIndices;
    std::vector<SurfaceMaterial> surfaceMaterials;
    int selectedSurfaceId{-1};
};

struct HistoryState
{
    std::vector<SceneObjectSnapshot> objects;
    int selectedIndex{-1};
};

// CPU-side session data that must survive a window loss (APP_CMD_TERM_WINDOW destroys the
// Vulkan stack). Holds no Vulkan handles or MeshBuffers.
struct SessionState
{
    HistoryState scene;
    std::vector<HistoryState> undoStack;
    std::vector<HistoryState> redoStack;
    int selectedIndex{-1};
    rendering::Camera camera;

    std::vector<utils::math::Vec3f> sketchPoints;
    bool sketchMode{false};
    SketchTool sketchTool{SketchTool::Polyline};
    float sketchDimX{1.6f};
    float sketchDimZ{1.2f};
    int sketchSegments{32};
    float extrudeHeight{1.2f};
    float bevelWidth{0.0f};
    int bevelSegments{1};
    float revolveAngle{360.0f};
    int revolveSegments{36};
    float revolveOffset{0.35f};
    bool snapToGrid{true};

    std::vector<utils::math::Vec3f> wallChainPoints;
    bool archWallDrawMode{false};
    float archWallThickness{0.225f};
    float archWallHeight{3.0f};
    bool archBlueprintMode{false};

    bool measureMode{false};
    bool measureSnapVertex{true};
    int measurePointCount{0};
    utils::math::Vec3f measurePtA{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f measurePtB{0.0f, 0.0f, 0.0f};

    std::string customFileName;
    bool showMenu{true};
    bool fullWidth{true};
    bool showGrid{true};
    bool showSolid{true};
    bool showWireframe{false};
    bool vsync{true};
    bool dirty{false};
};

// Host/device information the UI needs before the first frame
struct UiConfig
{
    float densityScale{2.6f};  // AConfiguration density / 160 (dp -> px)
    std::string dataDir;       // activity->internalDataPath (ui_prefs.txt, imgui.ini)
};

class CADApp
{
   public:
    CADApp(ANativeWindow* window, const UiConfig& ui = UiConfig());
    ~CADApp();

    // Non-copyable, non-movable
    CADApp(const CADApp&) = delete;
    CADApp& operator=(const CADApp&) = delete;

    // NDK lifecycle integration
    void init(ANativeWindow* window);
    bool drawFrame();  // returns false on device-loss → caller should exit
    void cleanup();
    void onWindowResized(ANativeWindow* window, int32_t width, int32_t height);
    void onTouchEvent(int32_t action, int32_t pointerCount, float x0, float y0, float x1, float y1);

    // CAD Scene & Parametric Modeling controls
    void setPrimitive(PrimitiveType type);
    void rebuildGeometry();
    void rebuildObjectGeometry(size_t index);
    bool exportSTL();
    bool exportOBJ();
    bool exportSTEP();
    bool exportDXF();
    bool saveWorkspace();
    bool loadWorkspace();
    bool saveMCADX();
    bool loadMCADX();
    bool loadWorkspaceFile(const std::string& filepath);
    bool loadMCADXFile(const std::string& filepath);
    bool importMeshFile(const std::string& filepath);
    void refreshDiscoveredFiles();
    void setExportPath(const std::string& path) { m_exportPath = path; }
    const std::string& getExportPath() const { return m_exportPath; }
    const std::string& getExportStatus() const { return m_exportStatus; }
    const std::string& getProjectStatus() const { return m_projectStatus; }
    const std::string& getImportStatus() const { return m_importStatus; }

    // Custom File Naming & Touch QWERTY Keyboard
    void setCustomFileName(const char* name);
    const char* getCustomFileName() const { return m_customFileName; }
    // onDone(applied) runs when the popup closes: true after Apply Name, false on Cancel/BACK
    void openKeyboardPopup(std::function<void(bool applied)> onDone = nullptr);

    // Architectural BIM & Blueprint controls
    bool isArchWallDrawMode() const { return m_archWallDrawMode; }
    void setArchWallDrawMode(bool enabled) { m_archWallDrawMode = enabled; }
    void addWallChainPoint(const utils::math::Vec3f& pt);
    void clearWallChain() { m_wallChainPoints.clear(); }
    void closeWallLoop();
    bool isArchBlueprintMode() const { return m_archBlueprintMode; }
    void setArchBlueprintMode(bool enabled) { m_archBlueprintMode = enabled; }

    // 2D Sketch & Extrude / Revolve controls
    void rebuildSketchMesh();
    void undoSketchPoint();
    void clearSketch();
    void extrudeSketchToPart();
    void revolveSketchToPart();
    bool isSketchMode() const { return m_sketchMode; }
    void setSketchMode(bool enabled) { m_sketchMode = enabled; }

    // History & Undo / Redo controls
    HistoryState captureCurrentState() const;
    void restoreState(const HistoryState& state);
    void pushUndoState();
    void undo();
    void redo();
    size_t getUndoCount() const { return m_undoStack.size(); }
    size_t getRedoCount() const { return m_redoStack.size(); }

    // Session persistence across window loss / process death
    SessionState exportSession() const;
    void importSession(const SessionState& session);  // requires init() to have completed
    bool autosave(const std::string& path);

    // Unsaved-work tracking: set by any scene edit, cleared by a successful save/load or a fresh
    // default scene
    bool isDirty() const { return m_dirty; }
    void markDirty() { m_dirty = true; }

    // Android BACK key: closes the top popup / steps back in the exit flow, or opens the exit flow.
    // Returns true if consumed. Applied on the next frame.
    bool handleBackPressed();

    // 3D Point-to-Point Caliper & Measurement controls
    bool isMeasureMode() const { return m_measureMode; }
    void setMeasureMode(bool enabled) { m_measureMode = enabled; }
    void clearMeasurement()
    {
        m_measurePointCount = 0;
        m_measurePtA = {0.0f, 0.0f, 0.0f};
        m_measurePtB = {0.0f, 0.0f, 0.0f};
    }

    std::vector<SceneObject>& getObjects() { return m_objects; }
    const std::vector<SceneObject>& getObjects() const { return m_objects; }
    int getSelectedIndex() const { return m_selectedIndex; }
    void setSelectedIndex(int index) { m_selectedIndex = index; }

    PrimitiveParams& getParams()
    {
        if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
            return m_objects[m_selectedIndex].params;
        static PrimitiveParams fallback;
        return fallback;
    }
    const PrimitiveParams& getParams() const
    {
        if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
            return m_objects[m_selectedIndex].params;
        static PrimitiveParams fallback;
        return fallback;
    }

    // clearSession = true for an explicit exit (start fresh next launch); false keeps the session
    void setExitCallback(std::function<void(bool clearSession)> cb)
    {
        m_exitCallback = std::move(cb);
    }

    bool isVsyncEnabled() const { return m_vsync; }
    void setVsync(bool enabled)
    {
        if (m_vsync != enabled)
        {
            m_vsync = enabled;
            m_vsyncChanged = true;
        }
    }

    rendering::Camera& getCamera() { return m_camera; }
    const rendering::Camera& getCamera() const { return m_camera; }

    bool isInitialized() const { return m_initialized; }

    // UI scale: every UI length goes through dp(); effective scale = density scale x user UI size
    float dp(float v) const { return v * m_uiScale; }
    float touchTarget() const { return dp(44.0f); }  // minimum touch target edge
    void setDensityScale(float densityScale);         // applied before the next frame
    void setUiSize(float size);                       // user UI size; saved to ui_prefs.txt
    void saveUiLayout() const;                        // write imgui.ini (window positions/sizes)

    // System-bar / display-cutout insets in px (from the host); windows stay inside them
    struct SafeInsets
    {
        float left{0.0f};
        float top{0.0f};
        float right{0.0f};
        float bottom{0.0f};
        bool valid{false};
    };
    void setSafeInsets(const SafeInsets& insets) { m_safeInsets = insets; }
    // Rect floating windows and popups must stay inside (safe area + 8 dp margin)
    ImVec2 uiAreaMin() const;
    ImVec2 uiAreaMax() const;
    bool isDeviceLost() const { return m_deviceLost; }

    // Diagnostic / main.cpp accessors (const, no side effects)
    rendering::VulkanContext* getVkContextPtr() const { return m_vkContext.get(); }
    rendering::Swapchain* getSwapchainPtr() const { return m_swapchain.get(); }
    uint32_t getSwapchainExtentW() const
    {
        return m_swapchain ? m_swapchain->getExtent().width : 0;
    }
    uint32_t getSwapchainExtentH() const
    {
        return m_swapchain ? m_swapchain->getExtent().height : 0;
    }

   private:
    bool m_initialized{false};

    // UI scale state (see dp())
    UiConfig m_uiConfig;
    float m_uiSize{1.0f};   // user "UI size" multiplier
    float m_uiScale{2.6f};  // densityScale * m_uiSize
    bool m_uiScaleDirty{false};
    SafeInsets m_safeInsets;
    std::string m_iniPath;  // must outlive the ImGui context (io.IniFilename points into it)
    void applyUiScale(float scale);
    void loadUiFont();
    void loadUiPrefs();
    void saveUiPrefs() const;
    bool m_deviceLost{false};

    std::unique_ptr<rendering::VulkanContext> m_vkContext;
    std::unique_ptr<rendering::Swapchain> m_swapchain;
    rendering::Camera m_camera;

    // Touch gesture tracking
    float m_lastTouchX{0.0f};
    float m_lastTouchY{0.0f};
    float m_downX{0.0f};
    float m_downY{0.0f};
    float m_maxDragDist{0.0f};
    float m_lastPinchDist{0.0f};
    float m_lastMidX{0.0f};
    float m_lastMidY{0.0f};
    int32_t m_activePointers{0};

    // Resources
    VkPipelineLayout m_pipelineLayout{VK_NULL_HANDLE};
    VkRenderPass m_renderPass{VK_NULL_HANDLE};
    VkPipeline m_pipeline{VK_NULL_HANDLE};       // Solid triangle pipeline (opaque +ve)
    VkPipeline m_ghostPipeline{VK_NULL_HANDLE};  // Transparent ghost pipeline (-ve cutters)
    VkPipeline m_linePipeline{VK_NULL_HANDLE};   // Grid / axis / wireframe line pipeline
    std::vector<VkFramebuffer> m_swapchainFramebuffers;

    // Dear ImGui resources & state
    VkDescriptorPool m_imguiDescriptorPool{VK_NULL_HANDLE};
    bool m_showGrid{true};
    bool m_showSolid{true};
    bool m_showWireframe{false};
    bool m_vsync{true};
    bool m_vsyncChanged{false};

    // Export & Workspace state
    std::string m_exportPath{"/data/data/com.mobilecad/files/part_export.stl"};
    std::string m_exportStatus;
    std::string m_projectStatus;
    std::string m_importStatus;
    std::vector<std::string> m_discoveredMeshFiles;
    int m_selectedMeshFileIdx{0};

    // Lifecycle exit callback
    std::function<void(bool clearSession)> m_exitCallback;

    // UI toolbar state
    bool m_showMenu{true};
    bool m_fullWidth{true};
    bool m_showHelpWindow{false};
    int m_helpTab{0};
    bool m_helpExpandAll{false};

    // Scene geometry & Multi-object scene graph
    std::vector<SceneObject> m_objects;
    int m_selectedIndex{0};
    bool m_multiSelectTapMode{false};
    std::string m_csgStatus;
    std::unique_ptr<rendering::MeshBuffer> m_gridMesh;

    // CSG operations
    void applyCsgSubtract();
    void applyUnionOrGroup();

    // 2D Sketch & Extrude / Revolve state
    bool m_sketchMode{false};
    bool m_snapToGrid{true};
    SketchTool m_sketchTool{SketchTool::Polyline};
    float m_sketchDimX{1.6f};
    float m_sketchDimZ{1.2f};
    int m_sketchSegments{32};
    float m_extrudeHeight{1.2f};
    float m_bevelWidth{0.0f};
    int m_bevelSegments{1};
    float m_revolveAngle{360.0f};
    int m_revolveSegments{36};
    float m_revolveOffset{0.35f};
    std::vector<utils::math::Vec3f> m_sketchPoints;
    std::unique_ptr<rendering::MeshBuffer> m_sketchLineMesh;

    // History state
    static constexpr size_t kMaxHistory = 20;
    std::vector<HistoryState> m_undoStack;
    std::vector<HistoryState> m_redoStack;

    // 3D Caliper & Measurement state
    bool m_measureMode{false};
    bool m_measureSnapVertex{true};
    int m_measurePointCount{0};
    utils::math::Vec3f m_measurePtA{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f m_measurePtB{0.0f, 0.0f, 0.0f};
    void renderCaliperOverlay();

    // 3D Surface picking & Per-surface material
    bool m_pickSurfaceMode{false};
    void applySurfaceMaterial(SceneObject& obj, int targetSurfaceId, const SurfaceMaterial& mat);

    // Sync per-frame
    uint32_t m_currentFrame{0};
    uint32_t m_drawFrameCount{0};

    // Initialization
    void initSwapchain();
    void initRenderPass();
    void initPipelineLayout();
    void initGraphicsPipeline();
    void initFramebuffers();
    void initSceneGeometry();
    void initImGui(ANativeWindow* window);

    // Cleanup
    void cleanupSwapchain();

    // UI & Rendering
    void renderImGui();
    void recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex);

    // Direct Numeric & Keypad helpers.
    // The keypad applies its value frames after the control was drawn, so controls bound to
    // SceneObject fields take a target that re-resolves m_objects[index] at apply time instead
    // of a raw pointer into the vector. The float*/int* overloads are for CADApp members only.
    using FloatTarget = std::function<float*()>;
    using IntTarget = std::function<int*()>;
    using Vec3Target = std::function<utils::math::Vec3f*()>;
    FloatTarget paramTarget(size_t objIndex, float PrimitiveParams::*field);
    IntTarget paramTarget(size_t objIndex, int PrimitiveParams::*field);
    Vec3Target objectTarget(size_t objIndex, utils::math::Vec3f SceneObject::*field);

    enum class StepperAction
    {
        None,
        Decrement,
        Increment,
        OpenKeypad
    };
    StepperAction drawStepperRow(const char* label, const char* valueText, const char* widestText);
    bool drawNumericControl(const char* label, float* value, float step, float minVal, float maxVal,
                            const char* format = "%.2f", std::function<void()> onChanged = nullptr);
    bool drawNumericControl(const char* label, FloatTarget target, float step, float minVal,
                            float maxVal, const char* format = "%.2f",
                            std::function<void()> onChanged = nullptr);
    bool drawIntControl(const char* label, int* value, int step, int minVal, int maxVal,
                        std::function<void()> onChanged = nullptr);
    bool drawIntControl(const char* label, IntTarget target, int step, int minVal, int maxVal,
                        std::function<void()> onChanged = nullptr);
    bool drawVec3Control(const char* label, Vec3Target target, float step, float minVal,
                         float maxVal, float resetVal = 0.0f,
                         std::function<void()> onChanged = nullptr);
    void openNumpad(const char* title, float initialValue, float minVal, float maxVal,
                    float defaultVal, const char* format, std::function<void(float)> apply);
    void renderNumpadPopup();
    void renderCompassGizmo();
    void renderHelpWindow();
    // Explicit exit flow: ask to save or discard, then exit with a cleared session
    enum class ExitStep
    {
        None,
        Ask,
        Name,
        ConfirmOverwrite,
        ConfirmDiscard,
        Saved,
        SaveFailed
    };
    void setExitStep(ExitStep step);
    void exitStepBack();
    void saveAndExit();
    void renderExitFlow();

    // Touch window behaviour (call between Begin and End of the window)
    void keepCurrentWindowOnScreen();
    void applyTouchDragScroll();

    // On-screen numeric keypad state
    struct NumpadState
    {
        std::string title;
        std::string inputBuffer;
        float minVal{-1e9f};
        float maxVal{1e9f};
        float defaultVal{0.0f};
        std::function<void(float)> apply;  // must not capture stack or m_objects addresses
    };
    NumpadState m_numpad;
    bool m_numpadNeedOpen{false};
    ExitStep m_exitStep{ExitStep::None};
    bool m_exitPopupNeedOpen{false};
    bool m_exitBackPending{false};
    ExitStep m_exitBackTarget{ExitStep::None};
    bool m_exitCallbackFired{false};
    double m_exitSavedTime{0.0};
    std::string m_exitError;
    bool m_dirty{false};
    bool m_backPressed{false};
    bool m_numpadCloseRequested{false};
    bool m_keyboardCloseRequested{false};

    // Custom File Naming & On-Screen Touch QWERTY Keyboard state
    char m_customFileName[128]{"my_cad_project"};
    bool m_showKeyboardPopup{false};
    bool m_keyboardShift{false};
    std::string m_keyboardBuffer;
    std::string m_keyboardError;
    std::function<void(bool applied)> m_keyboardDone;
    bool m_keyboardNeedOpen{false};
    void renderKeyboardPopup();

    // Architectural BIM continuous wall chain & 2D blueprint overlay
    bool m_archWallDrawMode{false};
    float m_archWallThickness{0.225f};
    float m_archWallHeight{3.0f};
    std::vector<utils::math::Vec3f> m_wallChainPoints;
    bool m_archBlueprintMode{false};
    void renderArchBlueprintOverlay();
};

}  // namespace app

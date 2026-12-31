#pragma once
#include <android/native_window.h>

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "app/BackgroundJob.h"
#include "geometry/Primitives.h"
#include "imgui.h"
#include "io/ArchFormat.h"
#include "io/MeshExporter.h"
#include "io/StepExporter.h"
#include "rendering/Camera.h"
#include "rendering/MeshBuffer.h"
#include "rendering/PartWatch.h"
#include "rendering/Pipeline.h"
#include "rendering/Swapchain.h"
#include "rendering/VulkanContext.h"
#include "scene/PartBuilder.h"
#include "scene/SceneTypes.h"
#include "utils/math/Ray.h"

namespace app
{

// Host/device information the UI needs before the first frame
struct UiConfig
{
    float densityScale{2.6f};  // AConfiguration density / 160 (dp -> px)
    std::string dataDir;  // activity->internalDataPath (preferences, autosave, fallback for saves)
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
    void dropMeshes();
    void onWindowResized(ANativeWindow* window, int32_t width, int32_t height);
    void onTouchEvent(int32_t action, int32_t pointerCount, float x0, float y0, float x1, float y1);

    // CAD Scene & Parametric Modeling controls
    void setPrimitive(PrimitiveType type);
    void rebuildGeometry();
    // Builds the part again from its values: at once, or on the worker if that is slow. If the
    // values can't be built it goes back to the last ones that could, says why and returns false.
    bool rebuildObjectGeometry(size_t index);
    // Project saves replace only the session's own file unless replaceConfirmed; see requestSave()
    bool saveWorkspace(bool replaceConfirmed = false);
    bool saveMCADX(bool replaceConfirmed = false);
    bool loadScene(const std::string& filepath);  // autosave restore; user loads: requestLoad()
    // Reads an STL or OBJ file, then asks for its unit (ui/PopupImport.cpp). `picked`: the file is
    // the app's own copy from "Open file...", deleted once it is read.
    void importMeshFile(const std::string& path, const std::string& displayName, bool picked);
    void refreshDiscoveredFiles();
    // "Open file..." shows the system picker; its result comes back later through openPickedFile()
    void setOpenFileCallback(std::function<void()> cb) { m_openFileCallback = std::move(cb); }
    // Opens an address in the browser; returns false if that isn't possible
    void setOpenWebPageCallback(std::function<bool(const char*)> cb)
    {
        m_openWebPageCallback = std::move(cb);
    }
    // path is a temporary copy, deleted once it has been loaded or declined
    void openPickedFile(const std::string& path, const std::string& displayName,
                        const std::string& error);
    bool hasOpenPopup() const;
    void setExportPath(const std::string& path) { m_exportPath = path; }
    const std::string& getExportPath() const { return m_exportPath; }
    const std::string& getExportStatus() const { return m_exportStatus; }
    const std::string& getProjectStatus() const { return m_projectStatus; }
    const std::string& getImportStatus() const { return m_importStatus; }

    // Custom File Naming & Touch QWERTY Keyboard
    void setCustomFileName(const char* name);
    const char* getCustomFileName() const { return m_customFileName; }
    // onDone(applied) runs when the popup closes: true after Apply, false on Cancel/BACK
    void openKeyboardPopup(std::function<void(bool applied)> onDone = nullptr);

    // Architectural BIM & Blueprint controls
    void addWallChainPoint(const utils::math::Vec3f& pt);
    void clearWallChain() { m_wallChainPoints.clear(); }
    void closeWallLoop();
    bool isArchBlueprintMode() const { return m_archBlueprintMode; }
    void setArchBlueprintMode(bool enabled) { m_archBlueprintMode = enabled; }

    // 2D Sketch & Extrude / Revolve controls
    void rebuildSketchMesh();
    void undoSketchPoint();
    void clearSketch();

    // History & Undo / Redo controls
    HistoryState captureCurrentState() const;
    void restoreState(const HistoryState& state);
    void pushUndoState();
    void dropUnusedUndoState();  // the change it was saved for didn't happen
    // Stops a running modelling step and waits for it; the scene stays as it is
    void cancelJob();
    void undo();
    void redo();
    size_t getUndoCount() const { return m_undoStack.size(); }
    size_t getRedoCount() const { return m_redoStack.size(); }

    // Session persistence across window loss / process death
    SessionState exportSession() const;
    void importSession(const SessionState& session);  // requires init() to have completed
    bool autosave(const std::string& path);           // also writes the project name record
    // Name and project file that belong to the autosaved scene; call after loading it. A missing or
    // damaged record leaves the default name.
    void restoreProjectRecord(const std::string& autosavePath);
    static std::string projectRecordPath(const std::string& autosavePath);

    // Unsaved-work tracking: set by any scene edit, cleared by a successful save/load or a fresh
    // default scene
    bool isDirty() const { return m_dirty; }
    void markDirty() { m_dirty = true; }

    // Android BACK key: closes the top popup / steps back in the exit flow, or opens the exit flow.
    // Returns true if consumed. Applied on the next frame.
    bool handleBackPressed();

    // 3D Point-to-Point Caliper & Measurement controls
    ToolMode getMode() const { return m_mode; }
    // Starts a mode (and closes the sheet) or, with ToolMode::Select, ends the current one
    void setMode(ToolMode mode);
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
    // Minimum touch target edge: 44 dp also when the UI size is Small
    float touchTarget() const { return std::max(dp(44.0f), 44.0f * m_uiConfig.densityScale); }
    void setDensityScale(float densityScale);  // applied before the next frame
    void setUiSize(float size);                // user UI size; saved to ui_prefs.txt
    void saveUiLayout() const;                 // write imgui.ini (window positions/sizes)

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
    // As they were when the finger went down, to put back if the system cancels the touch
    std::optional<rendering::Camera> m_cameraAtDown;
    std::vector<utils::math::Vec3f> m_sketchAtDown;

    // Camera moves (CADAppView.cpp). Requests are carried out by updateCamera(), before anything of
    // the frame is drawn, so that the picture, the overlays and picking always agree.
    enum class ViewDirection
    {
        Current,
        Iso,
        Top,
        Front,
        Right
    };
    enum class FitRequest
    {
        None,
        IfHidden,
        Always
    };
    void requestView(ViewDirection direction);  // turn that way and fit all parts
    // Fit all parts, but only if one of those from `firstPart` on isn't fully visible
    void requestFitIfHidden(size_t firstPart);
    void appendPreviewCorners(std::vector<utils::math::Vec3f>& out);
    bool sceneLooksTiny();
    void stopCameraMove();
    rendering::Camera settledCamera() const;  // where the current move ends
    FitRequest m_fitRequest{FitRequest::None};
    ViewDirection m_fitDirection{ViewDirection::Current};
    size_t m_fitFirstPart{0};
    rendering::PartWatch m_partWatch;
    rendering::PartWatch m_previewWatch;
    int m_fitDelay{0};
    rendering::Camera m_cameraMoveFrom;
    std::optional<rendering::Camera> m_cameraMoveTo;
    float m_cameraMoveTime{0.0f};

    // onTouchEvent() handlers, one per action, and the per-mode tap dispatch (CADAppInput.cpp)
    void onTouchDown(float x0, float y0);
    void onTouchPointerDown(int32_t pointerCount, float x0, float y0, float x1, float y1);
    void onTouchUp(float x0, float y0);
    void dispatchTap(const utils::math::Ray& ray, float x0, float y0);
    void onTouchCancel();
    void onTouchPointerUp(int32_t pointerCount, float x0, float y0);
    void onTouchMove(int32_t pointerCount, float x0, float y0, float x1, float y1);
    void tapMeasure(const utils::math::Ray& ray);
    void tapWallChain(const utils::math::Ray& ray);
    void tapSketch(const utils::math::Ray& ray);
    void tapPickSurface(const utils::math::Ray& ray);
    void tapSelect(const utils::math::Ray& ray, float x0, float y0);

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
    std::string m_exportPath;  // set by main.cpp
    std::string m_exportStatus;
    std::string m_projectStatus;
    bool m_showProjectStatus{false};  // open the File tab and scroll to m_projectStatus
    std::string m_importStatus;
    std::vector<std::string> m_discoveredMeshFiles;
    int m_selectedMeshFileIdx{0};

    // Project file last saved or loaded in this session: saving to it again never asks
    std::string m_projectFile;
    bool writeProjectRecord(const std::string& path) const;
    enum class ProjectFormat
    {
        None,
        Mcad,
        Mcadx
    };
    ProjectFormat currentFormat() const;     // of the open project file; .mcad if there is none
    void requestSave(ProjectFormat format);  // asks before replacing any other existing file
    bool saveProject(ProjectFormat format, bool replaceConfirmed);
    void renderReplaceConfirm();
    ProjectFormat m_pendingSave{ProjectFormat::None};

    // Exports (CADAppExport.cpp) ask before replacing a file, unless this session exported it
    enum class ExportFormat
    {
        None,
        Stl,
        Obj,
        Step,
        Dxf
    };
    static const char* exportExtension(ExportFormat format);
    void requestExport(ExportFormat format);
    bool exportFile(ExportFormat format, bool replaceConfirmed);
    std::set<std::string> m_exportedFiles;
    std::map<std::string, std::string> m_exportedBeside;  // file that can't be replaced -> ours
    std::string exportDownloadPath(ExportFormat format) const;
    ExportFormat m_pendingExport{ExportFormat::None};
    bool m_replaceConfirmNeedOpen{false};

    // User loads: ask first if there is unsaved work, then replace the scene and its history
    struct LoadRequest
    {
        ProjectFormat format{ProjectFormat::None};
        std::vector<std::string> paths;  // tried in order until one loads
        std::string pickedName;          // not empty: paths[0] is a temporary copy of this file
    };
    void requestLoad(ProjectFormat format);         // the current project name, newest copy first
    void requestLoadFile(const std::string& path);  // .mcad or .mcadx by extension
    void requestLoad(LoadRequest request);
    bool loadProject(const LoadRequest& request);  // on failure only m_projectStatus changes
    static void discardTemporaryCopy(const LoadRequest& request);
    void replaceScene(std::vector<SceneObject> objects);
    void renderLoadConfirm();
    LoadRequest m_pendingLoad;
    bool m_loadConfirmNeedOpen{false};
    void renderImportDialog();
    void startImport(float scale);
    void setImportStatus(const std::string& text, bool error, bool picked);
    std::shared_ptr<MeshImport> m_pendingImport;
    ImportUnit m_importUnit{ImportUnit::Millimetre};  // kept in ui_prefs.txt
    bool m_importCentre{true};
    bool m_importNeedOpen{false};

    // Lifecycle exit callback
    std::function<void(bool clearSession)> m_exitCallback;
    std::function<void()> m_openFileCallback;
    std::function<bool(const char*)> m_openWebPageCallback;

    // Shell state (ui/Shell.cpp)
    ToolMode m_mode{ToolMode::Select};
    float m_modeBarH{0.0f};  // height in px of the mode bar drawn in this frame, 0 without one
    // Section of the sketch page to scroll to when it is shown next
    bool m_showMakeSection{false};  // scroll the Sketch page to "Make a part"
    UiTab m_tab{UiTab::Parts};
    AddPage m_addPage{AddPage::Shapes};
    EditPage m_editPage{EditPage::Size};
    SheetState m_sheet{SheetState::Closed};
    float m_sheetH{-1.0f};  // current height in px, eased; -1 until the first frame
    bool m_sheetDragging{false};
    float m_sheetDragStartH{0.0f};
    float m_sheetDragDelta{0.0f};
    std::string m_toast;  // short message below the top bar
    bool m_toastError{false};
    double m_toastTime{-100.0};
    bool m_showHelpWindow{false};
    int m_helpTab{0};
    bool m_helpExpandAll{false};

    // Scene geometry & Multi-object scene graph
    std::vector<SceneObject> m_objects;
    int m_selectedIndex{0};
    bool m_multiSelectTapMode{false};
    std::string m_csgStatus;
    bool m_csgStatusIsError{false};
    std::unique_ptr<rendering::MeshBuffer> m_gridMesh;

    // CSG operations
    enum class CsgOp
    {
        None,
        Subtract,
        Union
    };
    std::vector<size_t> csgPositiveParts(CsgOp op) const;
    std::vector<size_t> csgCutters() const;
    void requestCsgOp(CsgOp op);
    void applyCsgSubtract();
    void applyUnion();
    // Runs `go`, but asks first if building parts among `parts` would lose their editable sizes
    void askBeforeBaking(const std::vector<size_t>& parts, std::function<void()> go);
    void renderBakeConfirm();
    std::function<void()> m_bakeGo;
    std::string m_bakeNames;
    bool m_bakeConfirmNeedOpen{false};

    // Slow modelling steps (CADAppTools.cpp). `work` runs on the worker with copies of its input;
    // the main thread then makes the GPU buffers and calls `apply`. Until then the scene is the old
    // one, and nothing can be edited. `undone` runs if there is no result.
    void startJob(const std::string& name, BackgroundJob::Work work,
                  std::function<void(JobResult&)> apply, std::function<void()> undone = nullptr);
    void finishJob();  // once per frame
    void renderWorkingPopup();
    void applyResult(JobResult& result, const std::vector<int>& places, std::vector<size_t> used);
    std::shared_ptr<const std::vector<SceneObject>> copyParts(
        const std::vector<size_t>& indices) const;
    void uploadPart(SceneObject& part);  // GPU buffers for the part's mesh
    std::unique_ptr<BackgroundJob> m_job;
    std::string m_jobName;
    std::function<void(JobResult&)> m_jobApply;
    std::function<void()> m_jobUndone;
    bool m_jobPopupNeedOpen{false};

    // Edit > Tools (ui/PanelTools.cpp)
    static constexpr size_t kMaxSeparateCopies = 200;
    using ToolStep = std::function<void(const SceneObject&, const SolidWithMaterials&,
                                        const geometry::ops::Context&, JobResult&)>;
    struct ToolPreview
    {
        const rendering::MeshBuffer* mesh{nullptr};
        std::vector<utils::math::Mat4f> places;
        bool seeThrough{false};  // the active part is drawn as glass to show what is inside
    };
    void renderToolsPage(size_t index);
    void renderPatternTool(size_t index);
    void renderMirrorTool(size_t index, const utils::math::Vec3f& lo, const utils::math::Vec3f& hi);
    void renderHollowTool(size_t index);
    void renderSliceTool(size_t index, const utils::math::Vec3f& lo, const utils::math::Vec3f& hi);
    void planeButtons(float* position, float lo, float hi);
    void applyPattern(size_t index);
    void applyMirror(size_t index);
    void applyHollow(size_t index);
    void applySlice(size_t index);
    void runTool(const char* name, size_t index, bool replace, ToolStep make);
    std::string freeName(const std::string& wanted, const std::vector<std::string>& more) const;
    static std::pair<utils::math::Vec3f, utils::math::Vec3f> worldBounds(const SceneObject& part);
    bool toolPreviewVisible() const;
    ToolPreview toolPreview();
    void hollowPreview(const SceneObject& part, std::vector<Vertex>& vertices,
                       std::vector<uint32_t>& indices) const;
    void slicePreview(const SceneObject& part, std::vector<Vertex>& vertices,
                      std::vector<uint32_t>& indices) const;
    ToolSettings m_tools;
    std::string m_toolsPart;  // the part the planes were placed for
    const void* m_toolsMesh{nullptr};
    std::array<float, 16> m_toolsPlace{};
    std::pair<utils::math::Vec3f, utils::math::Vec3f> m_toolsBounds;
    std::unique_ptr<rendering::MeshBuffer> m_previewMesh;
    std::array<float, 7> m_previewKey{};
    const void* m_previewOf{nullptr};
    std::array<float, 16> m_previewPlace{};

    // 2D Sketch & Extrude / Revolve state
    float m_snapStep{0.25f};  // m; 0: tapped points stay where they are
    float snapped(float v) const;
    void addFreehandPoint(float x, float y);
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
    float m_typedX{0.0f};  // "Point by numbers"
    float m_typedZ{0.0f};

    // Making parts from sketches (ui/PanelShape.cpp)
    MakeKind m_makeKind{MakeKind::Extrude};
    geometry::ops::ShapeParams m_newShape;
    // Kept sketches: [1] a sweep's path and profile, [2] a loft's bottom and top
    std::vector<utils::math::Vec3f> m_keptFirst[3];
    std::vector<utils::math::Vec3f> m_keptSecond[3];
    // The values being edited: those of the next part or of an existing one
    struct ShapeEdit
    {
        std::function<geometry::ops::ShapeParams*()> target;
        std::function<void()> changed;
        bool ofPart;
        bool hasFirst;  // the part has a sketch for its path or bottom
        bool hasSecond;
    };
    bool shapeNumber(const ShapeEdit& e, const char* label,
                     float geometry::ops::ShapeParams::*field, float step, float min, float max,
                     const char* format);
    bool shapeChoice(const ShapeEdit& e, const char* label, int geometry::ops::ShapeParams::*field,
                     const char* const names[], int count);
    bool shapeCheck(const ShapeEdit& e, const char* label, int geometry::ops::ShapeParams::*field);
    void renderExtrudeControls(const ShapeEdit& e);
    void renderSweepControls(const ShapeEdit& e);
    void renderLoftControls(const ShapeEdit& e);
    void renderKeptSketch(const char* role, std::vector<utils::math::Vec3f>& kept,
                          size_t minPoints);
    std::vector<utils::math::Vec3f> sketchOutline(bool path);
    std::string newShapeInputs(std::vector<utils::math::Vec3f>* first,
                               std::vector<utils::math::Vec3f>* second);
    void renderMakeSection();
    void makeShapeFromSketch();
    void renderSketchedPartSizes(size_t index);
    std::unique_ptr<rendering::MeshBuffer> m_sketchLineMesh;

    // History state
    static constexpr size_t kMaxHistory = 20;
    static constexpr size_t kMaxHistoryBytes = 256u << 20;  // fewer steps for heavy scenes
    std::vector<HistoryState> m_undoStack;
    std::vector<HistoryState> m_redoStack;

    // 3D Caliper & Measurement state
    bool m_measureSnapVertex{true};
    int m_measurePointCount{0};
    utils::math::Vec3f m_measurePtA{0.0f, 0.0f, 0.0f};
    utils::math::Vec3f m_measurePtB{0.0f, 0.0f, 0.0f};
    // The shell around the 3D view (Shell.cpp). Positions in px; "min"/"max" are the safe area.
    struct ShellLayout
    {
        ImVec2 min;
        ImVec2 max;
        float topBarBottom{0.0f};
        float bottomBarTop{0.0f};
        float halfH{0.0f};  // sheet heights
        float fullH{0.0f};
    };
    bool projectToScreen(const utils::math::Vec3f& world, ImVec2* screen) const;
    void renderCaliperOverlay();
    // The camera target is drawn in the middle of the free area between the bars and the sheet:
    // m_viewShiftY px below the screen centre (negative: above). Never saved.
    utils::math::Mat4f screenMatrix() const;  // world to screen, with the shift
    void updateViewShift(const ShellLayout& l);
    float settledCoveredHeight(const ShellLayout& l) const;
    void updateCamera(const ShellLayout& l);
    void startFit(const ShellLayout& l);
    void watchEditedPart(const ShellLayout& l);
    void watchToolPreview(const ShellLayout& l);
    bool partsFullyVisible(const ShellLayout& l, size_t first);
    bool boxesFullyVisible(const ShellLayout& l, const std::vector<utils::math::Vec3f>& all) const;
    // Place of the compass and the view buttons in the area that ends at `bottom`
    struct ViewButtons
    {
        int columns{0};  // 0: no room, both are hidden
        ImVec2 pos;
        ImVec2 size;
        ImVec2 blockMin;  // around the compass and the buttons
        ImVec2 blockMax;
    };
    ViewButtons viewButtons(const ShellLayout& l, float bottom) const;
    float m_viewShiftY{0.0f};
    bool m_viewShiftSet{false};

    // 3D Surface picking & Per-surface material
    void applySurfaceMaterial(SceneObject& obj, int targetSurfaceId, const SurfaceMaterial& mat);

    // Sync per-frame
    uint32_t m_currentFrame{0};
    uint64_t m_submitSerial{0};          // last submitted frame
    std::vector<uint64_t> m_slotSerial;  // per frame slot: serial its fence stands for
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
    void recreateSwapchain();  // waits for the device; also rebuilds the framebuffers
    void matchSurfaceSize();   // recreates the swapchain if the surface size has changed

    // UI & Rendering
    void renderImGui();
    ShellLayout shellLayout() const;
    float sheetTargetHeight(const ShellLayout& l) const;
    void openTab(UiTab tab);  // at half height if the sheet is closed
    void showToast(const std::string& text, bool error);
    void renderTopBar(const ShellLayout& l);
    void renderBottomBar(const ShellLayout& l);
    void renderSheet(const ShellLayout& l);
    void renderSheetHandle(const ShellLayout& l, ImVec2 size);
    void renderTabContent(float height);
    std::string sheetTitle() const;
    void renderModeBar(const ShellLayout& l);
    void renderModeActions();
    void openMakeSection();
    // Button that starts a mode from its tab, or ends it
    void modeButton(ToolMode mode, const char* start, const char* stop);
    void renderViewButtons(const ShellLayout& l);
    void renderToast(const ShellLayout& l);
    // Tab contents (Tab*.cpp), and the row of sub-tabs above them
    void renderSubTabs();
    void renderPartsTab();
    void renderPartList();
    void duplicateSelectedPart();
    void deleteSelectedPart();
    void renderAddTab();
    void renderShapesPage();
    void renderBuildingPage();
    void renderSketchPage();
    void addShape(PrimitiveType type);
    void addBuildingElement(PrimitiveType type);
    void stampSketchShape(float x, float z);  // at the origin
    void editNewPart();                       // opens Edit > Size
    void renderEditTab();
    void renderSizePage(size_t selIdx);
    void renderMaterialPage(size_t selIdx);
    void renderFaceTarget(SceneObject& obj);
    void renderViewTab();
    void renderMeasureControls();
    void renderStats();
    void renderFileTab();
    void renderFileScanner();
    static const char* partTypeName(const SceneObject& obj);
    // Grouped BIM editor for an editable BIM element (PanelBim.cpp)
    void renderBimInspector(int objIndex);
    // Rect of the compass gizmo's backing disc (Overlays.cpp); UI placed at the top keeps clear
    void compassRect(ImVec2* center, float* radius) const;

    // Last automatic BIM adjustment ("Adjusted: door width 1.40 -> 1.20 m to fit the wall"),
    // shown briefly by the BIM inspector
    std::string m_bimAdjustNote;
    double m_bimAdjustTime{-100.0};
    void reportBimAdjustment(const SceneObject& obj, const std::vector<std::string>& notes);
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
    bool stepButton(const char* id, float width);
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
    void renderBevelControls(FloatTarget width, IntTarget steps, bool plain,
                             std::function<void()> changed);
    bool drawVec3Control(const char* label, Vec3Target target, float step, float minVal,
                         float maxVal, float resetVal = 0.0f,
                         std::function<void()> onChanged = nullptr, bool lengths = false);
    void openNumpad(const char* title, float initialValue, float minVal, float maxVal,
                    float defaultVal, const char* format, std::function<void(float)> apply);
    void renderNumpadPopup();
    void renderCompassGizmo();
    void renderHelpWindow();
    void renderHelpText();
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
    bool m_stepUndoPending{false};  // stepper pressed, no step taken yet
    bool m_colorEditing{false};     // the current colour drag has saved its undo state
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
    float m_archWallThickness{0.225f};
    float m_archWallHeight{3.0f};
    std::vector<utils::math::Vec3f> m_wallChainPoints;
    bool m_archBlueprintMode{false};
    void renderArchBlueprintOverlay();
};

}  // namespace app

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
#include "ui/UiIcons.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"
#include "utils/math/Mat4.h"

namespace app
{

// Fallback on-screen limits (px) for the floating ImGui windows when the system-bar insets are
// unknown: below the status bar, clear of the side edges, and above the navigation bar (135 px
// 3-button bar on the S23 Ultra) so the bottom resize grip stays reachable.
static constexpr float kWindowTopMargin = 110.0f;
static constexpr float kWindowSideMargin = 20.0f;
static constexpr float kWindowBottomMargin = 150.0f;

void CADApp::initImGui(ANativeWindow* window)
{
    auto device = m_vkContext->getDevice();

    VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, 16},
                                        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16},
                                        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 16},
                                        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 16}};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 16 * sizeof(poolSizes) / sizeof(poolSizes[0]);
    poolInfo.poolSizeCount = static_cast<uint32_t>(sizeof(poolSizes) / sizeof(poolSizes[0]));
    poolInfo.pPoolSizes = poolSizes;

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &m_imguiDescriptorPool) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create ImGui descriptor pool");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
#ifdef IMGUI_ENABLE_TEST_ENGINE
    ImGui::GetCurrentContext()->TestEngineHookItems = true;  // tests/ui_probe.cpp
#endif
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Window positions/sizes persist in internal storage; loaded on the first NewFrame
    if (!m_uiConfig.dataDir.empty())
    {
        m_iniPath = m_uiConfig.dataDir + "/imgui.ini";
        io.IniFilename = m_iniPath.c_str();
    }
    else
    {
        io.IniFilename = nullptr;
    }

    loadUiFont();
    applyUiScale(m_uiScale);

    ImGui_ImplAndroid_Init(window);

    // Touch: only the title bar moves windows (drags on content scroll instead, see
    // applyTouchDragScroll), and windows resize from any edge. In 1.93 edge resizing does not
    // depend on ImGuiBackendFlags_HasMouseCursors, so that flag is not set.
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.ConfigWindowsResizeFromEdges = true;

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.ApiVersion = VK_API_VERSION_1_3;
    initInfo.Instance = m_vkContext->getInstance();
    initInfo.PhysicalDevice = m_vkContext->getPhysicalDevice();
    initInfo.Device = m_vkContext->getDevice();
    initInfo.QueueFamily = m_vkContext->getGraphicsQueueFamily();
    initInfo.Queue = m_vkContext->getGraphicsQueue();
    initInfo.DescriptorPool = m_imguiDescriptorPool;
    initInfo.MinImageCount = m_swapchain->getImageCount();
    initInfo.ImageCount = m_swapchain->getImageCount();
    initInfo.PipelineInfoMain.RenderPass = m_renderPass;
    initInfo.PipelineInfoMain.Subpass = 0;
    initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

    if (!ImGui_ImplVulkan_Init(&initInfo))
    {
        throw std::runtime_error("Failed to initialize ImGui Vulkan backend");
    }
}

// Base text size in dp; the font is rasterized at FontSizeBase * FontScaleMain px (sharp, no
// bitmap stretching)
static constexpr float kFontSizeDp = 15.0f;

// Adds a font from the APK's assets/fonts to the atlas; `merge` adds its glyphs to the font before
// it
static bool addAssetFont(const char* path, bool merge)
{
    AAssetManager* mgr = rendering::Pipeline::getAssetManager();
    AAsset* asset = mgr ? AAssetManager_open(mgr, path, AASSET_MODE_BUFFER) : nullptr;
    if (!asset)
        return false;
    const off_t len = AAsset_getLength(asset);
    void* data = len > 0 ? IM_ALLOC(static_cast<size_t>(len)) : nullptr;
    const bool read = data && AAsset_read(asset, data, static_cast<size_t>(len)) == len;
    AAsset_close(asset);
    if (!read)
    {
        IM_FREE(data);
        return false;
    }
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = true;  // atlas frees `data` with IM_FREE
    cfg.MergeMode = merge;
    if (!ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, static_cast<int>(len), 0.0f, &cfg))
        return false;
    LOGI("UI font: %s (%ld bytes)", path, static_cast<long>(len));
    return true;
}

void CADApp::loadUiFont()
{
    if (!addAssetFont("fonts/Roboto-Medium.ttf", false))
    {
        LOGE("UI font: assets/fonts/Roboto-Medium.ttf unavailable, using ImGui default font");
        ImGui::GetIO().Fonts->AddFontDefault();
    }
    const bool icons = addAssetFont("fonts/MaterialIcons-Regular.ttf", true);
    if (!icons)
        LOGE("UI font: assets/fonts/MaterialIcons-Regular.ttf unavailable, using text labels");
    ui::setIconsAvailable(icons);
}

// Rebuild the style for a UI scale: sizes scaled to `scale` px per dp, touch
// metrics and the theme colours. PushStyleColor overrides are per-frame and unaffected.
void CADApp::applyUiScale(float scale)
{
    m_uiScale = scale;
    ImGuiStyle style;
    theme::applyColors(style);
    style.ScaleAllSizes(scale);
    style.FontSizeBase = kFontSizeDp;
    style.FontScaleMain = scale;
    style.WindowRounding = dp(12.0f);
    style.PopupRounding = dp(12.0f);
    style.FrameRounding = dp(8.0f);
    style.GrabRounding = dp(8.0f);
    style.ScrollbarRounding = dp(3.0f);
    style.WindowBorderSize = 0.0f;
    style.PopupBorderSize = 0.0f;
    style.ItemSpacing = ImVec2(dp(8.0f), dp(6.0f));
    style.ScrollbarSize = dp(6.0f);  // shows the position only: content scrolls by dragging
    style.GrabMinSize = dp(14.0f);
    style.TouchExtraPadding = ImVec2(dp(4.0f), dp(4.0f));
    // One-line frames (buttons, combos, headers) reach the touch target height
    style.FramePadding.x = dp(10.0f);
    style.FramePadding.y = std::max(style.FramePadding.y, (touchTarget() - dp(kFontSizeDp)) * 0.5f);
    ImGui::GetStyle() = style;
    LOGI("UI scale %.3f (density %.3f x size %.2f), font %.1f px, touch %.0f px", scale,
         m_uiConfig.densityScale, m_uiSize, dp(kFontSizeDp), touchTarget());
}

// User "UI size" multipliers, offered in Display Layers & VSync
constexpr float kUiSizes[] = {0.85f, 1.0f, 1.15f, 1.3f};
const char* const kUiSizeNames[] = {"Small", "Normal", "Large", "Extra large"};

// ui_prefs.txt (key=value) survives every exit, including an explicit one
void CADApp::loadUiPrefs()
{
    if (m_uiConfig.dataDir.empty())
        return;
    std::ifstream in(m_uiConfig.dataDir + "/ui_prefs.txt");
    std::string line;
    while (std::getline(in, line))
    {
        if (line.rfind("ui_size=", 0) == 0)
        {
            float v = std::strtof(line.c_str() + 8, nullptr);
            for (float allowed : kUiSizes)
                if (std::abs(v - allowed) < 0.001f)
                    m_uiSize = allowed;
        }
        else if (line.rfind("import_unit=", 0) == 0)
        {
            m_importUnit = static_cast<ImportUnit>(
                std::clamp(std::atoi(line.c_str() + 12), 0, static_cast<int>(ImportUnit::Fit)));
        }
    }
    LOGI("UI prefs: ui_size=%.2f", m_uiSize);
}

void CADApp::saveUiPrefs() const
{
    if (m_uiConfig.dataDir.empty())
        return;
    std::ofstream out(m_uiConfig.dataDir + "/ui_prefs.txt", std::ios::trunc);
    out << "ui_size=" << m_uiSize << "\nimport_unit=" << static_cast<int>(m_importUnit) << "\n";
    if (!out)
        LOGE("UI prefs: cannot write %s/ui_prefs.txt", m_uiConfig.dataDir.c_str());
}

void CADApp::setUiSize(float size)
{
    if (size != m_uiSize)
    {
        m_uiSize = size;
        m_uiScaleDirty = true;
        saveUiPrefs();
    }
}

void CADApp::saveUiLayout() const
{
    if (ImGui::GetCurrentContext() && ImGui::GetIO().IniFilename)
        ImGui::SaveIniSettingsToDisk(ImGui::GetIO().IniFilename);
}

void CADApp::setDensityScale(float densityScale)
{
    if (densityScale > 0.0f && densityScale != m_uiConfig.densityScale)
    {
        m_uiConfig.densityScale = densityScale;
        m_uiScaleDirty = true;
    }
}

ImVec2 CADApp::uiAreaMin() const
{
    if (!m_safeInsets.valid)
        return ImVec2(kWindowSideMargin, kWindowTopMargin);
    return ImVec2(m_safeInsets.left + dp(8.0f), m_safeInsets.top + dp(8.0f));
}

ImVec2 CADApp::uiAreaMax() const
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!m_safeInsets.valid)
        return ImVec2(display.x - kWindowSideMargin, display.y - kWindowBottomMargin);
    return ImVec2(display.x - m_safeInsets.right - dp(8.0f),
                  display.y - m_safeInsets.bottom - dp(8.0f));
}

// Keep the current window fully inside the UI area (safe area + margin), shrinking it if needed.
// Runs every frame, so it also catches user moves and resizes.
void CADApp::keepCurrentWindowOnScreen()
{
    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    const ImVec2 lo = uiAreaMin();
    const ImVec2 hi = uiAreaMax();

    ImVec2 newSize(std::min(size.x, std::max(1.0f, hi.x - lo.x)),
                   std::min(size.y, std::max(1.0f, hi.y - lo.y)));
    ImVec2 newPos(std::clamp(pos.x, lo.x, std::max(lo.x, hi.x - newSize.x)),
                  std::clamp(pos.y, lo.y, std::max(lo.y, hi.y - newSize.y)));

    if (newSize.x != size.x || newSize.y != size.y)
        ImGui::SetWindowSize(newSize);
    if (newPos.x != pos.x || newPos.y != pos.y)
        ImGui::SetWindowPos(newPos);
}

// ImGui has no touch drag-to-scroll. Call inside a window before End(): once a finger drag on the
// window's content passes the threshold, scroll the innermost scrollable window under it and
// release the item that was pressed, so it does not fire on lift. A still hold (ButtonRepeat
// steppers) and a quick tap are below the threshold and behave as before.
void ui::applyTouchDragScroll()
{
    constexpr float kDragThreshold = 14.0f;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiWindow* hovered = g.HoveredWindow;
    if (!window || !hovered || hovered->RootWindow != window->RootWindow)
        return;
    if (hovered != window && !ImGui::IsWindowChildOf(hovered, window, true, false))
        return;  // the drag is outside this scrolling area (the sheet's handle, for example)
    if (g.MovingWindow || !ImGui::IsMouseDragging(ImGuiMouseButton_Left, kDragThreshold))
        return;

    // A press on window background makes the window's MoveId active (title-bar-only moving then
    // drops the move); that is a scroll drag, not a widget drag.
    bool backgroundPress = false;
    for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
    {
        backgroundPress |= (g.ActiveId == w->MoveId);
        if (w == window)
            break;
    }

    if (g.ActiveId != 0 && !backgroundPress)
    {
        // Sliders, drags and text inputs claim nav directions while active: let them have the drag
        if (g.ActiveIdUsingNavDirMask != 0)
            return;
        for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
        {
            if (g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) ||
                g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y))
                return;
            for (int n = 0; n < 4; ++n)
            {
                if (g.ActiveId == ImGui::GetWindowResizeCornerID(w, n) ||
                    g.ActiveId == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(n)))
                    return;
            }
            if (w == window)
                break;
        }
        ImGui::ClearActiveID();
    }

    const ImVec2 delta = g.IO.MouseDelta;
    for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
    {
        if (w->ScrollMax.x > 0.0f || w->ScrollMax.y > 0.0f)
        {
            if (w->ScrollMax.y > 0.0f && delta.y != 0.0f)
                ImGui::SetScrollY(w, w->Scroll.y - delta.y);
            if (w->ScrollMax.x > 0.0f && delta.x != 0.0f)
                ImGui::SetScrollX(w, w->Scroll.x - delta.x);
            break;
        }
        if (w == window)
            break;
    }
}

}  // namespace app

// The frame around the 3D view: top bar, view buttons, bottom tab bar and the sheet that holds the
// tabs. Everything is laid out in dp inside the safe area (see shellLayout()).

#include <algorithm>
#include <cmath>
#include <string>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ui/UiIcons.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

// Fixed parts of the shell: never moved, focused to the front or stored in imgui.ini
static constexpr ImGuiWindowFlags kShellFlags =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground;

static constexpr double kToastSeconds = 3.0;

struct TabInfo
{
    UiTab tab;
    const char* label;
    Icon icon;
};
static constexpr TabInfo kTabs[] = {{UiTab::Parts, "Parts", Icon::Parts},
                                    {UiTab::Add, "Add", Icon::Add},
                                    {UiTab::Edit, "Edit", Icon::Edit},
                                    {UiTab::View, "View", Icon::View},
                                    {UiTab::File, "File", Icon::File}};

// Moves `value` towards `target`, most of the way in about 150 ms
static float ease(float value, float target)
{
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    const float next = value + (target - value) * (1.0f - std::exp(-dt / 0.045f));
    return std::abs(target - next) < 0.5f ? target : next;
}

CADApp::ShellLayout CADApp::shellLayout() const
{
    const float margin = dp(8.0f);  // uiAreaMin/Max keep this margin, the bars don't
    ShellLayout l;
    l.min = ImVec2(uiAreaMin().x - margin, uiAreaMin().y - margin);
    l.max = ImVec2(uiAreaMax().x + margin, uiAreaMax().y + margin);
    l.topBarBottom = l.min.y + std::max(dp(52.0f), touchTarget());
    l.bottomBarTop = l.max.y - std::max(dp(56.0f), touchTarget() * 48.0f / 44.0f);
    l.fullH = std::max(0.0f, l.bottomBarTop - l.topBarBottom);
    l.halfH = std::min(l.fullH, ImGui::GetIO().DisplaySize.y * 0.45f);
    return l;
}

float CADApp::sheetTargetHeight(const ShellLayout& l) const
{
    switch (m_sheet)
    {
    case SheetState::Half:
        return l.halfH;
    case SheetState::Full:
        return l.fullH;
    case SheetState::Closed:
        break;
    }
    return 0.0f;
}

void CADApp::updateViewShift(const ShellLayout& l)
{
    // At full height the model is hidden, so the shift stays as it is at half height
    const float middle = (l.topBarBottom + l.bottomBarTop - settledCoveredHeight(l)) * 0.5f;
    const float target = middle - ImGui::GetIO().DisplaySize.y * 0.5f;
    m_viewShiftY = m_viewShiftSet ? ease(m_viewShiftY, target) : target;
    m_viewShiftSet = true;
}

utils::math::Mat4f CADApp::screenMatrix() const
{
    if (!m_swapchain || m_swapchain->getExtent().height == 0)
        return m_camera.getScreenMatrix(1.0f, 0.0f);
    const float w = static_cast<float>(m_swapchain->getExtent().width);
    const float h = static_cast<float>(m_swapchain->getExtent().height);
    return m_camera.getScreenMatrix(w / h, m_viewShiftY / h);
}

void CADApp::openTab(UiTab tab)
{
    if (m_sheet == SheetState::Closed)
        m_sheet = SheetState::Half;
    m_tab = tab;
}

void CADApp::showToast(const std::string& text, bool error)
{
    m_toast = text;
    m_toastError = error;
    m_toastTime = ImGui::GetTime();
}

void CADApp::renderImGui()
{
    finishJob();
    if (m_backPressed && m_job)
    {
        m_backPressed = false;
        m_job->cancel();
    }
    if (m_backPressed)
    {
        // BACK closes the top popup, steps back in the exit flow, closes Help, ends the mode,
        // closes the sheet, and finally asks to exit
        m_backPressed = false;
        ImGuiContext& g = *GImGui;
        if (ImGui::IsPopupOpen("Numeric keypad"))
            m_numpadCloseRequested = true;
        else if (m_showKeyboardPopup)
            m_keyboardCloseRequested = true;
        else if (m_exitStep != ExitStep::None)
            exitStepBack();
        else if (!g.OpenPopupStack.empty())
            ImGui::ClosePopupToLevel(g.OpenPopupStack.Size - 1, true);
        else if (m_showHelpWindow)
            m_showHelpWindow = false;
        else if (m_mode != ToolMode::Select)
            setMode(ToolMode::Select);
        else if (m_sheet != SheetState::Closed)
            m_sheet = SheetState::Closed;
        else
            setExitStep(ExitStep::Ask);
    }
    if (m_showProjectStatus)
        openTab(UiTab::File);
    if (!ImGui::IsAnyItemActive())
        m_colorEditing = false;  // the finger is up: the next colour change is a new edit

    const ShellLayout l = shellLayout();
    updateViewShift(l);  // before the overlays, so that they match this frame's picture
    updateCamera(l);
    renderCaliperOverlay();
    renderArchBlueprintOverlay();

    renderBottomBar(l);
    renderTopBar(l);
    renderSheet(l);
    renderModeBar(l);
    renderViewButtons(l);
    renderToast(l);
    if (m_showHelpWindow)
        renderHelpWindow();

    renderNumpadPopup();
    renderKeyboardPopup();
    renderExitFlow();
    renderBakeConfirm();
    renderReplaceConfirm();
    renderLoadConfirm();
    renderImportDialog();
    renderWorkingPopup();
}

void CADApp::renderTopBar(const ShellLayout& l)
{
    // The bar colour continues behind the status bar
    ImGui::GetBackgroundDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f), ImVec2(ImGui::GetIO().DisplaySize.x, l.topBarBottom),
        theme::u32(theme::kBackground));

    ImGui::SetNextWindowPos(l.min);
    ImGui::SetNextWindowSize(ImVec2(l.max.x - l.min.x, l.topBarBottom - l.min.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##TopBar", nullptr, kShellFlags))
    {
        const ImVec2 size = ImGui::GetWindowSize();
        const ImVec2 btn(dp(56.0f), size.y);
        ImDrawList* draw = ImGui::GetWindowDrawList();

        // Project name; tap to rename
        const float nameW = size.x - btn.x * 3.0f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##name", ImVec2(nameW, size.y)))
            openKeyboardPopup();
        if (ImGui::IsItemActive())
            draw->AddRectFilled(p, ImVec2(p.x + nameW, p.y + size.y), theme::u32(theme::kPressed));
        const float dotR = dp(4.0f);
        const float textX = p.x + dp(16.0f);
        const float textEnd = p.x + nameW - dp(8.0f) - (m_dirty ? dotR * 2.0f + dp(8.0f) : 0.0f);
        const ImVec2 ts = ImGui::CalcTextSize(m_customFileName);
        const float shownW = std::min(ts.x, textEnd - textX);
        const float textY = p.y + (size.y - ts.y) * 0.5f;
        ImGui::RenderTextEllipsis(draw, ImVec2(textX, textY), ImVec2(textEnd, textY + ts.y),
                                  textEnd, m_customFileName, nullptr, &ts);
        if (m_dirty)
            draw->AddCircleFilled(ImVec2(textX + shownW + dp(8.0f) + dotR, p.y + size.y * 0.5f),
                                  dotR, theme::u32(theme::kWarning));

        // The number of steps that can be undone or redone is part of the label
        auto countLabel = [](const char* name, size_t n)
        { return n > 0 ? std::string(name) + " " + std::to_string(n) : std::string(name); };
        const std::string undoLabel = countLabel("Undo", m_undoStack.size());
        const std::string redoLabel = countLabel("Redo", m_redoStack.size());
        const bool canUndo = !m_undoStack.empty();
        const bool canRedo = !m_redoStack.empty();
        ImGui::SameLine();
        if (iconButton("##undo", Icon::Undo, undoLabel.c_str(), btn, canUndo))
            undo();
        ImGui::SameLine();
        if (iconButton("##redo", Icon::Redo, redoLabel.c_str(), btn, canRedo))
            redo();
        ImGui::SameLine();
        if (iconButton("##save", Icon::Save, "Save", btn))
            requestSave(currentFormat());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void CADApp::renderBottomBar(const ShellLayout& l)
{
    // The bar colour continues behind the navigation bar
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, l.bottomBarTop), display,
                                                  theme::u32(theme::kBackground));

    ImGui::SetNextWindowPos(ImVec2(l.min.x, l.bottomBarTop));
    ImGui::SetNextWindowSize(ImVec2(l.max.x - l.min.x, l.max.y - l.bottomBarTop));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##BottomBar", nullptr, kShellFlags))
    {
        const ImVec2 size = ImGui::GetWindowSize();
        const ImVec2 cell(size.x / static_cast<float>(IM_ARRAYSIZE(kTabs)), size.y);
        for (const TabInfo& t : kTabs)
        {
            const bool active = m_sheet != SheetState::Closed && m_tab == t.tab;
            if (t.tab != UiTab::Parts)
                ImGui::SameLine();
            if (iconButton(t.label, t.icon, t.label, cell, true, active))
            {
                if (active)
                {
                    m_sheet = SheetState::Closed;
                }
                else
                {
                    m_tab = t.tab;
                    m_sheet = SheetState::Half;
                }
                LOGI("tab: %s %s", t.label, active ? "closed" : "open");
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void CADApp::renderSheet(const ShellLayout& l)
{
    const float target = sheetTargetHeight(l);
    if (m_sheetH < 0.0f)  // first frame of this window: no animation
        m_sheetH = target;
    else if (!m_sheetDragging)
        m_sheetH = ease(m_sheetH, target);
    m_sheetH = std::min(m_sheetH, l.fullH);
    if (m_sheetH < 1.0f)
    {
        m_sheetDragging = false;
        return;
    }

    const ImVec2 pos(l.min.x, l.bottomBarTop - m_sheetH);
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(l.max.x - l.min.x, m_sheetH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::Begin("##Sheet", nullptr, kShellFlags);
    if (visible)
    {
        const ImVec2 size = ImGui::GetWindowSize();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y),
                            theme::u32(theme::kSurface), dp(16.0f), ImDrawFlags_RoundCornersTop);

        // Header: the handle to drag, and what the sheet shows
        const float headerH = touchTarget();
        renderSheetHandle(l, ImVec2(size.x, headerH));
        const std::string title = sheetTitle();
        const ImVec2 ts = ImGui::CalcTextSize(title.c_str());
        const float textY = pos.y + dp(12.0f) + (headerH - dp(12.0f) - ts.y) * 0.5f;
        ImGui::RenderTextEllipsis(draw, ImVec2(pos.x + dp(16.0f), textY),
                                  ImVec2(pos.x + size.x - dp(16.0f), textY + ts.y),
                                  pos.x + size.x - dp(16.0f), title.c_str(), nullptr, &ts);
    }
    ImGui::PopStyleVar(3);

    if (visible)
    {
        renderSubTabs();
        const float contentH = ImGui::GetContentRegionAvail().y;
        if (contentH > 1.0f)
            renderTabContent(contentH);
    }
    ImGui::End();
}

// Drag to resize the sheet; when the finger lifts it snaps to closed, half or full
void CADApp::renderSheetHandle(const ShellLayout& l, ImVec2 size)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##handle", size);
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(p.x + size.x * 0.5f - dp(18.0f), p.y + dp(6.0f)),
        ImVec2(p.x + size.x * 0.5f + dp(18.0f), p.y + dp(10.0f)),
        theme::u32(ImGui::IsItemActive() ? theme::kText : theme::kMutedText), dp(2.0f));

    if (ImGui::IsItemActivated())
        m_sheetDragStartH = m_sheetH;
    const bool touching = ImGui::IsMousePosValid();  // a cancelled touch has no position
    if (ImGui::IsItemActive() && touching)
    {
        const float dy = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, dp(4.0f)).y;
        if (dy != 0.0f)
            m_sheetDragging = true;
        if (m_sheetDragging)
        {
            m_sheetH = std::clamp(m_sheetDragStartH - dy, 0.0f, l.fullH);
            m_sheetDragDelta = m_sheetH - m_sheetDragStartH;
        }
    }
    if (m_sheetDragging && !ImGui::IsItemActive())
    {
        m_sheetDragging = false;
        if (!touching)
            return;  // cancelled: back to where it was
        // The next stop in the drag's direction once the finger has moved 40 dp, else the same one
        const float stops[] = {0.0f, l.halfH, l.fullH};
        int nearest = static_cast<int>(m_sheet);
        if (std::abs(m_sheetDragDelta) >= dp(40.0f))
        {
            const float aim = m_sheetH + std::copysign(dp(60.0f), m_sheetDragDelta);
            for (int i = 0; i < 3; ++i)
                if (std::abs(stops[i] - aim) < std::abs(stops[nearest] - aim))
                    nearest = i;
        }
        m_sheet = static_cast<SheetState>(nearest);
        LOGI("sheet: %s", nearest == 0 ? "closed" : nearest == 1 ? "half" : "full");
    }
}

std::string CADApp::sheetTitle() const
{
    if (m_tab == UiTab::Edit && m_selectedIndex >= 0 &&
        m_selectedIndex < static_cast<int>(m_objects.size()))
    {
        const SceneObject& obj = m_objects[static_cast<size_t>(m_selectedIndex)];
        return obj.name + " - " + partTypeName(obj);
    }
    return kTabs[static_cast<int>(m_tab)].label;
}

// Add and Edit have sub-tabs, which stay in place while the page below them scrolls
void CADApp::renderSubTabs()
{
    static const char* const kAddPages[] = {"Shapes", "Building", "Sketch"};
    static const char* const kEditPages[] = {"Size", "Position", "Material", "Tools"};
    const bool add = m_tab == UiTab::Add;
    const bool edit = m_tab == UiTab::Edit && m_selectedIndex >= 0 &&
                      m_selectedIndex < static_cast<int>(m_objects.size());
    if ((!add && !edit) || ImGui::GetContentRegionAvail().y < touchTarget())
        return;
    ImGui::Indent(dp(16.0f));
    int page = add ? static_cast<int>(m_addPage) : static_cast<int>(m_editPage);
    if (segmentedTabs(add ? kAddPages : kEditPages, add ? 3 : 4, &page, touchTarget(), dp(16.0f)))
    {
        if (add)
            m_addPage = static_cast<AddPage>(page);
        else
            m_editPage = static_cast<EditPage>(page);
    }
    ImGui::Unindent(dp(16.0f));
}

// The scrolling part of the sheet. Each page is its own child window, so it keeps its scroll
// position.
void CADApp::renderTabContent(float height)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(dp(16.0f), dp(8.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    const int page = m_tab == UiTab::Add    ? static_cast<int>(m_addPage)
                     : m_tab == UiTab::Edit ? static_cast<int>(m_editPage)
                                            : 0;
    const std::string id =
        std::string(kTabs[static_cast<int>(m_tab)].label) + "/" + std::to_string(page);
    const bool visible =
        ImGui::BeginChild(id.c_str(), ImVec2(0.0f, height), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar(2);
    if (visible)
    {
        ImGui::PushTextWrapPos(0.0f);
        switch (m_tab)
        {
        case UiTab::Parts:
            renderPartsTab();
            break;
        case UiTab::Add:
            renderAddTab();
            break;
        case UiTab::Edit:
            renderEditTab();
            break;
        case UiTab::View:
            renderViewTab();
            break;
        case UiTab::File:
            renderFileTab();
            break;
        }
        ImGui::PopTextWrapPos();
        applyTouchDragScroll();
    }
    ImGui::EndChild();
}

CADApp::ViewButtons CADApp::viewButtons(const ShellLayout& l, float bottom) const
{
    constexpr int kCount = 4;
    ImVec2 c;
    float r = 0.0f;
    compassRect(&c, &r);
    const float btnW = dp(56.0f);
    const float btnH = touchTarget();
    const float gap = dp(6.0f);

    ViewButtons v;
    if (c.y + r + gap > bottom)
        return v;  // the sheet covers this area
    auto place = [&](int columns)
    {
        const int rows = kCount / columns;
        v.columns = columns;
        v.size = ImVec2(btnW * static_cast<float>(columns) + gap * static_cast<float>(columns - 1),
                        btnH * static_cast<float>(rows) + gap * static_cast<float>(rows - 1));
    };
    place(1);
    if (c.y + r + gap + v.size.y + gap <= bottom)
    {
        v.pos = ImVec2(c.x + r - v.size.x, c.y + r + gap);  // under the compass
    }
    else
    {
        // Left of the compass: one row, or two where the screen is too narrow for it
        place(kCount);
        if (c.x - r - gap - v.size.x < l.min.x + gap)
            place(2);
        v.pos = ImVec2(c.x - r - gap - v.size.x, c.y - r);
        if (v.columns == kCount)
            v.pos.y = c.y - v.size.y * 0.5f;
    }
    v.blockMin = ImVec2(std::min(v.pos.x, c.x - r), std::min(v.pos.y, c.y - r));
    v.blockMax = ImVec2(c.x + r, std::max(v.pos.y + v.size.y, c.y + r));
    if (v.blockMax.y + gap > bottom)
        return {};
    return v;
}

void CADApp::renderViewButtons(const ShellLayout& l)
{
    const ViewButtons v = viewButtons(l, l.bottomBarTop - m_sheetH - m_modeBarH);
    if (v.columns == 0)
        return;
    renderCompassGizmo();

    const float gap = dp(6.0f);
    ImGui::SetNextWindowPos(v.pos);
    ImGui::SetNextWindowSize(v.size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##ViewButtons", nullptr, kShellFlags))
    {
        struct ViewButton
        {
            const char* label;
            ViewDirection direction;
        };
        constexpr ViewButton kButtons[] = {{"Fit", ViewDirection::Current},
                                           {"Iso", ViewDirection::Iso},
                                           {"Top", ViewDirection::Top},
                                           {"Front", ViewDirection::Front}};
        for (int i = 0; i < IM_ARRAYSIZE(kButtons); ++i)
        {
            if (i % v.columns != 0)
                ImGui::SameLine();
            if (ImGui::Button(kButtons[i].label, ImVec2(dp(56.0f), touchTarget())))
                requestView(kButtons[i].direction);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// Result of the last save, for a few seconds. Drawn on top of everything; touches pass through.
void CADApp::renderToast(const ShellLayout& l)
{
    if (m_toast.empty() || ImGui::GetTime() - m_toastTime > kToastSeconds)
        return;
    const float pad = dp(12.0f);
    const float x = l.min.x + dp(8.0f);
    const float y = l.topBarBottom + dp(8.0f);
    const float maxW = l.max.x - dp(88.0f) - x;  // clear of the compass
    const ImVec2 ts = ImGui::CalcTextSize(m_toast.c_str(), nullptr, false, maxW - pad * 2.0f);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(ImVec2(x, y), ImVec2(x + ts.x + pad * 2.0f, y + ts.y + pad * 2.0f),
                        theme::u32(theme::kControl), dp(8.0f));
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x + pad, y + pad),
                  theme::u32(m_toastError ? theme::kErrorText : theme::kSuccess), m_toast.c_str(),
                  nullptr, maxW - pad * 2.0f);
}

}  // namespace app

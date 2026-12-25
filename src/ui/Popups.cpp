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
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"
#include "utils/math/Mat4.h"

namespace app
{

void CADApp::renderNumpadPopup()
{
    if (m_numpadNeedOpen)
    {
        ImGui::OpenPopup("Numeric keypad");
        m_numpadNeedOpen = false;
    }

    // Keys: up to 1.6 touch targets wide, 4 columns that fit the UI area; at least touch-high
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float spacingX = st.ItemSpacing.x;
    const float maxContentW = (areaMax.x - areaMin.x) - st.WindowPadding.x * 2.0f;
    const float btnW = std::min(touchTarget() * 1.6f, (maxContentW - spacingX * 3.0f) / 4.0f);
    const float btnH = touchTarget();
    const float gridW = btnW * 4.0f + spacingX * 3.0f;

    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Numeric keypad", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        keepCurrentWindowOnScreen();
        if (m_numpadCloseRequested)  // BACK key: same as Cancel
        {
            m_numpadCloseRequested = false;
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + gridW);
        ImGui::Text("Set %s  [Range: %.1f to %.1f]", m_numpad.title.c_str(), m_numpad.minVal,
                    m_numpad.maxVal);
        ImGui::PopTextWrapPos();
        ImGui::Separator();

        // Large display box showing current typed input string
        // Readout height follows the (1.3x) font size and padding so the value is never clipped
        const float readoutH =
            ImGui::GetFontSize() * 1.3f + ImGui::GetStyle().WindowPadding.y * 2.0f;
        ImGui::BeginChild("NumpadDisplay", ImVec2(gridW, readoutH), true,
                          ImGuiWindowFlags_NoScrollbar);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.3f);
        ImGui::TextUnformatted(m_numpad.inputBuffer.empty() ? "0" : m_numpad.inputBuffer.c_str());
        ImGui::PopFont();
        ImGui::EndChild();

        ImGui::Spacing();

        // Keypad grid
        ImVec2 btnSize(btnW, btnH);

        auto appendChar = [&](char c)
        {
            if (c == '.')
            {
                if (m_numpad.inputBuffer.find('.') == std::string::npos)
                {
                    if (m_numpad.inputBuffer.empty())
                        m_numpad.inputBuffer = "0.";
                    else
                        m_numpad.inputBuffer += '.';
                }
            }
            else
            {
                if (m_numpad.inputBuffer == "0")
                    m_numpad.inputBuffer.clear();
                m_numpad.inputBuffer += c;
            }
        };

        // Row 1: 7, 8, 9, Backspace
        if (ImGui::Button("7", btnSize))
            appendChar('7');
        ImGui::SameLine();
        if (ImGui::Button("8", btnSize))
            appendChar('8');
        ImGui::SameLine();
        if (ImGui::Button("9", btnSize))
            appendChar('9');
        ImGui::SameLine();
        if (ImGui::Button("<-", btnSize))
        {
            if (!m_numpad.inputBuffer.empty())
                m_numpad.inputBuffer.pop_back();
        }

        // Row 2: 4, 5, 6, Clear
        if (ImGui::Button("4", btnSize))
            appendChar('4');
        ImGui::SameLine();
        if (ImGui::Button("5", btnSize))
            appendChar('5');
        ImGui::SameLine();
        if (ImGui::Button("6", btnSize))
            appendChar('6');
        ImGui::SameLine();
        if (ImGui::Button("C", btnSize))
        {
            m_numpad.inputBuffer.clear();
        }

        // Row 3: 1, 2, 3, +/-
        if (ImGui::Button("1", btnSize))
            appendChar('1');
        ImGui::SameLine();
        if (ImGui::Button("2", btnSize))
            appendChar('2');
        ImGui::SameLine();
        if (ImGui::Button("3", btnSize))
            appendChar('3');
        ImGui::SameLine();
        if (ImGui::Button("+/-", btnSize))
        {
            if (!m_numpad.inputBuffer.empty() && m_numpad.inputBuffer[0] == '-')
                m_numpad.inputBuffer.erase(0, 1);
            else if (!m_numpad.inputBuffer.empty() && m_numpad.inputBuffer != "0")
                m_numpad.inputBuffer.insert(0, "-");
        }

        // Row 4: 0, ., Reset
        float zeroW = btnW * 2.0f + ImGui::GetStyle().ItemSpacing.x;
        if (ImGui::Button("0", ImVec2(zeroW, btnH)))
            appendChar('0');
        ImGui::SameLine();
        if (ImGui::Button(".", btnSize))
            appendChar('.');
        ImGui::SameLine();
        if (ImGui::Button("Rst", btnSize))
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.2f", m_numpad.defaultVal);
            m_numpad.inputBuffer = buf;
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Bottom action buttons: Apply and Cancel
        float actionBtnW =
            (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;

        theme::pushAccentButton();
        if (ImGui::Button("Apply", ImVec2(actionBtnW, btnH)))
        {
            float val = 0.0f;
            bool parsed = false;
            try
            {
                if (!m_numpad.inputBuffer.empty())
                {
                    val = std::stof(m_numpad.inputBuffer);
                    parsed = true;
                }
            }
            catch (...)
            {
            }
            if (parsed && m_numpad.apply)
            {
                if (val < m_numpad.minVal)
                    val = m_numpad.minVal;
                if (val > m_numpad.maxVal)
                    val = m_numpad.maxVal;
                pushUndoState();
                m_numpad.apply(val);
            }
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }
        theme::popButtonColors();

        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(actionBtnW, btnH)))
        {
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

void CADApp::openKeyboardPopup(std::function<void(bool applied)> onDone)
{
    m_keyboardBuffer = m_customFileName;
    m_keyboardError.clear();
    m_keyboardDone = std::move(onDone);
    m_keyboardNeedOpen = true;
    m_showKeyboardPopup = true;
}

void CADApp::renderKeyboardPopup()
{
    if (m_keyboardNeedOpen)
    {
        ImGui::OpenPopup("Project name");
        m_keyboardNeedOpen = false;
    }

    // The popup spans the UI area width; 10 keys per row fill it, each at least touch-high
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float spacingX = st.ItemSpacing.x;
    const float contentW = (areaMax.x - areaMin.x) - st.WindowPadding.x * 2.0f;
    const float keyW = (contentW - spacingX * 9.0f) / 10.0f;
    const float keyH = touchTarget();

    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Project name", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        keepCurrentWindowOnScreen();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
        ImGui::TextUnformatted("Name for saving and exporting:");
        ImGui::PopTextWrapPos();
        ImGui::Separator();

        // Close on request (BACK key) and on Cancel/Apply: the callback runs after the popup has
        // closed, so it may open the next popup
        int closeResult = -1;  // -1 = stay open, 0 = cancelled, 1 = applied
        if (m_keyboardCloseRequested)
        {
            m_keyboardCloseRequested = false;
            closeResult = 0;
        }

        // Large display box showing current typed input string
        // Height follows the (1.3x) font size and padding; width fills the popup. A long name
        // shows its end, where typing happens.
        const float readoutH =
            ImGui::GetFontSize() * 1.3f + ImGui::GetStyle().WindowPadding.y * 2.0f;
        ImGui::BeginChild("KeyboardDisplay", ImVec2(0.0f, readoutH), true,
                          ImGuiWindowFlags_NoScrollbar);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.3f);
        const char* shown = m_keyboardBuffer.empty() ? "_" : m_keyboardBuffer.c_str();
        const float avail = ImGui::GetContentRegionAvail().x;
        while (shown[0] && shown[1] && ImGui::CalcTextSize(shown).x > avail)
            ++shown;
        ImGui::TextColored(theme::kAccentText, "%s", shown);
        ImGui::PopFont();
        ImGui::EndChild();

        ImGui::Spacing();

        ImVec2 keySize(keyW, keyH);

        auto appendChar = [&](char c)
        {
            if (m_keyboardBuffer.size() < 64)
            {
                m_keyboardBuffer += c;
                m_keyboardError.clear();
            }
        };

        // No side padding: the keys are narrow, and "m" and "w" were cut off at Extra large
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, st.FramePadding.y));

        // Row 1: Numbers 1-0
        const char row1[] = "1234567890";
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row1[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row1[i]);
        }

        // Row 2: QWERTYUIOP
        const char* row2Lower = "qwertyuiop";
        const char* row2Upper = "QWERTYUIOP";
        const char* row2 = m_keyboardShift ? row2Upper : row2Lower;
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row2[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row2[i]);
        }

        // Row 3: ASDFGHJKL_
        const char* row3Lower = "asdfghjkl_";
        const char* row3Upper = "ASDFGHJKL_";
        const char* row3 = m_keyboardShift ? row3Upper : row3Lower;
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row3[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row3[i]);
        }

        // Row 4: ZXCVBNM-, Backspace (two key widths). Shift moved to the action row, where its
        // label fits.
        const char* row4Lower = "zxcvbnm-";
        const char* row4Upper = "ZXCVBNM-";
        const char* row4 = m_keyboardShift ? row4Upper : row4Lower;
        for (int i = 0; i < 8; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row4[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row4[i]);
        }

        ImGui::SameLine();
        if (ImGui::Button("<-", ImVec2(keyW * 2.0f + spacingX, keyH)))
        {
            if (!m_keyboardBuffer.empty())
                m_keyboardBuffer.pop_back();
        }
        ImGui::PopStyleVar();

        ImGui::Spacing();
        ImGui::Separator();

        // Action Buttons: Shift, Clear, Cancel, Apply Name, sized from their labels and wrapped
        // to the next line when the row is full
        float rowX = 0.0f;
        auto actionButton = [&](const char* text)
        {
            const float w = ImGui::CalcTextSize(text).x + st.FramePadding.x * 2.0f;
            if (rowX > 0.0f && rowX + spacingX + w <= contentW)
            {
                ImGui::SameLine();
                rowX += spacingX;
            }
            else
            {
                rowX = 0.0f;
            }
            rowX += w;
            return ImGui::Button(text, ImVec2(w, keyH));
        };

        ImGui::PushStyleColor(ImGuiCol_Button, m_keyboardShift ? theme::kPressed : theme::kControl);
        if (actionButton(m_keyboardShift ? "Caps" : "Shift"))
            m_keyboardShift = !m_keyboardShift;
        ImGui::PopStyleColor();
        if (actionButton("Clear"))
        {
            m_keyboardBuffer.clear();
        }
        if (actionButton("Cancel"))
        {
            closeResult = 0;
        }
        theme::pushAccentButton();
        if (actionButton("Apply"))
        {
            // Save & Exit needs a real name; the plain rename keeps the old default fallback
            size_t first = m_keyboardBuffer.find_first_not_of(" \t");
            if (m_keyboardDone && first == std::string::npos)
            {
                m_keyboardError = "Name required";
            }
            else
            {
                size_t last = m_keyboardBuffer.find_last_not_of(" \t");
                std::string name = first == std::string::npos
                                       ? std::string()
                                       : m_keyboardBuffer.substr(first, last - first + 1);
                setCustomFileName(name.c_str());
                closeResult = 1;
            }
        }
        theme::popButtonColors();

        if (!m_keyboardError.empty())
        {
            ImGui::TextColored(theme::kErrorText, "%s", m_keyboardError.c_str());
        }

        if (closeResult >= 0)
        {
            m_showKeyboardPopup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();

        if (closeResult >= 0 && m_keyboardDone)
        {
            auto done = std::move(m_keyboardDone);
            m_keyboardDone = nullptr;
            done(closeResult == 1);
        }
    }
    else
    {
        m_showKeyboardPopup = false;
        m_keyboardCloseRequested = false;
    }
}

static const char* exitStepName(int step)
{
    static const char* kNames[] = {"None",           "Ask",   "Name",      "ConfirmOverwrite",
                                   "ConfirmDiscard", "Saved", "SaveFailed"};
    return (step >= 0 && step < 7) ? kNames[step] : "?";
}

bool CADApp::handleBackPressed()
{
    // Popup state is only reliable inside a frame, so the action is applied in renderImGui()
    m_backPressed = true;
    return true;
}

void CADApp::setExitStep(ExitStep step)
{
    m_exitStep = step;
    LOGI("exit: step=%s dirty=%d", exitStepName(static_cast<int>(step)), m_dirty ? 1 : 0);
    m_exitPopupNeedOpen = (step != ExitStep::None && step != ExitStep::Name);

    if (step == ExitStep::Name)
    {
        openKeyboardPopup(
            [this](bool applied)
            {
                if (!applied)
                {
                    setExitStep(ExitStep::Ask);
                    return;
                }
                const std::string name = m_customFileName;
                const std::string downloadPath = "/sdcard/Download/" + name + ".mcad";
                if ((fileExists(downloadPath) && !ownedByAnotherApp(downloadPath)) ||
                    std::filesystem::exists(m_uiConfig.dataDir + "/" + name + ".mcad"))
                {
                    setExitStep(ExitStep::ConfirmOverwrite);
                }
                else
                {
                    saveAndExit();
                }
            });
    }
    else if (step == ExitStep::Saved)
    {
        m_exitSavedTime = ImGui::GetTime();
    }
}

// BACK inside the exit flow: one level back, or out of it. Applied by renderExitFlow() from
// inside the step's modal so that the modal is closed too.
void CADApp::exitStepBack()
{
    switch (m_exitStep)
    {
    case ExitStep::ConfirmOverwrite:
        m_exitBackTarget = ExitStep::Name;
        m_exitBackPending = true;
        break;
    case ExitStep::ConfirmDiscard:
        m_exitBackTarget = ExitStep::Ask;
        m_exitBackPending = true;
        break;
    case ExitStep::Ask:
    case ExitStep::SaveFailed:
        m_exitBackTarget = ExitStep::None;
        m_exitBackPending = true;
        break;
    case ExitStep::Name:  // keyboard already closed: no modal to close
        setExitStep(ExitStep::Ask);
        break;
    case ExitStep::Saved:  // already exiting
    case ExitStep::None:
        break;
    }
}

void CADApp::saveAndExit()
{
    if (saveWorkspace(true))  // ConfirmOverwrite already asked
    {
        setExitStep(ExitStep::Saved);
    }
    else
    {
        m_exitError = m_projectStatus.empty() ? "Save failed" : m_projectStatus;
        setExitStep(ExitStep::SaveFailed);
    }
}

// One centred modal per exit step, rendered at top level (never inside another window)
void CADApp::renderExitFlow()
{
    const char* title = nullptr;
    switch (m_exitStep)
    {
    case ExitStep::Ask:
        title = "Exit MobileCAD?";
        break;
    case ExitStep::ConfirmOverwrite:
        title = "Replace File?";
        break;
    case ExitStep::ConfirmDiscard:
        title = "Discard Work?";
        break;
    case ExitStep::Saved:
        title = "Saved";
        break;
    case ExitStep::SaveFailed:
        title = "Save Failed";
        break;
    case ExitStep::None:
    case ExitStep::Name:  // handled by the file-name keyboard popup
        return;
    }

    if (m_exitPopupNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_exitPopupNeedOpen = false;
    }

    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    {
        return;
    }

    keepCurrentWindowOnScreen();
    // Full-width buttons: 240 dp, or the UI area width if narrower
    const ImVec2 btn(
        std::min(dp(240.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f),
        touchTarget());
    ExitStep next = m_exitStep;
    bool save = false;
    bool exitNow = false;
    ImGui::PushTextWrapPos(btn.x);

    switch (m_exitStep)
    {
    case ExitStep::Ask:
    {
        const bool canSave = !m_objects.empty();
        if (m_dirty && canSave)
        {
            ImGui::TextUnformatted("You have unsaved work.");
            ImGui::Spacing();
            if (ui::accentButton("Save & Exit", btn))
                next = ExitStep::Name;
            if (ui::dangerButton("Exit without saving", btn))
                next = ExitStep::ConfirmDiscard;
        }
        else
        {
            ImGui::TextUnformatted(canSave ? "All work is saved." : "The scene is empty.");
            ImGui::Spacing();
            if (ui::dangerButton("Exit", btn))
                exitNow = true;
        }
        if (ImGui::Button("Cancel", btn))
            next = ExitStep::None;
        break;
    }
    case ExitStep::ConfirmOverwrite:
        ImGui::Text("%s.mcad already exists. Replace it?", m_customFileName);
        ImGui::Spacing();
        if (ui::accentButton("Replace", btn))
            save = true;
        if (ImGui::Button("Rename", btn))
            next = ExitStep::Name;
        break;
    case ExitStep::ConfirmDiscard:
        ImGui::TextUnformatted("Discard all unsaved work? This can't be undone.");
        ImGui::Spacing();
        if (ui::dangerButton("Discard & Exit", btn))
            exitNow = true;
        if (ImGui::Button("Go back", btn))
            next = ExitStep::Ask;
        break;
    case ExitStep::Saved:
    {
        size_t arrow = m_projectStatus.find("-> ");
        if (arrow != std::string::npos)
            ImGui::Text("Saved to %s", m_projectStatus.c_str() + arrow + 3);
        else
            ImGui::TextUnformatted(m_projectStatus.c_str());
        ImGui::Dummy(ImVec2(btn.x, 1.0f));
        // A changed file name takes longer to read
        if (ImGui::GetTime() - m_exitSavedTime >= (arrow != std::string::npos ? 1.5 : 4.0))
            exitNow = true;
        break;
    }
    case ExitStep::SaveFailed:
        ImGui::TextColored(theme::kErrorText, "%s", m_exitError.c_str());
        ImGui::Spacing();
        if (ui::accentButton("Try another name", btn))
            next = ExitStep::Name;
        if (ImGui::Button("Back to app", btn))
            next = ExitStep::None;
        break;
    case ExitStep::None:
    case ExitStep::Name:
        break;
    }

    ImGui::PopTextWrapPos();
    if (m_exitBackPending)
    {
        m_exitBackPending = false;
        save = false;
        exitNow = false;
        next = m_exitBackTarget;
    }
    if (save || next != m_exitStep)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (save)
        saveAndExit();
    else if (next != m_exitStep)
        setExitStep(next);

    if (exitNow && !m_exitCallbackFired)
    {
        // Explicit exit: the session is cleared so the next launch starts fresh
        m_exitCallbackFired = true;
        LOGI("exit: finishing with cleared session");
        if (m_exitCallback)
            m_exitCallback(true);
    }
}

// Confirmation before a project save replaces a file this session neither saved nor loaded
void CADApp::renderReplaceConfirm()
{
    const ProjectFormat saveFormat = m_pendingSave;
    const ExportFormat exportFormat = m_pendingExport;
    const bool isExport = exportFormat != ExportFormat::None;
    if (saveFormat == ProjectFormat::None && !isExport)
        return;
    const char* title = isExport ? "Replace Exported File?" : "Replace Project File?";
    if (m_replaceConfirmNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_replaceConfirmNeedOpen = false;
    }

    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    {
        // Closed without a choice (BACK): same as Cancel
        LOGI("%s: replace cancelled", isExport ? "export" : "save");
        m_pendingSave = ProjectFormat::None;
        m_pendingExport = ExportFormat::None;
        return;
    }

    keepCurrentWindowOnScreen();
    const ImVec2 btn(
        std::min(dp(240.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f),
        touchTarget());
    ImGui::PushTextWrapPos(btn.x);
    ImGui::Text("%s%s already exists. Replace it?", m_customFileName,
                isExport                             ? exportExtension(exportFormat)
                : saveFormat == ProjectFormat::Mcadx ? ".mcadx"
                                                     : ".mcad");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    const bool replace = ui::accentButton("Replace", btn);
    const bool cancel = ImGui::Button("Cancel", btn);
    if (replace || cancel)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (!replace && !cancel)
        return;
    m_pendingSave = ProjectFormat::None;
    m_pendingExport = ExportFormat::None;
    if (!replace)
        LOGI("%s: replace cancelled", isExport ? "export" : "save");
    else if (isExport)
        exportFile(exportFormat, true);
    else
        saveProject(saveFormat, true);
}

// Confirmation before a user load drops unsaved work
void CADApp::renderLoadConfirm()
{
    if (m_pendingLoad.format == ProjectFormat::None)
        return;
    const char* title = "Open Project?";
    if (m_loadConfirmNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_loadConfirmNeedOpen = false;
    }

    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = false;
    bool cancel = true;  // closed without a choice (BACK): same as Cancel
    if (ImGui::BeginPopupModal(title, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    {
        keepCurrentWindowOnScreen();
        const ImVec2 btn(std::min(dp(240.0f), (areaMax.x - areaMin.x) -
                                                  ImGui::GetStyle().WindowPadding.x * 2.0f),
                         touchTarget());
        ImGui::PushTextWrapPos(btn.x);
        ImGui::TextUnformatted("You have unsaved work. Open anyway?");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        open = ui::accentButton("Open", btn);
        cancel = ImGui::Button("Cancel", btn);
        if (open || cancel)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!open && !cancel)
        return;

    const LoadRequest request = std::move(m_pendingLoad);
    m_pendingLoad = {};
    if (open)
        loadProject(request);
    else
        LOGI("load: cancelled");
    discardTemporaryCopy(request);
}

// Confirmation before a CSG operation turns editable BIM parts into baked solids
void CADApp::renderCsgBakeConfirm()
{
    if (m_pendingCsgOp == CsgOp::None)
        return;
    const char* title = "Bake BIM Parts?";
    if (m_csgConfirmNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_csgConfirmNeedOpen = false;
    }

    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    {
        // Closed without a choice (BACK): same as Cancel
        LOGI("csg: bake cancelled");
        m_pendingCsgOp = CsgOp::None;
        return;
    }

    keepCurrentWindowOnScreen();
    const ImVec2 btn(
        std::min(dp(240.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f),
        touchTarget());
    ImGui::PushTextWrapPos(btn.x);
    ImGui::Text(
        "This turns %s into plain solids. Their BIM dimensions will no longer be "
        "editable.",
        m_pendingCsgNames.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    CsgOp run = CsgOp::None;
    bool done = false;
    if (ui::accentButton("Continue", btn))
    {
        run = m_pendingCsgOp;
        done = true;
    }
    if (ImGui::Button("Cancel", btn))
        done = true;
    if (done)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (!done)
        return;
    m_pendingCsgOp = CsgOp::None;
    LOGI("csg: bake %s", run == CsgOp::None ? "cancelled" : "confirmed");
    if (run == CsgOp::Subtract)
        applyCsgSubtract();
    else if (run == CsgOp::Union)
        applyUnionOrGroup();
}

}  // namespace app

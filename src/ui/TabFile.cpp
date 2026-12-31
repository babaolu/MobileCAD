// File tab: project name, save, open, export, the Download scanner, Help and Exit

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

void CADApp::renderFileTab()
{
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Name: %s", m_customFileName);
    sameLineOrWrap(buttonWidth("Rename"));
    if (ImGui::Button("Rename"))
        openKeyboardPopup();
    ImGui::TextDisabled("Files are kept in Download.");

    groupTitle("Save");
    ButtonRow save({"Save as .mcad", "Save as .mcadx"});
    if (save.button("Save as .mcad"))
        requestSave(ProjectFormat::Mcad);
    if (save.button("Save as .mcadx"))
        requestSave(ProjectFormat::Mcadx);

    groupTitle("Open");
    const std::string mcad = "Open " + std::string(m_customFileName) + ".mcad";
    const std::string mcadx = "Open " + std::string(m_customFileName) + ".mcadx";
    if (fillButton((mcad + "###open_mcad").c_str()))
        requestLoad(ProjectFormat::Mcad);
    if (fillButton((mcadx + "###open_mcadx").c_str()))
        requestLoad(ProjectFormat::Mcadx);
    if (fillButton("Open file...") && m_openFileCallback)
        m_openFileCallback();
    if (!m_projectStatus.empty())
    {
        statusText(m_projectStatus);
        if (m_showProjectStatus)
            ImGui::SetScrollHereY();
        m_showProjectStatus = false;
    }

    groupTitle("Export");
    ButtonRow exports({"STL", "OBJ", "STEP", "DXF"}, 4);
    if (exports.button("STL"))
        requestExport(ExportFormat::Stl);
    if (exports.button("OBJ"))
        requestExport(ExportFormat::Obj);
    if (exports.button("STEP"))
        requestExport(ExportFormat::Step);
    if (exports.button("DXF"))
        requestExport(ExportFormat::Dxf);
    if (!m_exportStatus.empty())
        statusText(m_exportStatus);

    groupTitle("Projects and meshes in Download");
    renderFileScanner();

    ImGui::Separator();
    if (fillButton("Help"))
        m_showHelpWindow = true;
    theme::pushDangerButton();
    if (fillButton("Exit"))
        setExitStep(ExitStep::Ask);
    theme::popButtonColors();
}

void CADApp::renderFileScanner()
{
    if (fillButton("Scan Download"))
        refreshDiscoveredFiles();
    if (!m_discoveredMeshFiles.empty())
    {
        std::vector<const char*> fileItems;
        std::vector<std::string> fileLabels;
        fileItems.reserve(m_discoveredMeshFiles.size());
        fileLabels.reserve(m_discoveredMeshFiles.size());
        for (const auto& path : m_discoveredMeshFiles)
        {
            fileLabels.push_back(std::filesystem::path(path).filename().string());
        }
        for (const auto& l : fileLabels)
        {
            fileItems.push_back(l.c_str());
        }

        if (m_selectedMeshFileIdx < 0 ||
            m_selectedMeshFileIdx >= static_cast<int>(fileItems.size()))
            m_selectedMeshFileIdx = 0;

        fittedCombo("Files", &m_selectedMeshFileIdx, fileItems.data(),
                    static_cast<int>(fileItems.size()));
        if (fillButton("Load selected file"))
        {
            if (m_selectedMeshFileIdx >= 0 &&
                m_selectedMeshFileIdx < static_cast<int>(m_discoveredMeshFiles.size()))
            {
                const std::string& selPath = m_discoveredMeshFiles[m_selectedMeshFileIdx];
                std::string ext = std::filesystem::path(selPath).extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                if (ext == ".mcad" || ext == ".mcadx")
                {
                    requestLoadFile(selPath);
                }
                else
                {
                    importMeshFile(selPath, std::filesystem::path(selPath).filename().string(),
                                   false);
                }
            }
        }
    }
    if (!m_importStatus.empty())
        statusText(m_importStatus);
}

}  // namespace app

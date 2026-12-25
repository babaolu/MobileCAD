// Parts tab: the part list, selection, and combining parts

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

void CADApp::renderPartsTab()
{
    if (m_objects.empty())
    {
        ImGui::TextDisabled("The scene is empty. Choose a part in Add.");
        return;
    }

    const bool hasActive =
        m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size());
    ButtonRow edit({"Duplicate", "Delete"});
    ImGui::BeginDisabled(!hasActive);
    if (edit.button("Duplicate"))
        duplicateSelectedPart();
    theme::pushDangerButton();
    if (edit.button("Delete"))
        deleteSelectedPart();
    theme::popButtonColors();
    ImGui::EndDisabled();

    ButtonRow select({"Select all", "Clear"});
    if (select.button("Select all"))
    {
        for (auto& o : m_objects)
            o.isSelected = true;
    }
    if (select.button("Clear"))
    {
        for (auto& o : m_objects)
            o.isSelected = false;
    }
    wrapCheckbox("Select several parts by tapping", &m_multiSelectTapMode);
    ImGui::Separator();

    renderPartList();

    ImGui::Separator();
    ButtonRow csg({"Subtract", "Union"});
    if (csg.button("Subtract"))
        requestCsgOp(CsgOp::Subtract);
    if (csg.button("Union"))
        requestCsgOp(CsgOp::Union);
    if (m_csgStatus.empty())
        ImGui::TextDisabled(
            "Subtract removes the Cut parts from the Solid parts. Union joins "
            "the Solid parts.");
    else
        statusText(m_csgStatus);
}

// One row per part: checkbox (selection), name (makes it the part to edit) and Solid/Cut
void CADApp::renderPartList()
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float availW = ImGui::GetContentRegionAvail().x;
    const float roleBtnW = std::max(buttonWidth("Solid"), buttonWidth("Cut"));
    const float checkW = ImGui::GetFrameHeight();  // checkbox is a square frame
    float nameBtnW = availW - (roleBtnW + checkW + st.ItemSpacing.x * 2.0f);
    // Too narrow for all three on one line: the Solid/Cut toggle goes under the name
    const bool roleOnOwnLine = nameBtnW < dp(60.0f);
    if (roleOnOwnLine)
        nameBtnW = availW - (checkW + st.ItemSpacing.x);

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        auto& obj = m_objects[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Checkbox("##sel", &obj.isSelected);
        ImGui::SameLine();

        const bool isActive = static_cast<int>(i) == m_selectedIndex;
        if (isActive)
            theme::pushAccentButton();
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        if (ImGui::Button((obj.name + "###name").c_str(), ImVec2(nameBtnW, 0.0f)))
        {
            m_selectedIndex = static_cast<int>(i);
            obj.isSelected = true;
        }
        ImGui::PopStyleVar();
        if (isActive)
            theme::popButtonColors();

        if (roleOnOwnLine)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + checkW + st.ItemSpacing.x);
        else
            ImGui::SameLine();
        theme::pushButtonColors(theme::kControl, obj.isNegative ? theme::kWarning : theme::kText);
        if (ImGui::Button(obj.isNegative ? "Cut###role" : "Solid###role", ImVec2(roleBtnW, 0.0f)))
        {
            pushUndoState();
            obj.isNegative = !obj.isNegative;
            rebuildObjectGeometry(i);
        }
        theme::popButtonColors();
        ImGui::PopID();
    }
}

void CADApp::duplicateSelectedPart()
{
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
    {
        pushUndoState();
        const auto& src = m_objects[m_selectedIndex];
        SceneObject dup;
        dup.name = src.name + "_copy";
        dup.primitiveType = src.primitiveType;
        dup.params = src.params;
        dup.sketchPoints = src.sketchPoints;
        dup.position = src.position + utils::math::Vec3f(0.8f, 0.0f, 0.8f);
        dup.rotationDeg = src.rotationDeg;
        dup.scale = src.scale;
        dup.isSelected = true;
        dup.isNegative = src.isNegative;
        dup.localManifold = src.localManifold;
        dup.materialPreset = src.materialPreset;
        dup.materialColor = src.materialColor;
        dup.metallic = src.metallic;
        dup.roughness = src.roughness;
        dup.surfaceMaterials = src.surfaceMaterials;
        dup.selectedSurfaceId = src.selectedSurfaceId;
        m_objects.push_back(std::move(dup));
        m_selectedIndex = static_cast<int>(m_objects.size() - 1);
        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
        requestFitIfHidden(m_objects.size() - 1);
    }
}

void CADApp::deleteSelectedPart()
{
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
    {
        pushUndoState();
        m_objects.erase(m_objects.begin() + m_selectedIndex);
        if (m_objects.empty())
        {
            m_selectedIndex = -1;
        }
        else if (m_selectedIndex >= static_cast<int>(m_objects.size()))
        {
            m_selectedIndex = static_cast<int>(m_objects.size()) - 1;
        }
    }
}

}  // namespace app

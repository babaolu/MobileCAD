// Slow modelling steps on the worker thread, and the tools that combine parts: Subtract and Union

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "scene/BimRules.h"
#include "scene/PartBuilder.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{

namespace ops = geometry::ops;

void CADApp::uploadPart(SceneObject& part)
{
    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();
    auto solid = std::make_unique<rendering::MeshBuffer>(device, physDevice, part.cpuVertices,
                                                         part.cpuIndices);
    auto wire = std::make_unique<rendering::MeshBuffer>(device, physDevice, part.wireVertices,
                                                        part.wireIndices);
    for (auto& v : part.wireVertices)
    {
        v.color[0] = 1.0f;
        v.color[1] = 0.78f;
        v.color[2] = 0.10f;
    }
    part.selectedWireframeMesh = std::make_unique<rendering::MeshBuffer>(
        device, physDevice, part.wireVertices, part.wireIndices);
    part.solidMesh = std::move(solid);
    part.wireframeMesh = std::move(wire);
    part.wireVertices = {};
    part.wireIndices = {};
}

void CADApp::startJob(const std::string& name, BackgroundJob::Work work,
                      std::function<void(JobResult&)> apply, std::function<void()> undone)
{
    if (m_job)
        return;
    LOGI("job: %s", name.c_str());
    m_jobName = name;
    m_jobApply = std::move(apply);
    m_jobUndone = std::move(undone);
    m_jobPopupNeedOpen = true;
    m_job = std::make_unique<BackgroundJob>(std::move(work));
}

void CADApp::cancelJob()
{
    if (!m_job)
        return;
    LOGI("job: %s stopped", m_jobName.c_str());
    m_job.reset();  // waits for the thread; the scene was never touched
    m_jobApply = nullptr;
    if (m_jobUndone)
        m_jobUndone();
    m_jobUndone = nullptr;
}

void CADApp::finishJob()
{
    if (!m_job || !m_job->finished())
        return;
    const float ms = m_job->milliseconds();
    JobResult result = m_job->take();
    m_job.reset();
    const auto apply = std::exchange(m_jobApply, nullptr);
    const auto undone = std::exchange(m_jobUndone, nullptr);

    if (result.ok())
    {
        try
        {
            // All buffers first: if one can't be made, the scene is still the old one
            for (SceneObject& part : result.parts)
                uploadPart(part);
        }
        catch (const std::exception& e)
        {
            LOGE("job: %s: %s", m_jobName.c_str(), e.what());
            result.error = "There isn't enough memory for this. Use less detail.";
        }
    }
    LOGI("job: %s %s in %.0f ms", m_jobName.c_str(),
         result.ok()        ? "done"
         : result.cancelled ? "cancelled"
                            : result.error.c_str(),
         ms);
    if (result.ok())
    {
        apply(result);
        return;
    }
    if (undone)
        undone();
    m_csgStatus = result.cancelled ? "Cancelled. Nothing was changed." : result.error;
    m_csgStatusIsError = !result.cancelled;
    showToast(m_csgStatus, m_csgStatusIsError);
}

// Blocks every edit while a job runs, but shows only after 300 ms: most jobs are done by then
void CADApp::renderWorkingPopup()
{
    const char* title = "Working...";
    if (m_job && m_jobPopupNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_jobPopupNeedOpen = false;
    }
    if (!ImGui::IsPopupOpen(title))
        return;

    const bool visible = m_job && m_job->milliseconds() > 300.0f;
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // Not 0: Dear ImGui skips a window with no opacity at all, and then it could never close
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, visible ? 1.0f : 0.001f);
    if (!visible)
        GImGui->DimBgRatio = 0.0f;  // don't darken the screen for a step that is done at once
    if (ImGui::BeginPopupModal(title, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings))
    {
        keepCurrentWindowOnScreen();
        const float w = std::min(
            dp(240.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ImGui::Text("%s: %.0f s", m_jobName.c_str(),
                    m_job ? m_job->milliseconds() / 1000.0f : 0.0f);
        ImGui::PopTextWrapPos();
        const bool stopping = m_job && m_job->cancelRequested();
        ImGui::BeginDisabled(!visible || stopping);
        if (ImGui::Button(stopping ? "Stopping...###cancel" : "Cancel###cancel",
                          ImVec2(w, touchTarget())) &&
            m_job)
            m_job->cancel();
        ImGui::EndDisabled();
        if (!m_job)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// Puts a finished step into the scene as one undo step: result i replaces part places[i], or is
// added after the others when that is -1; the parts in `used` disappear
void CADApp::applyResult(JobResult& result, const std::vector<int>& places,
                         std::vector<size_t> used)
{
    pushUndoState();
    for (auto& o : m_objects)
        o.isSelected = false;
    size_t first = m_objects.size();
    for (size_t i = 0; i < result.parts.size(); ++i)
    {
        SceneObject& part = result.parts[i];
        part.isSelected = true;
        const int place = i < places.size() ? places[i] : -1;
        if (place >= 0 && static_cast<size_t>(place) < m_objects.size())
        {
            m_objects[static_cast<size_t>(place)] = std::move(part);
            first = std::min(first, static_cast<size_t>(place));
        }
        else
        {
            m_objects.push_back(std::move(part));
        }
    }
    std::sort(used.rbegin(), used.rend());
    for (size_t i : used)
    {
        m_objects.erase(m_objects.begin() + static_cast<long>(i));
        if (i < first)
            --first;
    }
    m_selectedIndex =
        m_objects.empty() ? -1 : static_cast<int>(std::min(first, m_objects.size() - 1));
    m_csgStatus = result.note;
    m_csgStatusIsError = false;
    if (!result.note.empty())
        showToast(result.note, false);
    requestFitIfHidden(first);
}

// +ve parts a CSG operation consumes: the selected ones (or the active part); Subtract falls
// back to the first +ve part when nothing is selected
std::vector<size_t> CADApp::csgPositiveParts(CsgOp op) const
{
    std::vector<size_t> parts;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (!m_objects[i].isNegative &&
            (m_objects[i].isSelected || static_cast<int>(i) == m_selectedIndex))
        {
            parts.push_back(i);
        }
    }
    if (parts.empty() && op == CsgOp::Subtract)
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (!m_objects[i].isNegative)
            {
                parts.push_back(i);
                break;
            }
        }
    }
    return parts;
}

void CADApp::askBeforeBaking(const std::vector<size_t>& parts, std::function<void()> go)
{
    std::string names;
    for (size_t i : parts)
        if (isEditableBim(m_objects[i]))
            names += (names.empty() ? "" : ", ") + m_objects[i].name;
    if (names.empty())
    {
        go();
        return;
    }
    LOGI("bake: ask about %s", names.c_str());
    m_bakeGo = std::move(go);
    m_bakeNames = names;
    m_bakeConfirmNeedOpen = true;
}

void CADApp::requestCsgOp(CsgOp op)
{
    const auto refuse = [this](const char* why)
    {
        m_csgStatus = why;
        m_csgStatusIsError = true;
    };
    const std::vector<size_t> parts = csgPositiveParts(op);
    if (op == CsgOp::Union)
    {
        if (parts.size() < 2)
            refuse("Union needs at least 2 selected Solid parts.");
        else
            askBeforeBaking(parts, [this] { applyUnion(); });
        return;
    }
    if (parts.empty())
        refuse("Subtract: no Solid part selected.");
    else if (csgCutters().empty())
        refuse("Subtract: no Cut part in the scene.");
    else
        askBeforeBaking(parts, [this] { applyCsgSubtract(); });
}

// The selected Cut parts, or all of them when none is selected
std::vector<size_t> CADApp::csgCutters() const
{
    std::vector<size_t> selected;
    std::vector<size_t> all;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (!m_objects[i].isNegative)
            continue;
        all.push_back(i);
        if (m_objects[i].isSelected)
            selected.push_back(i);
    }
    return selected.empty() ? all : selected;
}

std::shared_ptr<const std::vector<SceneObject>> CADApp::copyParts(
    const std::vector<size_t>& indices) const
{
    auto copies = std::make_shared<std::vector<SceneObject>>();
    for (size_t i : indices)
    {
        copies->emplace_back(static_cast<const PartData&>(m_objects[i]));
        copies->back().localManifold = m_objects[i].localManifold;
    }
    return copies;
}

bool worldSolids(const std::vector<SceneObject>& parts, std::vector<SolidWithMaterials>& out,
                 JobResult& result)
{
    for (const SceneObject& part : parts)
    {
        out.push_back(worldSolid(part));
        if (out.back().solid.IsEmpty())
        {
            result.error = notClosedMessage(part.name);
            return false;
        }
    }
    return true;
}

void CADApp::applyCsgSubtract()
{
    const std::vector<size_t> solids = csgPositiveParts(CsgOp::Subtract);
    const std::vector<size_t> cutters = csgCutters();
    if (solids.empty() || cutters.empty())
        return;
    const auto parts = copyParts(solids);
    const auto tools = copyParts(cutters);
    startJob(
        "Subtract",
        [parts, tools](const ops::Context& ctx)
        {
            JobResult out;
            std::vector<SolidWithMaterials> from;
            std::vector<SolidWithMaterials> cut;
            if (!worldSolids(*parts, from, out) || !worldSolids(*tools, cut, out))
                return out;
            std::vector<ops::Solid> cutSolids;
            for (const auto& c : cut)
                cutSolids.push_back(c.solid);
            const ops::Result cutter = ops::unite(cutSolids, ctx);
            for (size_t i = 0; i < parts->size() && cutter.ok(); ++i)
            {
                const ops::Result r = ops::subtract(from[i].solid, cutter.solid, ctx);
                if (!r.ok())
                {
                    out.error = (*parts)[i].name + ": " + r.error;
                    out.cancelled = r.cancelled;
                    return out;
                }
                out.parts.push_back(combinedPart((*parts)[i], r.solid, {&from[i]}));
            }
            out.error = cutter.error;
            out.note = "Subtracted " + std::to_string(tools->size()) +
                       (tools->size() == 1 ? " Cut part from " : " Cut parts from ") +
                       std::to_string(parts->size()) +
                       (parts->size() == 1 ? " Solid part." : " Solid parts.");
            return out;
        },
        [this, solids, cutters](JobResult& r)
        { applyResult(r, std::vector<int>(solids.begin(), solids.end()), cutters); });
}

void CADApp::applyUnion()
{
    const std::vector<size_t> solids = csgPositiveParts(CsgOp::Union);
    if (solids.size() < 2)
        return;
    const auto parts = copyParts(solids);
    const std::string number = std::to_string(m_objects.size() + 1);
    startJob(
        "Union",
        [parts, number](const ops::Context& ctx)
        {
            JobResult out;
            std::vector<SolidWithMaterials> from;
            if (!worldSolids(*parts, from, out))
                return out;
            std::vector<ops::Solid> all;
            std::vector<const SolidWithMaterials*> sources;
            size_t pieces = 0;
            for (const auto& f : from)
            {
                all.push_back(f.solid);
                sources.push_back(&f);
                pieces += f.solid.Decompose().size();
            }
            const ops::Result r = ops::unite(all, ctx);
            out.error = r.error;
            out.cancelled = r.cancelled;
            if (!r.ok())
                return out;
            const bool joined = r.solid.Decompose().size() < pieces;
            PartData like = static_cast<const PartData&>(parts->front());
            like.name = (joined ? "Union_Part_" : "Group_Part_") + number;
            like.params.bimLayer = PrimitiveParams().bimLayer;
            out.parts.push_back(combinedPart(like, r.solid, sources));
            out.note = joined ? "Joined " + std::to_string(all.size()) + " parts into one."
                              : "The parts don't touch, so " + std::to_string(all.size()) +
                                    " parts are now one group.";
            return out;
        },
        [this, solids](JobResult& r) { applyResult(r, {}, solids); });
}

}  // namespace app

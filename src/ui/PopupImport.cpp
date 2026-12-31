// Opening STL and OBJ files: read on the worker, ask for the unit and place, then import

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "geometry/Primitives.h"
#include "imgui.h"
#include "io/MeshImporter.h"
#include "io/SceneLimits.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

namespace ops = geometry::ops;
using utils::math::Vec3f;

static constexpr float kFitSize = 3.0f;  // m

static float unitScale(ImportUnit unit, float largest)
{
    switch (unit)
    {
    case ImportUnit::Millimetre:
        return 0.001f;
    case ImportUnit::Centimetre:
        return 0.01f;
    case ImportUnit::Metre:
        return 1.0f;
    case ImportUnit::Inch:
        return 0.0254f;
    case ImportUnit::Fit:
        break;
    }
    return kFitSize / largest;
}

// 1.25 m, 48.0 mm
static std::string lengthText(float metres)
{
    char buf[32];
    if (metres < 1.0f)
        snprintf(buf, sizeof(buf), "%.1f mm", static_cast<double>(metres * 1000.0f));
    else
        snprintf(buf, sizeof(buf), "%.2f m", static_cast<double>(metres));
    return buf;
}

void CADApp::setImportStatus(const std::string& text, bool error, bool picked)
{
    m_importStatus = text;
    if (picked)
        m_projectStatus = text;  // shown next to the button
    showToast(text, error);
    LOGI("import: %s", text.c_str());
}

void CADApp::importMeshFile(const std::string& path, const std::string& displayName, bool picked)
{
    auto file = std::make_shared<MeshImport>();
    file->picked = picked;
    file->name = std::filesystem::path(displayName).stem().string();
    if (file->name.empty())
        file->name = "Imported_" + std::to_string(m_objects.size() + 1);
    startJob(
        "Reading " + displayName,
        [file, path, picked](const ops::Context&)
        {
            JobResult out;
            bool ok = false;
            try
            {
                ok = io::MeshImporter::importMesh(path, file->vertices, file->indices);
            }
            catch (const std::logic_error&)  // a face index that isn't a number
            {
            }
            if (picked)
                std::remove(path.c_str());  // the app's own copy
            const auto finite = [](const Vertex& v)
            {
                return std::isfinite(v.position[0]) && std::isfinite(v.position[1]) &&
                       std::isfinite(v.position[2]);
            };
            if (!ok || file->indices.size() < 3 ||
                !std::all_of(file->vertices.begin(), file->vertices.end(), finite))
            {
                out.error = "Import failed: there is no usable mesh in " + file->name + ".";
                return out;
            }
            Vec3f lo(1e30f, 1e30f, 1e30f);
            Vec3f hi = lo * -1.0f;
            for (const Vertex& v : file->vertices)
            {
                lo = {std::min(lo.x, v.position[0]), std::min(lo.y, v.position[1]),
                      std::min(lo.z, v.position[2])};
                hi = {std::max(hi.x, v.position[0]), std::max(hi.y, v.position[1]),
                      std::max(hi.z, v.position[2])};
            }
            file->lo = lo;
            file->hi = hi;
            const Vec3f size = hi - lo;
            if (!(std::max({size.x, size.y, size.z}) > 0.0f))
                out.error = "Import failed: every point of " + file->name + " is the same.";
            return out;
        },
        [this, file](JobResult&)
        {
            m_pendingImport = file;
            m_importNeedOpen = true;
        });
}

void CADApp::renderImportDialog()
{
    if (!m_pendingImport || m_job)
        return;
    const char* title = "Import mesh";
    if (m_importNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_importNeedOpen = false;
    }
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoSavedSettings))
    {
        setImportStatus("Import cancelled.", false, m_pendingImport->picked);  // BACK
        m_pendingImport.reset();
        return;
    }
    keepCurrentWindowOnScreen();

    static constexpr const char* kUnits[] = {"Millimetres (mm)", "Centimetres (cm)", "Metres (m)",
                                             "Inches", "Fit to 3 m"};
    const float width =
        std::min(dp(300.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f);
    const MeshImport& file = *m_pendingImport;
    const Vec3f size = file.hi - file.lo;
    const float largest = std::max({size.x, size.y, size.z});

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::Text("%s: %zu triangles", file.name.c_str(), file.indices.size() / 3);
    ImGui::TextUnformatted("The file's unit");
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##unit", kUnits[static_cast<int>(m_importUnit)]))
    {
        for (int i = 0; i < IM_ARRAYSIZE(kUnits); ++i)
            if (ImGui::Selectable(kUnits[i], i == static_cast<int>(m_importUnit), 0,
                                  ImVec2(0.0f, touchTarget())))
                m_importUnit = static_cast<ImportUnit>(i);
        ImGui::EndCombo();
    }
    else
    {
        nameLastCombo("##unit");
    }
    ImGui::Checkbox("Centre it", &m_importCentre);
    ImGui::TextDisabled("Off keeps the file's own position, so that several files line up.");

    const float scale = unitScale(m_importUnit, largest);
    const Vec3f real = size * scale;
    ImGui::TextUnformatted("Size in the scene (X, Y, Z)");
    ImGui::TextColored(theme::kAccentText, "%s x %s x %s", lengthText(real.x).c_str(),
                       lengthText(real.y).c_str(), lengthText(real.z).c_str());

    constexpr float kLimit = static_cast<float>(ops::kSceneLimit);
    const Vec3f lo = file.lo * scale;
    const Vec3f hi = file.hi * scale;
    const float reach = m_importCentre ? std::max({real.x * 0.5f, real.y, real.z * 0.5f})
                                       : std::max({std::abs(lo.x), std::abs(lo.y), std::abs(lo.z),
                                                   std::abs(hi.x), std::abs(hi.y), std::abs(hi.z)});
    const bool fits = reach <= kLimit * 1.0001f;
    if (!fits)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kErrorText);
        if (largest * scale > kLimit * 2.0f)
            ImGui::Text(
                "This is too large: the scene is 100 m wide. Choose a smaller unit, or fit "
                "it.");
        else
            ImGui::Text("This would leave the scene, which ends 50 m from its centre.%s",
                        m_importCentre ? "" : " Turn on Centre it, or fit it.");
        ImGui::PopStyleColor();
        if (ImGui::Button("Fit to 3 m", ImVec2(width, touchTarget())))
        {
            m_importUnit = ImportUnit::Fit;
            m_importCentre = true;
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    ImGui::BeginDisabled(!fits);
    const bool import = accentButton("Import", ImVec2(width, touchTarget()));
    ImGui::EndDisabled();
    const bool cancel = ImGui::Button("Cancel", ImVec2(width, touchTarget()));
    if (import || cancel)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (cancel)
    {
        setImportStatus("Import cancelled.", false, m_pendingImport->picked);
        m_pendingImport.reset();
    }
    else if (import)
    {
        saveUiPrefs();  // remembers the unit
        startImport(scale);
    }
}

void CADApp::startImport(float scale)
{
    const auto file = std::exchange(m_pendingImport, nullptr);
    const Vec3f from = m_importCentre ? Vec3f((file->lo.x + file->hi.x) * 0.5f, file->lo.y,
                                              (file->lo.z + file->hi.z) * 0.5f)
                                      : Vec3f(0.0f, 0.0f, 0.0f);
    const std::string name = freeName(file->name, {});
    startJob(
        "Importing " + file->name,
        [file, from, scale, name](const ops::Context&)
        {
            JobResult out;
            for (Vertex& v : file->vertices)
            {
                v.position[0] = (v.position[0] - from.x) * scale;
                v.position[1] = (v.position[1] - from.y) * scale;
                v.position[2] = (v.position[2] - from.z) * scale;
            }
            SceneObject part;
            part.name = name;
            part.primitiveType = PrimitiveType::Box;
            part.params.csgMode = -1;  // its mesh is its shape
            part.materialPreset = 0;
            part.materialColor = {0.75f, 0.78f, 0.82f};
            part.metallic = 0.35f;
            part.roughness = 0.40f;
            const auto mesh =
                ops::drawMesh(file->vertices[0].position, sizeof(Vertex) / sizeof(float),
                              file->vertices.size(), file->indices);
            part.cpuVertices =
                geometry::Primitives::verticesOf(mesh, geometry::Primitives::kDefaultMeshColor);
            part.cpuIndices = mesh.indices;
            const BuildOutcome built = buildPart(part);
            out.error = built.error;
            if (built.ok() && !io::SceneLimits::canSave(part))
                out.error = file->name + " has too many triangles to be saved in a project.";
            if (!out.ok())
                return out;
            part.localManifold = part.getWorldManifold();  // still at the centre
            out.note = "Imported " + name + " (" + std::to_string(part.cpuIndices.size() / 3) +
                       " triangles).";
            if (part.localManifold.IsEmpty())
                out.note += " Its surface isn't closed, so Subtract and Tools can't use it.";
            out.parts.push_back(std::move(part));
            return out;
        },
        [this, picked = file->picked](JobResult& r)
        {
            applyResult(r, {}, {});
            m_csgStatus.clear();
            setImportStatus(r.note, false, picked);
        });
}

}  // namespace app

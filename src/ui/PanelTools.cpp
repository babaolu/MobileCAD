// Edit > Tools: Pattern | Mirror | Hollow | Slice for the active part, with a light preview

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "scene/BimRules.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

namespace ops = geometry::ops;
using utils::math::Mat4f;
using utils::math::Vec3f;

static constexpr const char* kAxes[] = {"X", "Y", "Z"};
static constexpr float kDegToRad = 3.14159265358979f / 180.0f;

static float axisOf(const Vec3f& v, int axis)
{
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

static ops::vec3 toVec3(const Vec3f& v)
{
    return {v.x, v.y, v.z};
}

static ops::Pattern toPattern(const ToolSettings& t)
{
    ops::Pattern p;
    p.kind = t.patternKind;
    p.count = t.count;
    p.spacing = toVec3(t.spacing);
    p.count2 = t.count2;
    p.spacing2 = toVec3(t.spacing2);
    p.circleCount = t.circleCount;
    p.angle = t.circleAngle;
    p.axis = t.circleAxis;
    p.centre = toVec3(t.circleCentre);
    return p;
}

static ops::Cut toCut(const ToolSettings& t)
{
    ops::Cut c;
    c.axis = t.sliceAxis;
    c.position = t.slicePosition;
    c.tilt1 = t.sliceTilt1;
    c.tilt2 = t.sliceTilt2;
    return c;
}

static Mat4f rotationAbout(int axis, float degrees)
{
    const float a = degrees * kDegToRad;
    return axis == 0 ? Mat4f::rotationX(a) : axis == 1 ? Mat4f::rotationY(a) : Mat4f::rotationZ(a);
}

static Mat4f copyMatrix(const ops::Copy& c)
{
    const Vec3f centre(static_cast<float>(c.centre.x), static_cast<float>(c.centre.y),
                       static_cast<float>(c.centre.z));
    const Vec3f move(static_cast<float>(c.move.x), static_cast<float>(c.move.y),
                     static_cast<float>(c.move.z));
    return Mat4f::translation(centre + move) * rotationAbout(c.axis, static_cast<float>(c.turn)) *
           Mat4f::translation(centre * -1.0f);
}

// Moves a part, keeping its size: `m` is a turn and a move, applied after the part's own
static void applyMatrix(PartData& part, const Mat4f& m)
{
    const Mat4f r = m * Mat4f::rotationX(part.rotationDeg.x * kDegToRad) *
                    Mat4f::rotationY(part.rotationDeg.y * kDegToRad) *
                    Mat4f::rotationZ(part.rotationDeg.z * kDegToRad);
    part.position = m * part.position;
    // R = Rx * Ry * Rz, as in PartData's model matrix
    const float sy = std::clamp(r(0, 2), -1.0f, 1.0f);
    float x = 0.0f;
    float z = 0.0f;
    if (std::abs(sy) < 0.99999f)
    {
        x = std::atan2(-r(1, 2), r(2, 2));
        z = std::atan2(-r(0, 1), r(0, 0));
    }
    else
    {
        x = std::atan2(r(2, 1), r(1, 1));
    }
    part.rotationDeg = {x / kDegToRad, std::asin(sy) / kDegToRad, z / kDegToRad};
}

static std::array<float, 16> matrixValues(const Mat4f& m)
{
    std::array<float, 16> v;
    for (size_t i = 0; i < 16; ++i)
        v[i] = m(i / 4, i % 4);
    return v;
}

std::pair<Vec3f, Vec3f> CADApp::worldBounds(const SceneObject& part)
{
    Vec3f lo(1e30f, 1e30f, 1e30f);
    Vec3f hi(-1e30f, -1e30f, -1e30f);
    const Mat4f model = part.getModelMatrix();
    for (const auto& v : part.cpuVertices)
    {
        const Vec3f p = model * Vec3f(v.position[0], v.position[1], v.position[2]);
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    if (part.cpuVertices.empty())
        lo = hi = part.position;
    return {lo, hi};
}

void CADApp::renderToolsPage(size_t index)
{
    static constexpr const char* kTools[] = {"Pattern", "Mirror", "Hollow", "Slice"};
    ToolSettings& t = m_tools;
    const SceneObject& part = m_objects[index];
    // Going through every vertex takes milliseconds for heavy parts, so only after a change
    const auto place = matrixValues(part.getModelMatrix());
    if (m_toolsMesh != part.solidMesh.get() || m_toolsPlace != place)
    {
        m_toolsMesh = part.solidMesh.get();
        m_toolsPlace = place;
        m_toolsBounds = worldBounds(part);
    }
    const auto [lo, hi] = m_toolsBounds;

    // The planes start at the part each time another one is chosen
    if (m_toolsPart != m_objects[index].name)
    {
        m_toolsPart = m_objects[index].name;
        t.mirrorPosition = axisOf(hi, t.mirrorAxis);
        t.slicePosition = (axisOf(lo, t.sliceAxis) + axisOf(hi, t.sliceAxis)) * 0.5f;
    }

    segmentedTabs(kTools, IM_ARRAYSIZE(kTools), &t.tool, touchTarget(), 0.0f);
    switch (t.tool)
    {
    case 0:
        renderPatternTool(index);
        break;
    case 1:
        renderMirrorTool(index, lo, hi);
        break;
    case 2:
        renderHollowTool(index);
        break;
    default:
        renderSliceTool(index, lo, hi);
        break;
    }
    if (!m_csgStatus.empty())
        statusText(m_csgStatus, m_csgStatusIsError);
}

// Places the plane at the part's low side, middle or high side
void CADApp::planeButtons(float* position, float lo, float hi)
{
    ButtonRow row({"Low side", "Middle", "High side"}, 3);
    if (row.button("Low side"))
        *position = lo;
    if (row.button("Middle"))
        *position = (lo + hi) * 0.5f;
    if (row.button("High side"))
        *position = hi;
}

void CADApp::renderPatternTool(size_t index)
{
    static constexpr const char* kKinds[] = {"Line", "Grid (two lines)", "Circle"};
    static constexpr const char* kResults[] = {"One part", "Separate parts"};
    ToolSettings& t = m_tools;
    const auto vec = [](Vec3f* v) { return Vec3Target([v] { return v; }); };

    fittedCombo("Arrange in a", &t.patternKind, kKinds, IM_ARRAYSIZE(kKinds));
    if (t.patternKind == ops::Pattern::Circle)
    {
        drawIntControl("Count (with the original)", &t.circleCount, 1, 2, 1000);
        drawNumericControl("Total angle", &t.circleAngle, 5.0f, -360.0f, 360.0f, "%.1f deg");
        fittedCombo("Around axis", &t.circleAxis, kAxes, IM_ARRAYSIZE(kAxes));
        drawVec3Control("Centre", vec(&t.circleCentre), kSizeStep, -kMaxSize, kMaxSize, 0.0f,
                        nullptr, true);
        ImGui::TextDisabled("Reset puts the centre at the scene's centre.");
    }
    else
    {
        const bool grid = t.patternKind == ops::Pattern::Grid;
        drawIntControl(grid ? "First count" : "Count (with the original)", &t.count, 1,
                       grid ? 1 : 2, 1000);
        drawVec3Control(grid ? "First spacing" : "Spacing", vec(&t.spacing), kSizeStep, -kMaxSize,
                        kMaxSize, 0.0f, nullptr, true);
        if (grid)
        {
            drawIntControl("Second count", &t.count2, 1, 1, 1000);
            drawVec3Control("Second spacing", vec(&t.spacing2), kSizeStep, -kMaxSize, kMaxSize,
                            0.0f, nullptr, true);
        }
    }
    fittedCombo("Result", &t.patternResult, kResults, IM_ARRAYSIZE(kResults));

    const size_t total = t.patternKind == ops::Pattern::Circle ? static_cast<size_t>(t.circleCount)
                         : t.patternKind == ops::Pattern::Grid
                             ? static_cast<size_t>(t.count) * static_cast<size_t>(t.count2)
                             : static_cast<size_t>(t.count);
    ImGui::Text("%zu copies in all", total);
    const bool separate = t.patternResult == 1;
    const bool tooMany = separate && total > kMaxSeparateCopies;
    if (tooMany)
        statusText("At most 200 separate parts. Choose One part, or a lower count.", true);
    ImGui::BeginDisabled(tooMany || total < 2);
    if (accentButton("Apply pattern", ImVec2(-1.0f, touchTarget())))
        applyPattern(index);
    ImGui::EndDisabled();
}

void CADApp::renderMirrorTool(size_t index, const Vec3f& lo, const Vec3f& hi)
{
    ToolSettings& t = m_tools;
    if (fittedCombo("Mirror across", &t.mirrorAxis, kAxes, IM_ARRAYSIZE(kAxes)))
        t.mirrorPosition = axisOf(hi, t.mirrorAxis);
    drawNumericControl("Mirror position", &t.mirrorPosition, kSizeStep, -kMaxSize, kMaxSize,
                       kSizeFormat);
    planeButtons(&t.mirrorPosition, axisOf(lo, t.mirrorAxis), axisOf(hi, t.mirrorAxis));
    wrapCheckbox("Keep the original", &t.mirrorKeep);
    ImGui::BeginDisabled(!t.mirrorKeep);
    wrapCheckbox("Join both halves into one part", &t.mirrorJoin);
    ImGui::EndDisabled();
    if (accentButton("Apply mirror", ImVec2(-1.0f, touchTarget())))
        applyMirror(index);
}

void CADApp::renderHollowTool(size_t index)
{
    static constexpr const char* kOpen[] = {"None (closed)", "Top", "Bottom", "Top and bottom"};
    ToolSettings& t = m_tools;
    drawNumericControl("Wall thickness", &t.wall, 0.01f, 0.001f, 10.0f, kSizeFormat);
    fittedCombo("Open side", &t.openSide, kOpen, IM_ARRAYSIZE(kOpen));
    const size_t triangles = m_objects[index].cpuIndices.size() / 3;
    const bool heavy = triangles > ops::hollowLimit();
    if (heavy)
        statusText("This part has " + std::to_string(triangles) +
                       " triangles. Hollow works up to " + std::to_string(ops::hollowLimit()) +
                       ", so use it before adding small details.",
                   true);
    ImGui::BeginDisabled(heavy);
    if (accentButton("Apply hollow", ImVec2(-1.0f, touchTarget())))
        applyHollow(index);
    ImGui::EndDisabled();
}

void CADApp::renderSliceTool(size_t index, const Vec3f& lo, const Vec3f& hi)
{
    static constexpr const char* kKeep[3][3] = {
        {"Right side (+X)", "Left side (-X)", "Both, as two parts"},
        {"Upper side (+Y)", "Lower side (-Y)", "Both, as two parts"},
        {"Front side (+Z)", "Back side (-Z)", "Both, as two parts"}};
    static constexpr const char* kTilt[3][2] = {{"Tilt around Y", "Tilt around Z"},
                                                {"Tilt around X", "Tilt around Z"},
                                                {"Tilt around X", "Tilt around Y"}};
    ToolSettings& t = m_tools;
    if (fittedCombo("Cut across", &t.sliceAxis, kAxes, IM_ARRAYSIZE(kAxes)))
        t.slicePosition = (axisOf(lo, t.sliceAxis) + axisOf(hi, t.sliceAxis)) * 0.5f;
    drawNumericControl("Cut position", &t.slicePosition, kSizeStep, -kMaxSize, kMaxSize,
                       kSizeFormat);
    planeButtons(&t.slicePosition, axisOf(lo, t.sliceAxis), axisOf(hi, t.sliceAxis));
    drawNumericControl(kTilt[t.sliceAxis][0], &t.sliceTilt1, 5.0f, -85.0f, 85.0f, "%.1f deg");
    drawNumericControl(kTilt[t.sliceAxis][1], &t.sliceTilt2, 5.0f, -85.0f, 85.0f, "%.1f deg");
    fittedCombo("Keep", &t.sliceKeep, kKeep[t.sliceAxis], 3);
    if (accentButton("Apply slice", ImVec2(-1.0f, touchTarget())))
        applySlice(index);
}

std::string CADApp::freeName(const std::string& wanted, const std::vector<std::string>& more) const
{
    const auto taken = [&](const std::string& n)
    {
        return std::any_of(m_objects.begin(), m_objects.end(),
                           [&](const SceneObject& o) { return o.name == n; }) ||
               std::find(more.begin(), more.end(), n) != more.end();
    };
    std::string name = wanted;
    for (int i = 2; taken(name); ++i)
        name = wanted + "_" + std::to_string(i);
    return name;
}

// Runs a tool on the part's solid in the scene. `make` turns it into finished parts.
void CADApp::runTool(const char* name, size_t index, bool replace, ToolStep make)
{
    const auto go = [this, name, index, replace, make = std::move(make)]
    {
        if (index >= m_objects.size())
            return;
        const auto input = copyParts({index});
        startJob(
            name,
            [input, make](const ops::Context& ctx)
            {
                JobResult out;
                std::vector<SolidWithMaterials> from;
                if (!worldSolids(*input, from, out))
                    return out;
                make(input->front(), from.front(), ctx, out);
                for (const SceneObject& part : out.parts)
                    if (out.ok() && !insideScene(part))
                        out.error = kOutsideScene;
                return out;
            },
            [this, index, replace](JobResult& r)
            {
                std::vector<int> places;
                if (replace)
                    places.push_back(static_cast<int>(index));
                applyResult(r, places, {});
                m_toolsPart.clear();
            });
    };
    if (replace)
        askBeforeBaking({index}, go);
    else
        go();
}

// Adds a finished solid to the tool's result, or the reason why there is none
static bool addPart(JobResult& out, const PartData& like, const ops::Result& r,
                    const SolidWithMaterials& from)
{
    out.error = r.error;
    out.cancelled = r.cancelled;
    if (r.ok())
        out.parts.push_back(combinedPart(like, r.solid, {&from}));
    return r.ok();
}

void CADApp::applyPattern(size_t index)
{
    const ops::Pattern p = toPattern(m_tools);
    if (m_tools.patternResult == 0)
    {
        runTool("Pattern", index, true,
                [p](const SceneObject& part, const SolidWithMaterials& from,
                    const ops::Context& ctx, JobResult& out)
                {
                    if (addPart(out, part, ops::pattern(from.solid, p, ctx), from))
                        out.note = "Made one part from " +
                                   std::to_string(ops::patternCopies(p).size()) + " copies.";
                });
        return;
    }

    // Separate parts stay what they are, editable sizes included; only their places differ
    const std::vector<ops::Copy> copies = ops::patternCopies(p);
    if (copies.size() > kMaxSeparateCopies)
        return;
    std::vector<std::string> names;
    for (size_t i = 1; i < copies.size(); ++i)
        names.push_back(freeName(m_objects[index].name + "_copy", names));
    const auto input = copyParts({index});
    startJob(
        "Pattern",
        [input, copies, names](const ops::Context& ctx)
        {
            JobResult out;
            const SceneObject& part = input->front();
            for (size_t i = 1; i < copies.size(); ++i)
            {
                if (ctx.Cancelled())
                    return out;
                SceneObject& copy = out.parts.emplace_back(static_cast<const PartData&>(part));
                copy.localManifold = part.localManifold;
                copy.builtParams = copy.params;
                copy.name = names[i - 1];
                applyMatrix(copy, copyMatrix(copies[i]));
                buildWireframe(copy);
                if (!insideScene(copy))
                {
                    out.error = kOutsideScene;
                    return out;
                }
            }
            out.note = "Added " + std::to_string(out.parts.size()) + " parts.";
            return out;
        },
        [this](JobResult& r) { applyResult(r, {}, {}); });
}

void CADApp::applyMirror(size_t index)
{
    const ToolSettings t = m_tools;
    const bool join = t.mirrorKeep && t.mirrorJoin;
    const bool replace = join || !t.mirrorKeep;
    const std::string name =
        replace ? m_objects[index].name : freeName(m_objects[index].name + "_mirror", {});
    runTool(
        "Mirror", index, replace,
        [t, join, name](const SceneObject& part, const SolidWithMaterials& from,
                        const ops::Context& ctx, JobResult& out)
        {
            PartData like = part;
            like.name = name;
            if (addPart(out, like,
                        ops::mirror(from.solid, t.mirrorAxis, t.mirrorPosition, join, ctx), from))
                out.note = join           ? "Joined the part and its mirror image."
                           : t.mirrorKeep ? "Added the mirror image as a new part."
                                          : "Mirrored the part.";
        });
}

void CADApp::applyHollow(size_t index)
{
    const ToolSettings t = m_tools;
    runTool("Hollow", index, true,
            [t](const SceneObject& part, const SolidWithMaterials& from, const ops::Context& ctx,
                JobResult& out)
            {
                if (addPart(out, part,
                            ops::hollow(from.solid, t.wall, static_cast<ops::OpenSide>(t.openSide),
                                        ctx),
                            from))
                    out.note = "Hollowed the part.";
            });
}

void CADApp::applySlice(size_t index)
{
    const ops::Cut cut = toCut(m_tools);
    const int keep = m_tools.sliceKeep;
    const std::string second = freeName(m_objects[index].name + "_cut", {});
    runTool("Slice", index, true,
            [cut, keep, second](const SceneObject& part, const SolidWithMaterials& from,
                                const ops::Context& ctx, JobResult& out)
            {
                const ops::SliceResult r = ops::slice(from.solid, cut, ctx);
                // Both sides must exist, or the plane missed the part
                const ops::Result& other = r.above.ok() ? r.below : r.above;
                if (!other.ok())
                {
                    out.error = other.error;
                    out.cancelled = other.cancelled;
                    return;
                }
                if (keep != 1 && !addPart(out, part, r.above, from))
                    return;
                PartData like = part;
                if (keep == 2)
                    like.name = second;
                if (keep != 0 && !addPart(out, like, r.below, from))
                    return;
                out.note = keep == 2 ? "Cut the part in two." : "Cut the part.";
            });
}

// --- Preview -------------------------------------------------------------------------------------

bool CADApp::toolPreviewVisible() const
{
    return m_sheet == SheetState::Half && m_tab == UiTab::Edit && m_editPage == EditPage::Tools &&
           m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()) && !m_job;
}

// What the preview shows: the part's own mesh at other places, or a small mesh made for it
CADApp::ToolPreview CADApp::toolPreview()
{
    ToolPreview out;
    if (!toolPreviewVisible())
        return out;
    const SceneObject& part = m_objects[static_cast<size_t>(m_selectedIndex)];
    const ToolSettings& t = m_tools;
    const Mat4f model = part.getModelMatrix();
    if (t.tool == 0)
    {
        const auto copies = ops::patternCopies(toPattern(t));
        // Heavy parts show fewer copies, so that the view still turns smoothly
        const size_t triangles = std::max<size_t>(part.cpuIndices.size() / 3, 1);
        const size_t most = std::clamp<size_t>(1'500'000 / triangles, 1, 400);
        for (size_t i = 1; i < copies.size() && i <= most; ++i)
            out.places.push_back(copyMatrix(copies[i]) * model);
        out.mesh = part.solidMesh.get();
        return out;
    }
    if (t.tool == 1)
    {
        const Vec3f flip(t.mirrorAxis == 0 ? -1.0f : 1.0f, t.mirrorAxis == 1 ? -1.0f : 1.0f,
                         t.mirrorAxis == 2 ? -1.0f : 1.0f);
        const Vec3f normal(t.mirrorAxis == 0 ? 1.0f : 0.0f, t.mirrorAxis == 1 ? 1.0f : 0.0f,
                           t.mirrorAxis == 2 ? 1.0f : 0.0f);
        out.places.push_back(Mat4f::translation(normal * (2.0f * t.mirrorPosition)) *
                             Mat4f::scaling(flip) * model);
        out.mesh = part.solidMesh.get();
        return out;
    }

    const std::array<float, 7> key = {static_cast<float>(t.tool),
                                      t.wall,
                                      static_cast<float>(t.openSide),
                                      static_cast<float>(t.sliceAxis),
                                      t.slicePosition,
                                      t.sliceTilt1,
                                      t.sliceTilt2};
    if (!m_previewMesh || m_previewKey != key || m_previewOf != part.solidMesh.get() ||
        m_previewPlace != matrixValues(model))
    {
        m_previewKey = key;
        m_previewOf = part.solidMesh.get();
        m_previewPlace = matrixValues(model);
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
        if (t.tool == 2)
            hollowPreview(part, vertices, indices);
        else
            slicePreview(part, vertices, indices);
        m_previewMesh.reset();
        if (!indices.empty())
            m_previewMesh = std::make_unique<rendering::MeshBuffer>(
                m_vkContext->getDevice(), m_vkContext->getPhysicalDevice(), vertices, indices);
    }
    out.mesh = m_previewMesh.get();
    if (out.mesh)
        out.places.push_back(Mat4f::identity());
    out.seeThrough = t.tool == 2;
    return out;
}

// The part's surface moved inwards by the wall: a quick picture of the space inside
void CADApp::hollowPreview(const SceneObject& part, std::vector<Vertex>& vertices,
                           std::vector<uint32_t>& indices) const
{
    const auto [lo, hi] = worldBounds(part);
    const Mat4f model = part.getModelMatrix();
    const Mat4f normals = model.inverted().transposed();
    const float wall = m_tools.wall;
    const Vec3f size = hi - lo;
    if (part.cpuIndices.size() / 3 > ops::hollowLimit() ||
        wall * 2.0f >= std::min({size.x, size.y, size.z}))
        return;

    // Corners have one vertex per face: move each by all of its faces' normals together
    const auto key = [](const Vertex& v)
    { return std::array<float, 3>{v.position[0], v.position[1], v.position[2]}; };
    std::map<std::array<float, 3>, std::vector<Vec3f>> faces;
    for (const Vertex& v : part.cpuVertices)
    {
        const Vec3f n =
            normals.transformDirection({v.normal[0], v.normal[1], v.normal[2]}).normalized();
        auto& list = faces[key(v)];
        if (std::none_of(list.begin(), list.end(),
                         [&](const Vec3f& o) { return o.dot(n) > 0.99f; }))
            list.push_back(n);
    }
    vertices = part.cpuVertices;
    indices = part.cpuIndices;
    for (Vertex& v : vertices)
    {
        const Vec3f at = model * Vec3f(v.position[0], v.position[1], v.position[2]);
        Vec3f in(0.0f, 0.0f, 0.0f);
        for (const Vec3f& n : faces[key(v)])
        {
            const float missing = wall + in.dot(n);  // how far this face still has to move
            if (missing > 0.0f)
                in = in - n * missing;
        }
        Vec3f p = at + in;
        if ((m_tools.openSide & 1) != 0 && at.y > hi.y - wall * 0.5f)
            p.y = hi.y;
        if ((m_tools.openSide & 2) != 0 && at.y < lo.y + wall * 0.5f)
            p.y = lo.y;
        v.position[0] = p.x;
        v.position[1] = p.y;
        v.position[2] = p.z;
    }
}

// The cutting plane, a little larger than the part
void CADApp::slicePreview(const SceneObject& part, std::vector<Vertex>& vertices,
                          std::vector<uint32_t>& indices) const
{
    const auto [lo, hi] = worldBounds(part);
    const ops::vec3 n0 = ops::cutNormal(toCut(m_tools));
    const Vec3f n(static_cast<float>(n0.x), static_cast<float>(n0.y), static_cast<float>(n0.z));
    Vec3f c = (lo + hi) * 0.5f;
    (m_tools.sliceAxis == 0 ? c.x : m_tools.sliceAxis == 1 ? c.y : c.z) = m_tools.slicePosition;
    const Vec3f u =
        n.cross(m_tools.sliceAxis == 0 ? Vec3f(0.0f, 1.0f, 0.0f) : Vec3f(1.0f, 0.0f, 0.0f))
            .normalized();
    const Vec3f v = n.cross(u);
    const Vec3f half = (hi - lo) * 0.5f;
    const float margin = half.length() * 0.12f;
    const auto reach = [&](const Vec3f& d)
    { return std::abs(d.x) * half.x + std::abs(d.y) * half.y + std::abs(d.z) * half.z + margin; };
    const Vec3f du = u * reach(u);
    const Vec3f dv = v * reach(v);
    for (const Vec3f& p : {c - du - dv, c + du - dv, c + du + dv, c - du + dv})
        vertices.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, {0.35f, 0.65f, 1.0f}});
    indices = {0, 1, 2, 0, 2, 3};
}

}  // namespace app

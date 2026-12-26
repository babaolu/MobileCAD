// Making parts from sketches: Extrude | Revolve | Sweep | Loft. The same controls edit a finished
// part in Edit > Size.

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "geometry/Primitives.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

namespace ops = geometry::ops;
using ops::LoftShape;
using ops::ShapeParams;
using ops::SweepPath;
using ops::SweepProfile;
using utils::math::Vec3f;

static constexpr int kSketchProfile = static_cast<int>(SweepProfile::Sketch);
static constexpr int kSketchPath = static_cast<int>(SweepPath::Sketch);
static constexpr int kSketchLoft = static_cast<int>(LoftShape::Sketch);

bool CADApp::shapeNumber(const ShapeEdit& e, const char* label, float ShapeParams::*field,
                         float step, float min, float max, const char* format)
{
    return drawNumericControl(label,
                              FloatTarget(
                                  [target = e.target, field]() -> float*
                                  {
                                      ShapeParams* p = target();
                                      return p ? &(p->*field) : nullptr;
                                  }),
                              step, min, max, format, e.changed);
}

bool CADApp::shapeChoice(const ShapeEdit& e, const char* label, int ShapeParams::*field,
                         const char* const names[], int count)
{
    int value = e.target()->*field;
    if (!fittedCombo(label, &value, names, count))
        return false;
    if (e.ofPart)
        pushUndoState();
    e.target()->*field = value;
    if (e.changed)
        e.changed();
    return true;
}

bool CADApp::shapeCheck(const ShapeEdit& e, const char* label, int ShapeParams::*field)
{
    bool on = e.target()->*field != 0;
    if (!wrapCheckbox(label, &on))
        return false;
    if (e.ofPart)
        pushUndoState();
    e.target()->*field = on ? 1 : 0;
    if (e.changed)
        e.changed();
    return true;
}

void CADApp::renderExtrudeControls(const ShapeEdit& e)
{
    shapeNumber(e, "Twist", &ShapeParams::twistDeg, 5.0f, -3600.0f, 3600.0f, "%.1f deg");
    shapeNumber(e, "Taper (top size)", &ShapeParams::topScale, 0.05f, 0.0f, 3.0f, "%.2f");
    ImGui::TextDisabled("1 = the same size as the bottom, 0 = a point.");
    static constexpr const char* kAbout[] = {"The outline's centre", "The scene origin"};
    shapeChoice(e, "Turn about", &ShapeParams::turnAboutOrigin, kAbout, IM_ARRAYSIZE(kAbout));
}

void CADApp::renderSweepControls(const ShapeEdit& e)
{
    static constexpr const char* kPaths[] = {"My sketch", "Helix"};
    static constexpr const char* kProfiles[] = {"Circle", "Rectangle", "Triangle", "My sketch"};

    groupTitle("Path");
    if (!e.ofPart || e.hasFirst)
        shapeChoice(e, "Path", &ShapeParams::sweepPath, kPaths, IM_ARRAYSIZE(kPaths));
    const ShapeParams p = *e.target();
    if (p.sweepPath == kSketchPath)
    {
        if (!e.ofPart)
            renderKeptSketch("path", m_keptFirst[1], 2);
        bool redraw = shapeCheck(e, "Closed (joins its ends)", &ShapeParams::pathClosed);
        redraw |= shapeCheck(e, "Smooth curve", &ShapeParams::pathSmooth);
        if (redraw && !e.ofPart)
            rebuildSketchMesh();
        shapeNumber(e, "Rise along the path", &ShapeParams::pathRise, kSizeStep, -kMaxSize,
                    kMaxSize, kSizeFormat);
    }
    else
    {
        shapeNumber(e, "Helix radius", &ShapeParams::helixRadius, kSizeStep, kMinSize, kMaxSize,
                    kSizeFormat);
        shapeNumber(e, "Height per turn", &ShapeParams::helixPitch, kSizeStep, 0.0f, kMaxSize,
                    kSizeFormat);
        shapeNumber(e, "Turns", &ShapeParams::helixTurns, 0.25f, 0.1f, 200.0f, "%.2f");
        shapeCheck(e, "Left-hand helix", &ShapeParams::helixLeft);
    }

    groupTitle("Profile");
    shapeChoice(e, "Profile", &ShapeParams::sweepProfile, kProfiles,
                e.ofPart && !e.hasSecond ? 3 : 4);
    if (e.target()->sweepProfile == kSketchProfile)
    {
        if (!e.ofPart)
            renderKeptSketch("profile", m_keptSecond[1], 3);
        shapeNumber(e, "Profile size (times)", &ShapeParams::profileScale, 0.05f, 0.001f, 100.0f,
                    kSizeFormat);
    }
    else
    {
        const bool circle = e.target()->sweepProfile == static_cast<int>(SweepProfile::Circle);
        shapeNumber(e, circle ? "Diameter" : "Profile width", &ShapeParams::profileWidth, 0.02f,
                    0.001f, kMaxSize, kSizeFormat);
        if (!circle)
            shapeNumber(e, "Profile height", &ShapeParams::profileHeight, 0.02f, 0.001f, kMaxSize,
                        kSizeFormat);
    }
}

void CADApp::renderLoftControls(const ShapeEdit& e)
{
    static constexpr const char* kShapes[] = {"Circle", "Ellipse", "Rectangle", "My sketch"};
    const auto outline = [&](const char* name, int ShapeParams::*shape, float ShapeParams::*width,
                             float ShapeParams::*depth, bool sketched, std::vector<Vec3f>& kept)
    {
        const std::string title(name);
        groupTitle(name);
        shapeChoice(e, (title + " shape").c_str(), shape, kShapes, e.ofPart && !sketched ? 3 : 4);
        const int now = e.target()->*shape;
        if (now == kSketchLoft)
        {
            if (!e.ofPart)
                renderKeptSketch(title == "Top" ? "top" : "bottom", kept, 3);
            return;
        }
        const bool circle = now == static_cast<int>(LoftShape::Circle);
        shapeNumber(e, (title + (circle ? " diameter" : " width")).c_str(), width, kSizeStep,
                    kMinSize, kMaxSize, kSizeFormat);
        if (!circle)
            shapeNumber(e, (title + " depth").c_str(), depth, kSizeStep, kMinSize, kMaxSize,
                        kSizeFormat);
    };
    outline("Bottom", &ShapeParams::bottomShape, &ShapeParams::bottomWidth,
            &ShapeParams::bottomDepth, e.hasFirst, m_keptFirst[2]);
    outline("Top", &ShapeParams::topShape, &ShapeParams::topWidth, &ShapeParams::topDepth,
            e.hasSecond, m_keptSecond[2]);
    shapeNumber(e, "Top shift X", &ShapeParams::topShiftX, kSizeStep, -kMaxSize, kMaxSize,
                kSizeFormat);
    shapeNumber(e, "Top shift Z", &ShapeParams::topShiftZ, kSizeStep, -kMaxSize, kMaxSize,
                kSizeFormat);
    shapeNumber(e, "Top turn", &ShapeParams::topTurn, 5.0f, -360.0f, 360.0f, "%.1f deg");
}

// The outline kept for `role`, or how to get one
void CADApp::renderKeptSketch(const char* role, std::vector<Vec3f>& kept, size_t minPoints)
{
    const std::string name(role);
    if (!kept.empty())
    {
        ImGui::TextColored(theme::kSuccess, "The %s is set (%zu points).", role, kept.size());
        if (fillButton(("Clear the " + name).c_str()))
        {
            kept.clear();
            rebuildSketchMesh();
        }
        return;
    }
    if (m_sketchPoints.size() < minPoints)
    {
        ImGui::TextDisabled("Sketch the %s first (at least %zu points).", role, minPoints);
        return;
    }
    if (fillButton(("Use sketch as " + name).c_str()))
    {
        kept = sketchOutline(name == "path");
        LOGI("sketch: %zu points kept as %s", kept.size(), role);
        m_sketchPoints.clear();
        rebuildSketchMesh();
    }
}

// The sketch as it is drawn. A path keeps its own points: smoothing is one of its settings.
std::vector<Vec3f> CADApp::sketchOutline(bool path)
{
    if (m_sketchTool != SketchTool::SmoothCurve || m_sketchPoints.size() < 3)
        return m_sketchPoints;
    if (!path)
        return geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    m_newShape.pathSmooth = 1;
    return m_sketchPoints;
}

// The sketches a new part needs: kept ones, or the current sketch for the one still missing.
// Returns what is missing, empty when complete.
std::string CADApp::newShapeInputs(std::vector<Vec3f>* first, std::vector<Vec3f>* second)
{
    const size_t have = m_sketchPoints.size();
    if (m_makeKind == MakeKind::Extrude || m_makeKind == MakeKind::Revolve)
    {
        if (have < 3)
            return "Sketch an outline first (at least 3 points).";
        if (first)
            *first = sketchOutline(false);
        return {};
    }
    const bool sweep = m_makeKind == MakeKind::Sweep;
    const int k = sweep ? 1 : 2;
    const bool needFirst =
        sweep ? m_newShape.sweepPath == kSketchPath : m_newShape.bottomShape == kSketchLoft;
    const bool needSecond =
        sweep ? m_newShape.sweepProfile == kSketchProfile : m_newShape.topShape == kSketchLoft;
    bool used = false;
    const auto get = [&](bool need, const std::vector<Vec3f>& kept, size_t minPoints, bool path,
                         const char* missing, std::vector<Vec3f>* out) -> std::string
    {
        if (!need)
            return {};
        const bool current = kept.empty();
        if (current && (used || have < minPoints))
            return missing;
        used = used || current;
        if (out)
            *out = current ? sketchOutline(path) : kept;
        return {};
    };
    const std::string a =
        get(needFirst, m_keptFirst[k], sweep ? 2 : 3, sweep,
            sweep ? "The path is missing." : "The bottom outline is missing.", first);
    if (!a.empty())
        return a;
    return get(needSecond, m_keptSecond[k], 3, false,
               sweep ? "The profile is missing." : "The top outline is missing.", second);
}

void CADApp::renderMakeSection()
{
    static constexpr const char* kKinds[] = {"Extrude", "Revolve", "Sweep", "Loft"};
    static constexpr const char* kHelp[] = {
        "Pulls the outline up into a solid.", "Turns the outline around an axis.",
        "Carries a profile along a path.", "Blends a bottom outline into a top one."};
    groupTitle("Make a part");
    if (m_showMakeSection)
        ImGui::SetScrollHereY(0.0f);
    m_showMakeSection = false;
    int kind = static_cast<int>(m_makeKind);
    if (segmentedTabs(kKinds, IM_ARRAYSIZE(kKinds), &kind, touchTarget(), 0.0f))
    {
        m_makeKind = static_cast<MakeKind>(kind);
        rebuildSketchMesh();
    }
    ImGui::TextDisabled("%s", kHelp[kind]);

    const ShapeEdit edit{[this] { return &m_newShape; }, nullptr, false, false, false};
    switch (m_makeKind)
    {
    case MakeKind::Extrude:
    {
        drawNumericControl("Extrude height", &m_extrudeHeight, kSizeStep, kMinSize, kMaxSize,
                           kSizeFormat);
        renderExtrudeControls(edit);
        const bool plain = m_newShape.twistDeg == 0.0f && m_newShape.topScale == 1.0f;
        renderBevelControls(FloatTarget([this] { return &m_bevelWidth; }),
                            IntTarget([this] { return &m_bevelSegments; }), plain, nullptr);
        break;
    }
    case MakeKind::Revolve:
        drawNumericControl("Revolve angle", &m_revolveAngle, 5.0f, 15.0f, 360.0f, "%.1f deg");
        drawNumericControl("Distance from axis", &m_revolveOffset, kSizeStep, 0.0f, kMaxSize,
                           kSizeFormat);
        drawIntControl("Revolve steps", &m_revolveSegments, 2, 8, 128);
        break;
    case MakeKind::Sweep:
        renderSweepControls(edit);
        break;
    case MakeKind::Loft:
        drawNumericControl("Loft height", &m_extrudeHeight, kSizeStep, kMinSize, kMaxSize,
                           kSizeFormat);
        renderLoftControls(edit);
        break;
    }

    const std::string missing = newShapeInputs(nullptr, nullptr);
    if (!missing.empty())
        ImGui::TextDisabled("%s", missing.c_str());
    ImGui::BeginDisabled(!missing.empty());
    const std::string label = "Make the " + std::string(kind == 0   ? "extrusion"
                                                        : kind == 1 ? "revolved part"
                                                        : kind == 2 ? "sweep"
                                                                    : "loft");
    if (accentButton(label.c_str(), ImVec2(-1.0f, touchTarget())))
        makeShapeFromSketch();
    ImGui::EndDisabled();
}

void CADApp::renderBevelControls(FloatTarget width, IntTarget steps, bool plain,
                                 std::function<void()> changed)
{
    if (!plain)
        ImGui::TextDisabled("Bevel is off: it works only without twist and taper.");
    ImGui::BeginDisabled(!plain);
    drawNumericControl("Bevel width", std::move(width), 0.02f, 0.0f, 10.0f, kSizeFormat, changed);
    drawIntControl("Bevel steps (1 = flat, 2-5 = round)", std::move(steps), 1, 1, 5, changed);
    ImGui::EndDisabled();
}

void CADApp::makeShapeFromSketch()
{
    static constexpr PrimitiveType kTypes[] = {PrimitiveType::Extrude, PrimitiveType::Revolve,
                                               PrimitiveType::Sweep, PrimitiveType::Loft};
    static constexpr const char* kNames[] = {"Extrude", "Revolve", "Sweep", "Loft"};
    const int kind = static_cast<int>(m_makeKind);

    auto part = std::make_shared<SceneObject>();
    if (!newShapeInputs(&part->sketchPoints, &part->sketchPoints2).empty())
        return;
    part->name = std::string(kNames[kind]) + "_" + std::to_string(m_objects.size() + 1);
    part->primitiveType = kTypes[kind];
    PrimitiveParams& p = part->params;
    p.shape = m_newShape;
    p.height = m_extrudeHeight;
    p.bevelWidth = m_bevelWidth;
    p.bevelSegments = m_bevelSegments;
    p.revolveAngle = m_revolveAngle;
    p.revolveSegments = m_revolveSegments;
    p.revolveOffset = m_revolveOffset;
    if (m_makeKind == MakeKind::Loft)
    {
        // A loft is built around its own middle: put it where its sketch is
        const auto& at = part->sketchPoints.empty() ? part->sketchPoints2 : part->sketchPoints;
        if (!at.empty())
        {
            const auto [x0, x1] = std::minmax_element(
                at.begin(), at.end(), [](const Vec3f& a, const Vec3f& b) { return a.x < b.x; });
            const auto [z0, z1] = std::minmax_element(
                at.begin(), at.end(), [](const Vec3f& a, const Vec3f& b) { return a.z < b.z; });
            part->position = {(x0->x + x1->x) * 0.5f, 0.0f, (z0->z + z1->z) * 0.5f};
        }
    }

    startJob(
        kNames[kind],
        [part](const ops::Context& ctx)
        {
            JobResult out;
            const BuildOutcome built = buildPart(*part, ctx);
            out.error = built.error;
            out.cancelled = built.cancelled;
            if (built.ok() && !insideScene(*part))
                out.error = kOutsideScene;
            if (out.ok())
                out.parts.push_back(std::move(*part));
            return out;
        },
        [this](JobResult& r)
        {
            applyResult(r, {}, {});
            m_sketchPoints.clear();
            const int k = static_cast<int>(m_makeKind) - 1;
            if (k > 0)
            {
                m_keptFirst[k].clear();
                m_keptSecond[k].clear();
            }
            rebuildSketchMesh();
            setMode(ToolMode::Select);
            editNewPart();
        });
}

// Edit > Size of a part made from sketches
void CADApp::renderSketchedPartSizes(size_t index)
{
    const SceneObject& obj = m_objects[index];
    const auto changed = [this, index] { rebuildObjectGeometry(index); };
    const ShapeEdit edit{
        [this, index]() -> ShapeParams*
        { return index < m_objects.size() ? &m_objects[index].params.shape : nullptr; }, changed,
        true, !obj.sketchPoints.empty(), !obj.sketchPoints2.empty()};
    const auto height = [&](const char* label)
    {
        drawNumericControl(label, paramTarget(index, &PrimitiveParams::height), kSizeStep, kMinSize,
                           kMaxSize, kSizeFormat, changed);
    };
    switch (obj.primitiveType)
    {
    case PrimitiveType::Extrude:
        height("Extrude height");
        renderExtrudeControls(edit);
        renderBevelControls(paramTarget(index, &PrimitiveParams::bevelWidth),
                            paramTarget(index, &PrimitiveParams::bevelSegments),
                            m_objects[index].params.shape.twistDeg == 0.0f &&
                                m_objects[index].params.shape.topScale == 1.0f,
                            changed);
        break;
    case PrimitiveType::Revolve:
        drawNumericControl("Revolve angle", paramTarget(index, &PrimitiveParams::revolveAngle),
                           5.0f, 15.0f, 360.0f, "%.1f deg", changed);
        drawNumericControl("Distance from axis",
                           paramTarget(index, &PrimitiveParams::revolveOffset), kSizeStep, 0.0f,
                           kMaxSize, kSizeFormat, changed);
        drawIntControl("Revolve steps", paramTarget(index, &PrimitiveParams::revolveSegments), 2, 8,
                       128, changed);
        break;
    case PrimitiveType::Sweep:
        renderSweepControls(edit);
        break;
    case PrimitiveType::Loft:
        height("Loft height");
        renderLoftControls(edit);
        break;
    default:
        break;
    }
}

}  // namespace app

// Help: what the bars, tabs and modes do

#include <algorithm>
#include <vector>

#include "app/CADApp.h"
#include "app/CADAppInternal.h"
#include "imgui.h"
#include "ui/UiTheme.h"
#include "ui/UiWidgets.h"

namespace app
{
using namespace ui;  // layout helpers (ui/UiWidgets.h)

namespace
{

struct HelpItem
{
    const char* heading;
    const char* body;
};

struct HelpTopic
{
    const char* title;
    std::vector<HelpItem> items;
};

const HelpTopic kTopics[] = {
    {"Screen and view",
     {{"Top bar",
       "Tap the project name to rename it. A dot after the name means there are unsaved changes. "
       "Undo, Redo and Save are always here."},
      {"Tabs",
       "Parts, Add, Edit, View and File open a sheet over the lower part of the screen. Tap the "
       "active tab again to close it. Drag the handle at the top of the sheet to make it larger, "
       "smaller or to close it."},
      {"Turn, move and zoom",
       "Drag with one finger to turn the model, drag with two fingers to move it, and pinch to "
       "zoom."},
      {"Fit, Iso, Top and Front",
       "These buttons sit by the compass. Fit shows all parts without turning the view. The others "
       "turn the view and then fit. Right view and Reset view are in View."},
      {"Select a part", "Tap it. Tap an empty place to clear the selection."},
      {"Back",
       "The phone's Back closes what is open, in this order: a dialog, Help, the current mode, "
       "the sheet. After that it asks whether to exit."}}},
    {"Numbers and undo",
     {{"- and +", "Tap for one step, or hold to keep going."},
      {"Type a value",
       "Tap the number between - and + to open the keypad. Values outside the "
       "allowed range are moved to the nearest allowed one."},
      {"Sizes",
       "All lengths are in metres, from 0.01 (1 cm) to 50. The scene reaches 50 m from its "
       "centre on every side."},
      {"Working...",
       "Slow steps show this after a moment. Cancel, or the phone's Back, stops the step and "
       "leaves everything as it was."},
      {"Undo and Redo",
       "The last 20 changes to parts can be undone. While sketching, use Undo point to remove "
       "the last point."}}},
    {"Parts",
     {{"Add",
       "Choose Box, Cylinder or Sphere in Add > Shapes. The new part is selected and its "
       "sizes open in Edit. A cylinder with 6 segments is a hexagon."},
      {"List",
       "In Parts, tap a name to edit that part. The checkbox includes the part in Subtract and "
       "Union."},
      {"Select several parts by tapping",
       "With this on, each tap on the model adds a part to the selection."},
      {"Duplicate and Delete",
       "Both act on the part highlighted in the list. Undo brings a "
       "deleted part back."},
      {"Position", "Edit > Position moves, turns and scales the selected part."}}},
    {"Subtract and union",
     {{"Solid and Cut",
       "Each part in the list is Solid or Cut; tap the word to change it. Cut parts are "
       "transparent and show where material will be removed."},
      {"Subtract",
       "Place a Cut part so that it overlaps a Solid part, tick the Solid part, then tap "
       "Subtract."},
      {"Union", "Tick two or more Solid parts and tap Union to make them one part."},
      {"Building parts",
       "Walls, doors, windows, stairs and roofs lose their editable sizes when they are "
       "combined. MobileCAD asks first."}}},
    {"Sketch",
     {{"Start",
       "In Add > Sketch choose a tool and tap Start sketching. Top view makes drawing "
       "easier."},
      {"Tools",
       "Polyline and Smooth curve: tap the ground to add points. Freehand: draw with a finger "
       "or the S Pen. Wave, Circle, Ellipse, Square, Rectangle and Triangle: tap to place the "
       "shape in the size you set."},
      {"Exact points",
       "Snap tapped points to sets the grid for tapping. Point by numbers adds a point, or "
       "stamps a shape, at the X and Z you type. X points right and Z towards you."},
      {"Make a part",
       "Below the sketch, choose Extrude, Revolve, Sweep or Loft, set the values and tap Make. "
       "All values can be changed later in Edit > Size. If a part can't be made, MobileCAD says "
       "why and keeps your sketches."}}},
    {"Extrude and Revolve",
     {{"Extrude",
       "Pulls the sketch up. Bevel width cuts or rounds the edges: 1 bevel step is flat, 2 to 5 "
       "are round."},
      {"Twist and Taper",
       "Twist turns the top against the bottom. Taper sets the size of the top: 1 is the same "
       "as the bottom, 0 is a point. Turn about chooses what stays in place: the middle of the "
       "sketch, or the scene origin. Bevel works only without them."},
      {"Revolve", "Turns the sketch around an axis, for example to make a vase or a wheel."}}},
    {"Sweep and Loft",
     {{"Sweep",
       "Carries a profile along a path: a pipe, a handle, a road or a rail. The path is your "
       "sketch or a helix. The profile is a circle, rectangle, triangle or your sketch."},
      {"Path",
       "Closed joins the ends, Smooth curve rounds the corners, and Rise lifts the path evenly "
       "from its start to its end."},
      {"Helix",
       "For springs and screw threads: set the radius, the height per turn and the number of "
       "turns."},
      {"Path and profile from sketches",
       "Sketch the path and tap Use sketch as path. Then sketch the profile. What is up on the "
       "screen in the Top view is up in the part."},
      {"Loft",
       "Blends a bottom outline into a top one, for example a square into a circle. Each can be "
       "your sketch: tap Use sketch as bottom, then sketch the top. The top can be shifted and "
       "turned."}}},
    {"Tools",
     {{"Where they are",
       "Select a part and open Edit > Tools. The blue preview shows what Apply will do. The "
       "tools work on every part whose surface is closed."},
      {"Pattern",
       "Repeats the part in a line, a grid or a circle. The counts include the original. One "
       "part joins all copies, for example gear teeth. Separate parts (200 at most) keep their "
       "own sizes."},
      {"Mirror",
       "Makes a mirror image across X, Y or Z. Keep the original leaves the part in place, and "
       "Join both halves makes one part of them."},
      {"Hollow",
       "Leaves a wall of the thickness you set. Open the top, the bottom or both for a cup or a "
       "pipe. Do this before adding small details: parts with many triangles take up to about 10 "
       "seconds, and those with more than 3,500 can't be hollowed."},
      {"Slice",
       "Cuts the part along a flat plane. Keep one side, the other, or both as two parts."},
      {"Afterwards",
       "The result is one solid with a fixed shape that you can move, turn and scale. Undo "
       "brings the old part back. Building parts lose their editable sizes, so MobileCAD asks "
       "first."}}},
    {"Material",
     {{"Presets", "Edit > Material sets the colour and finish of the selected part."},
      {"One face only",
       "Choose the face under Target, or tap Choose a face by tapping it and then the face on "
       "the model."},
      {"Metallic and Roughness",
       "Metallic makes the surface look like metal. Low roughness is shiny, high is matte."}}},
    {"Measure",
     {{"Start",
       "Tap Measure between two points in View, then tap two points on the model or the "
       "ground."},
      {"Result",
       "The distance is shown on the model and in the bar. View also lists both points "
       "and the distance along X, Y and Z."},
      {"Snap to corners", "Moves a point to the nearest corner of the part you tap."}}},
    {"Files",
     {{"Save",
       "Save in the top bar uses the format of the open project, or .mcad for a new one. In "
       "File you can choose .mcad or .mcadx."},
      {"Files from another app or an earlier installation",
       "Android doesn't let MobileCAD replace these. It saves beside them instead, as name_2, "
       "name_3 and so on, and tells you the new name. To open one, use Open file..."},
      {"Open",
       "File opens the project with the current name, any file through Open file..., or one "
       "found by Scan Download. STL and OBJ files are added to the scene as parts."},
      {"Opening STL and OBJ",
       "These files don't say which unit they use, so choose it: 3D printing files are mostly in "
       "mm. The size in the scene is shown before you import. Turn Centre it off for several "
       "files that belong together, so that they line up."},
      {"Export",
       "STL is for 3D printing, OBJ for other 3D programs, STEP for CAD programs, and DXF for "
       "2D plans with the 3D model. Exports use the project name and go to Download. MobileCAD "
       "asks before replacing a file, unless you exported it since the app was opened."},
      {"Exit",
       "Asks whether to save. The next start begins with a new scene. Leaving with Home "
       "keeps the scene as it is."}}},
    {"Building",
     {{"Walls, stairs and roofs",
       "Add > Building adds a wall, door wall, window wall, stairs or a roof. Change its sizes "
       "in Edit > Size. New walls sets the thickness and height for the next ones."},
      {"Wall chain",
       "Tap Draw walls by tapping, then tap each corner on the ground. Close loop joins the "
       "last corner to the first."},
      {"Blueprint",
       "Shows the outline, size and layer of every part, and the swing of doors, "
       "on the model. Turning it on switches to the Top view."}}}};

constexpr int kTopicCount = IM_ARRAYSIZE(kTopics);

constexpr const char* kGuideUrl =
    "https://github.com/babaolu/MobileCAD/blob/main/docs/guide/README.md";

}  // namespace

// Fills the safe area. The header with Close stays in place while the text scrolls.
void CADApp::renderHelpWindow()
{
    const ShellLayout l = shellLayout();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize,
                                                  theme::u32(theme::kSurface));
    ImGui::SetNextWindowPos(l.min);
    ImGui::SetNextWindowSize(ImVec2(l.max.x - l.min.x, l.max.y - l.min.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(dp(16.0f), dp(8.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    const bool visible =
        ImGui::Begin("##Help", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar(2);
    if (visible)
    {
        const float closeW = std::max(buttonWidth("Close"), dp(72.0f));
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Help");
        ImGui::SameLine();
        ImGui::TextDisabled("MobileCAD " MOBILECAD_VERSION);
        ImGui::SameLine(right - closeW);
        if (ImGui::Button("Close", ImVec2(closeW, touchTarget())))
            m_showHelpWindow = false;

        if (ImGui::BeginChild("text", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoNav))
        {
            renderHelpText();
            applyTouchDragScroll();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void CADApp::renderHelpText()
{
    if (accentButton("Open the guide", ImVec2(-1.0f, touchTarget())) &&
        !(m_openWebPageCallback && m_openWebPageCallback(kGuideUrl)))
        showToast("No browser on this phone can open the guide.", true);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::kMutedText);
    ImGui::TextWrapped(
        "Lessons with pictures, from an empty scene to a finished object. Opens in your browser.");
    ImGui::PopStyleColor();
    ImGui::Spacing();
    wrapCheckbox("Show all topics", &m_helpExpandAll);
    m_helpTab = std::clamp(m_helpTab, 0, kTopicCount - 1);
    if (!m_helpExpandAll)
    {
        const char* names[kTopicCount];
        for (int i = 0; i < kTopicCount; ++i)
            names[i] = kTopics[i].title;
        fittedCombo("Topic", &m_helpTab, names, kTopicCount);
    }
    for (int i = 0; i < kTopicCount; ++i)
    {
        if (!m_helpExpandAll && i != m_helpTab)
            continue;
        groupTitle(kTopics[i].title);
        ImGui::Spacing();
        for (const HelpItem& item : kTopics[i].items)
        {
            ImGui::TextWrapped("%s", item.heading);
            ImGui::PushStyleColor(ImGuiCol_Text, theme::kMutedText);
            ImGui::TextWrapped("%s", item.body);
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }
    }
}

}  // namespace app

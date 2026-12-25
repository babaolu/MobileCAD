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
      {"Undo and Redo",
       "The last 20 changes to parts can be undone. While sketching, use Undo point to remove "
       "the last point."}}},
    {"Parts",
     {{"Add",
       "Choose Box, Cylinder or Sphere in Add > Shapes. The new part is selected and its "
       "sizes open in Edit."},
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
      {"Extrude",
       "Gives the sketch a height. Bevel width rounds or cuts the edges: 1 bevel step is flat, "
       "2 to 5 are round."},
      {"Revolve", "Turns the sketch around an axis, for example to make a vase or a wheel."}}},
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

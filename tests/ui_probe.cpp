// Only in builds configured with -DMOBILECAD_UI_PROBE=ON, never in a release. When the app's file
// ui_probe.request exists, the labels and places (px) of the controls that can be tapped are
// written to ui_items.txt, one per line: x y window label. A script then taps a control by its
// name.

#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"

namespace
{

const std::string kDir = "/data/data/com.mobilecad.dev/files/";
std::unordered_map<ImGuiID, ImRect> g_places;
std::string g_items;
int g_frame = -1;

void newFrame(int frame)
{
    if (frame == g_frame)
        return;
    g_frame = frame;
    const std::string request = kDir + "ui_probe.request";
    if (FILE* asked = std::fopen(request.c_str(), "r"))
    {
        std::fclose(asked);
        const std::string part = kDir + "ui_items.part";
        if (FILE* out = std::fopen(part.c_str(), "w"))
        {
            std::fputs(g_items.c_str(), out);
            std::fclose(out);
            std::rename(part.c_str(), (kDir + "ui_items.txt").c_str());
        }
        std::remove(request.c_str());
    }
    g_items.clear();
    g_places.clear();
}

}  // namespace

void ImGuiTestEngineHook_ItemAdd(ImGuiContext* ctx, ImGuiID id, const ImRect& bb,
                                 const ImGuiLastItemData*)
{
    newFrame(ctx->FrameCount);
    if (id != 0 && ctx->CurrentWindow)
    {
        ImRect visible = bb;
        visible.ClipWithFull(ctx->CurrentWindow->ClipRect);
        g_places[id] = visible;
    }
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* ctx, ImGuiID id, const char* label,
                                  ImGuiItemStatusFlags)
{
    const auto it = g_places.find(id);
    if (it == g_places.end() || it->second.GetHeight() < 12.0f || !label)
        return;
    const ImVec2 c = it->second.GetCenter();
    std::string text(label);
    for (char& ch : text)
        if (ch == '\n')
            ch = ' ';
    const bool off = (ctx->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0 ||
                     (ctx->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    char head[64];
    std::snprintf(head, sizeof(head), "%.0f %.0f %s ", c.x, c.y, off ? "off" : "on");
    g_items += head + text + "\n";
}

void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...)
{
}

const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID)
{
    return nullptr;
}

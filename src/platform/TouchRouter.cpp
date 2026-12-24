#include "platform/TouchRouter.h"

#include <android/input.h>
#include <android/log.h>

#include <cfloat>

#include "app/CADApp.h"
#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_internal.h"

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace platform
{

// Touch gesture ownership, decided once on ACTION_DOWN and held until UP/CANCEL so a gesture is
// never split between the ImGui menu and the 3D canvas.
enum class GestureOwner
{
    None,
    UI,
    Canvas
};
static GestureOwner g_gestureOwner = GestureOwner::None;
static int32_t g_uiPointerId = -1;  // pointer ImGui follows in a UI gesture; -1 once it has lifted

// True if (x, y) hits an ImGui window from the last frame, or a popup is open (a click outside a
// popup must reach ImGui to close it). Background draw-list overlays have no window and don't
// count.
static bool isOverImGui(float x, float y)
{
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx)
        return false;
    if (!ctx->OpenPopupStack.empty())
        return true;

    const ImVec2 p(x, y);
    const float pad = ctx->WindowsBorderHoverPadding;  // include the edge-resize band
    for (ImGuiWindow* w : ctx->Windows)
    {
        // NoMouseInputs only: NoInputs is a composite that also contains the NoNav bits, so
        // testing it skipped windows that merely opt out of keyboard navigation (the
        // "[ + Open CAD Menu ]" toggle), and their taps went to the canvas
        if (!w->Active || w->Hidden || w->IsFallbackWindow ||
            (w->Flags & ImGuiWindowFlags_NoMouseInputs))
            continue;
        ImRect r = w->Rect();
        r.Expand(pad);
        if (r.Contains(p))
            return true;
    }
    return false;
}

// Index of the pointer with this ID in the event, or -1 (the NDK has no findPointerIndex)
static int32_t pointerIndexForId(const AInputEvent* event, int32_t pointerId)
{
    size_t count = AMotionEvent_getPointerCount(event);
    for (size_t i = 0; i < count; ++i)
        if (AMotionEvent_getPointerId(event, i) == pointerId)
            return static_cast<int32_t>(i);
    return -1;
}

// The touch was cancelled: move the pointer away before releasing the button, so the release does
// not count as a tap on the widget under it. (A normal lift releases first, then moves away.)
static void releaseImGuiPointer()
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    io.AddMouseButtonEvent(0, false);
}

// Feed one event of a canvas-owned gesture to CADApp. On POINTER_UP the lifting pointer is skipped,
// so x0/y0 is a finger that stays down and the camera does not jump on the next MOVE.
static void forwardToCanvas(app::CADApp* cadApp, AInputEvent* event, int32_t action,
                            size_t actionIndex)
{
    size_t count = AMotionEvent_getPointerCount(event);
    size_t idx[2] = {0, 1};
    if (action == AMOTION_EVENT_ACTION_POINTER_UP && count >= 2)
    {
        size_t n = 0;
        for (size_t i = 0; i < count && n < 2; ++i)
            if (i != actionIndex)
                idx[n++] = i;
        if (n < 2)
            idx[1] = idx[0];
    }
    float x0 = AMotionEvent_getX(event, idx[0]);
    float y0 = AMotionEvent_getY(event, idx[0]);
    float x1 = 0.0f;
    float y1 = 0.0f;
    if (count >= 2)
    {
        x1 = AMotionEvent_getX(event, idx[1]);
        y1 = AMotionEvent_getY(event, idx[1]);
    }
    cadApp->onTouchEvent(action, static_cast<int32_t>(count), x0, y0, x1, y1);
}

// Feed one event of a UI-owned gesture to ImGui, following a single pointer by ID. The pinned
// backend ignores ACTION_CANCEL and ACTION_POINTER_UP, which left ImGui's button held.
static void forwardToImGui(AInputEvent* event, int32_t action, size_t actionIndex)
{
    ImGuiIO& io = ImGui::GetIO();
    switch (action)
    {
    case AMOTION_EVENT_ACTION_DOWN:
        ImGui_ImplAndroid_HandleInputEvent(event);
        break;
    case AMOTION_EVENT_ACTION_MOVE:
        if (g_uiPointerId >= 0)
        {
            int32_t i = pointerIndexForId(event, g_uiPointerId);
            if (i >= 0)
                io.AddMousePosEvent(AMotionEvent_getX(event, static_cast<size_t>(i)),
                                    AMotionEvent_getY(event, static_cast<size_t>(i)));
        }
        break;
    case AMOTION_EVENT_ACTION_POINTER_UP:
    case AMOTION_EVENT_ACTION_UP:
        if (g_uiPointerId >= 0 && AMotionEvent_getPointerId(event, actionIndex) == g_uiPointerId)
        {
            io.AddMousePosEvent(AMotionEvent_getX(event, actionIndex),
                                AMotionEvent_getY(event, actionIndex));
            io.AddMouseButtonEvent(0, false);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            g_uiPointerId = -1;  // remaining fingers are ignored for the rest of this gesture
        }
        break;
    default:  // POINTER_DOWN: extra fingers don't drive the UI
        break;
    }
}

int32_t routeMotionEvent(AInputEvent* event, app::CADApp* cadApp)
{
    const bool hasImGui = ImGui::GetCurrentContext() != nullptr;
    int32_t rawAction = AMotionEvent_getAction(event);
    int32_t action = rawAction & AMOTION_EVENT_ACTION_MASK;
    size_t actionIndex =
        static_cast<size_t>((rawAction & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                            AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);

    switch (action)
    {
    case AMOTION_EVENT_ACTION_DOWN:
    case AMOTION_EVENT_ACTION_UP:
    case AMOTION_EVENT_ACTION_MOVE:
    case AMOTION_EVENT_ACTION_POINTER_DOWN:
    case AMOTION_EVENT_ACTION_POINTER_UP:
    case AMOTION_EVENT_ACTION_CANCEL:
        break;
    default:
        // Not part of a touch gesture (hover, stylus/mouse buttons, wheel): ImGui as before
        if (hasImGui)
            ImGui_ImplAndroid_HandleInputEvent(event);
        return 1;
    }

    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        bool overUi =
            hasImGui && isOverImGui(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        g_gestureOwner = overUi ? GestureOwner::UI : GestureOwner::Canvas;
        g_uiPointerId = AMotionEvent_getPointerId(event, 0);
        LOGI("touch: gesture owner=%s", overUi ? "ui" : "canvas");
        if (!overUi && hasImGui)
            ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);  // nothing stays hovered
    }

    const GestureOwner owner = g_gestureOwner;
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
    {
        g_gestureOwner = GestureOwner::None;
    }

    if (action == AMOTION_EVENT_ACTION_CANCEL)
    {
        LOGI("touch: cancel");
        if (hasImGui)
            releaseImGuiPointer();
        g_uiPointerId = -1;
        if (owner == GestureOwner::Canvas && cadApp)
            forwardToCanvas(cadApp, event, action, actionIndex);
        return 1;
    }

    if (owner == GestureOwner::UI)
    {
        if (hasImGui)
            forwardToImGui(event, action, actionIndex);
    }
    else if (owner == GestureOwner::Canvas)
    {
        if (cadApp)
            forwardToCanvas(cadApp, event, action, actionIndex);
    }
    // owner == None: a stray event without a DOWN we saw (e.g. gesture began before the window
    // existed) is dropped.
    return 1;
}

}  // namespace platform

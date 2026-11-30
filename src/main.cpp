#include <android/configuration.h>
#include <android/input.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "app/CADApp.h"
#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_internal.h"
#include "rendering/Pipeline.h"

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// Global app instance — created on APP_CMD_INIT_WINDOW, destroyed on APP_CMD_TERM_WINDOW
static std::unique_ptr<app::CADApp> g_cadApp;
static bool g_exitRequested = false;

// Scene/UI state carried across window loss for the lifetime of the process
static std::optional<app::SessionState> g_session;

// Set by an explicit (ClearSession) exit until the next APP_CMD_INIT_WINDOW: while true, the
// teardown lifecycle commands must not autosave or export the session again.
static bool g_clearingSession = false;

enum class ExitMode
{
    KeepSession,  // autosave, restore on next launch (init failure, fatal frame error)
    ClearSession  // explicit exit after save/discard: next launch starts fresh
};

// Track drawFrame call count for diagnostic logging
static uint32_t g_drawCount = 0;

// System-bar + display-cutout insets (px), queried through JNI. getRootWindowInsets() is null
// until the decor view is attached, so a pending query is retried on later frames.
static app::CADApp::SafeInsets g_safeInsets;
static bool g_insetsPending = false;
static int g_insetsAttempts = 0;
static bool g_insetsSizeLogged = false;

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

static std::string autosavePath(android_app* app)
{
    if (!app || !app->activity || !app->activity->internalDataPath)
        return {};
    return std::string(app->activity->internalDataPath) + "/autosave.mcad";
}

static void autosaveIfRunning(android_app* app)
{
    if (!g_cadApp || g_clearingSession)
        return;
    std::string path = autosavePath(app);
    if (!path.empty())
        g_cadApp->autosave(path);
}

// Clears a pending Java exception; returns true if there was one
static bool jniFailed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

static int callIntMethod(JNIEnv* env, jobject obj, const char* name)
{
    jclass cls = env->GetObjectClass(obj);
    jmethodID m = env->GetMethodID(cls, name, "()I");
    env->DeleteLocalRef(cls);
    if (jniFailed(env) || !m)
        return 0;
    int v = env->CallIntMethod(obj, m);
    return jniFailed(env) ? 0 : v;
}

static jobject callObjectMethod(JNIEnv* env, jobject obj, const char* name, const char* sig)
{
    jclass cls = env->GetObjectClass(obj);
    jmethodID m = env->GetMethodID(cls, name, sig);
    env->DeleteLocalRef(cls);
    if (jniFailed(env) || !m)
        return nullptr;
    jobject r = env->CallObjectMethod(obj, m);
    return jniFailed(env) ? nullptr : r;
}

// Reads the decor view's system-bar + display-cutout insets. Returns false (retry later) when the
// view has no insets yet or a JNI call fails.
static bool querySafeInsets(android_app* app, app::CADApp::SafeInsets& out, int* decorW,
                            int* decorH)
{
    if (!app || !app->activity || !app->activity->vm || !app->activity->clazz)
        return false;
    JavaVM* vm = app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
        return false;

    bool ok = false;
    jobject window = callObjectMethod(env, app->activity->clazz, "getWindow",
                                      "()Landroid/view/Window;");
    jobject decor =
        window ? callObjectMethod(env, window, "getDecorView", "()Landroid/view/View;") : nullptr;
    jobject insets = decor ? callObjectMethod(env, decor, "getRootWindowInsets",
                                              "()Landroid/view/WindowInsets;")
                           : nullptr;
    if (insets)
    {
        *decorW = callIntMethod(env, decor, "getWidth");
        *decorH = callIntMethod(env, decor, "getHeight");
        const int sdk = AConfiguration_getSdkVersion(app->config);
        if (sdk >= 30)
        {
            jclass typeCls = env->FindClass("android/view/WindowInsets$Type");
            jmethodID sysBars =
                typeCls ? env->GetStaticMethodID(typeCls, "systemBars", "()I") : nullptr;
            jmethodID cutout =
                typeCls ? env->GetStaticMethodID(typeCls, "displayCutout", "()I") : nullptr;
            if (!jniFailed(env) && sysBars && cutout)
            {
                jint mask = env->CallStaticIntMethod(typeCls, sysBars) |
                            env->CallStaticIntMethod(typeCls, cutout);
                jclass insetsCls = env->GetObjectClass(insets);
                jmethodID getInsets = env->GetMethodID(insetsCls, "getInsets",
                                                       "(I)Landroid/graphics/Insets;");
                jobject r = (!jniFailed(env) && getInsets)
                                ? env->CallObjectMethod(insets, getInsets, mask)
                                : nullptr;
                if (!jniFailed(env) && r)
                {
                    jclass rc = env->GetObjectClass(r);
                    out.left = static_cast<float>(
                        env->GetIntField(r, env->GetFieldID(rc, "left", "I")));
                    out.top =
                        static_cast<float>(env->GetIntField(r, env->GetFieldID(rc, "top", "I")));
                    out.right = static_cast<float>(
                        env->GetIntField(r, env->GetFieldID(rc, "right", "I")));
                    out.bottom = static_cast<float>(
                        env->GetIntField(r, env->GetFieldID(rc, "bottom", "I")));
                    ok = !jniFailed(env);
                    env->DeleteLocalRef(rc);
                    env->DeleteLocalRef(r);
                }
                env->DeleteLocalRef(insetsCls);
            }
            if (typeCls)
                env->DeleteLocalRef(typeCls);
            jniFailed(env);
        }
        else
        {
            // API 29: system window insets plus the cutout's safe insets
            out.left = static_cast<float>(callIntMethod(env, insets, "getSystemWindowInsetLeft"));
            out.top = static_cast<float>(callIntMethod(env, insets, "getSystemWindowInsetTop"));
            out.right = static_cast<float>(callIntMethod(env, insets, "getSystemWindowInsetRight"));
            out.bottom =
                static_cast<float>(callIntMethod(env, insets, "getSystemWindowInsetBottom"));
            jobject cut =
                callObjectMethod(env, insets, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
            if (cut)
            {
                out.left = std::max(out.left, (float)callIntMethod(env, cut, "getSafeInsetLeft"));
                out.top = std::max(out.top, (float)callIntMethod(env, cut, "getSafeInsetTop"));
                out.right =
                    std::max(out.right, (float)callIntMethod(env, cut, "getSafeInsetRight"));
                out.bottom =
                    std::max(out.bottom, (float)callIntMethod(env, cut, "getSafeInsetBottom"));
                env->DeleteLocalRef(cut);
            }
            ok = true;
        }
        env->DeleteLocalRef(insets);
    }
    if (decor)
        env->DeleteLocalRef(decor);
    if (window)
        env->DeleteLocalRef(window);
    jniFailed(env);
    vm->DetachCurrentThread();
    out.valid = ok;
    return ok;
}

// Retries a pending insets query (called once per frame); passes the result to CADApp
static void updateSafeInsets(android_app* app)
{
    if (!g_insetsPending || !g_cadApp)
        return;
    app::CADApp::SafeInsets insets;
    int decorW = 0;
    int decorH = 0;
    if (querySafeInsets(app, insets, &decorW, &decorH))
    {
        const bool changed = !g_safeInsets.valid || insets.left != g_safeInsets.left ||
                             insets.top != g_safeInsets.top || insets.right != g_safeInsets.right ||
                             insets.bottom != g_safeInsets.bottom;
        g_insetsPending = false;
        g_safeInsets = insets;
        g_cadApp->setSafeInsets(insets);
        if (!g_insetsSizeLogged && app->window)
        {
            // The surface must cover the decor view for the insets to apply to it directly
            g_insetsSizeLogged = true;
            LOGI("Insets: surface %dx%d, decor view %dx%d", ANativeWindow_getWidth(app->window),
                 ANativeWindow_getHeight(app->window), decorW, decorH);
        }
        if (changed)
            LOGI("Insets: left=%.0f top=%.0f right=%.0f bottom=%.0f (after %d attempts)",
                 insets.left, insets.top, insets.right, insets.bottom, g_insetsAttempts + 1);
        g_insetsAttempts = 0;
    }
    else if (++g_insetsAttempts >= 240)
    {
        g_insetsPending = false;
        g_insetsAttempts = 0;
        LOGE("Insets: JNI query failed; keeping fixed fallback margins");
    }
}

static void requestSafeInsets()
{
    g_insetsPending = true;
    g_insetsAttempts = 0;
}

// dp -> px factor from the current configuration (density / 160); 2.6 if unknown
static float densityScale(android_app* app)
{
    int32_t density = app && app->config ? AConfiguration_getDensity(app->config) : 0;
    if (density <= 0 || density == ACONFIGURATION_DENSITY_ANY ||
        density == ACONFIGURATION_DENSITY_NONE)
        return 2.6f;
    return static_cast<float>(density) / 160.0f;
}

static void requestAppExit(android_app* app, ExitMode mode)
{
    if (!g_exitRequested && app && app->activity)
    {
        if (mode == ExitMode::ClearSession)
        {
            g_clearingSession = true;
            g_session.reset();
            std::string path = autosavePath(app);
            if (!path.empty())
            {
                std::remove(path.c_str());
                std::remove((path + ".tmp").c_str());
            }
            LOGI("Exit: session cleared");
        }
        else
        {
            autosaveIfRunning(app);
        }
        LOGI("Requesting NativeActivity finish...");
        g_exitRequested = true;
        ANativeActivity_finish(app->activity);
    }
}

static void handleCmd(android_app* app, int32_t cmd)
{
    LOGI("APP_CMD: %d  window=%p", cmd, (void*)app->window);

    switch (cmd)
    {
    case APP_CMD_INIT_WINDOW:
    {
        if (!app->window)
        {
            LOGE("APP_CMD_INIT_WINDOW: no window");
            break;
        }
        LOGI("Window size: %dx%d", ANativeWindow_getWidth(app->window),
             ANativeWindow_getHeight(app->window));

        rendering::Pipeline::setAssetManager(app->activity->assetManager);
        g_clearingSession = false;  // process reused after a ClearSession exit: start normally

        try
        {
            g_exitRequested = false;
            app::UiConfig ui;
            ui.densityScale = densityScale(app);
            if (app->activity && app->activity->internalDataPath)
                ui.dataDir = app->activity->internalDataPath;
            LOGI("Density scale %.3f", ui.densityScale);
            g_cadApp = std::make_unique<app::CADApp>(app->window, ui);
            g_cadApp->setExitCallback(
                [app](bool clearSession) {
                    requestAppExit(app,
                                   clearSession ? ExitMode::ClearSession : ExitMode::KeepSession);
                });
            if (app->activity && app->activity->internalDataPath)
            {
                std::string stlPath =
                    std::string(app->activity->internalDataPath) + "/part_export.stl";
                g_cadApp->setExportPath(stlPath);
                LOGI("Set STL export path: %s", stlPath.c_str());
            }
            if (g_safeInsets.valid)
                g_cadApp->setSafeInsets(g_safeInsets);  // until the refresh below lands
            requestSafeInsets();
            LOGI("CADApp created successfully");
        }
        catch (const std::exception& e)
        {
            LOGE("Failed to create CADApp: %s", e.what());
            requestAppExit(app, ExitMode::KeepSession);
        }

        if (g_cadApp)
        {
            try
            {
                std::string path = autosavePath(app);
                if (g_session)
                {
                    g_cadApp->importSession(*g_session);
                    g_session.reset();
                    LOGI("Session restored from memory");
                }
                else if (!path.empty() && std::filesystem::exists(path))
                {
                    // loadWorkspaceFile() renames the project after the file; keep the
                    // user's project name instead of "autosave"
                    std::string projectName = g_cadApp->getCustomFileName();
                    if (g_cadApp->loadWorkspaceFile(path))
                    {
                        g_cadApp->setCustomFileName(projectName.c_str());
                        g_cadApp->markDirty();  // never saved by the user
                        LOGI("Session restored from autosave");
                    }
                    else
                    {
                        LOGE("Autosave %s could not be loaded; using default scene",
                             path.c_str());
                    }
                }
            }
            catch (const std::exception& e)
            {
                LOGE("Session restore failed: %s", e.what());
            }
        }
        break;
    }

    case APP_CMD_TERM_WINDOW:
    {
        LOGI("APP_CMD_TERM_WINDOW — saving session and destroying CADApp");
        if (g_cadApp)
            g_cadApp->saveUiLayout();  // also on an explicit exit: layout is a preference
        if (g_cadApp && !g_clearingSession)
        {
            autosaveIfRunning(app);
            g_session = g_cadApp->exportSession();
        }
        g_cadApp.reset();
        break;
    }

    case APP_CMD_PAUSE:
        if (g_cadApp)
            g_cadApp->saveUiLayout();
        autosaveIfRunning(app);
        break;

    case APP_CMD_SAVE_STATE:
    case APP_CMD_STOP:
    {
        autosaveIfRunning(app);
        break;
    }

    case APP_CMD_CONFIG_CHANGED:
    {
        // app->config is refreshed by the glue before this command
        float scale = densityScale(app);
        LOGI("APP_CMD_CONFIG_CHANGED: density scale %.3f", scale);
        if (g_cadApp)
            g_cadApp->setDensityScale(scale);
        requestSafeInsets();
        break;
    }

    case APP_CMD_CONTENT_RECT_CHANGED:
    {
        requestSafeInsets();
        break;
    }

    case APP_CMD_WINDOW_RESIZED:
    {
        LOGI("APP_CMD_WINDOW_RESIZED  window=%p  size=%dx%d", (void*)app->window,
             ANativeWindow_getWidth(app->window), ANativeWindow_getHeight(app->window));
        requestSafeInsets();
        if (g_cadApp && app->window)
        {
            int32_t w = ANativeWindow_getWidth(app->window);
            int32_t h = ANativeWindow_getHeight(app->window);
            LOGI("onWindowResized entry: %dx%d  vkCtx=%p swap=%p", w, h,
                 (void*)g_cadApp->getVkContextPtr(), (void*)g_cadApp->getSwapchainPtr());
            try
            {
                g_cadApp->onWindowResized(app->window, w, h);
                LOGI("onWindowResized exit: OK  swapchain=%dx%d", g_cadApp->getSwapchainExtentW(),
                     g_cadApp->getSwapchainExtentH());
            }
            catch (const std::exception& e)
            {
                LOGE("onWindowResized EXCEPTION: %s", e.what());
            }
            LOGI("onWindowResized FINISHED  vkCtx=%p swap=%p", (void*)g_cadApp->getVkContextPtr(),
                 (void*)g_cadApp->getSwapchainPtr());
        }
        break;
    }

    case APP_CMD_DESTROY:
    {
        LOGI("APP_CMD_DESTROY — shutting down");
        autosaveIfRunning(app);
        g_cadApp.reset();
        break;
    }

    default:
        break;
    }
}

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
        if (!w->Active || w->Hidden || w->IsFallbackWindow ||
            (w->Flags & ImGuiWindowFlags_NoInputs))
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

static void releaseImGuiPointer()
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseButtonEvent(0, false);
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
}

// Feed one event of a canvas-owned gesture to CADApp. On POINTER_UP the lifting pointer is skipped,
// so x0/y0 is a finger that stays down and the camera does not jump on the next MOVE.
static void forwardToCanvas(AInputEvent* event, int32_t action, size_t actionIndex)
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
    g_cadApp->onTouchEvent(action, static_cast<int32_t>(count), x0, y0, x1, y1);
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
            releaseImGuiPointer();
            g_uiPointerId = -1;  // remaining fingers are ignored for the rest of this gesture
        }
        break;
    default:  // POINTER_DOWN: extra fingers don't drive the UI
        break;
    }
}

static int32_t handleInput(android_app* app, AInputEvent* event)
{
    const bool hasImGui = ImGui::GetCurrentContext() != nullptr;
    int32_t eventType = AInputEvent_getType(event);
    if (eventType == AINPUT_EVENT_TYPE_KEY)
    {
        if (AKeyEvent_getKeyCode(event) == AKEYCODE_BACK)
        {
            if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP)
            {
                // Closes the top popup or opens the exit flow; only exits directly if there is
                // no CADApp to ask
                if (!(g_cadApp && g_cadApp->handleBackPressed()))
                {
                    LOGI("Back button pressed with no app — exiting");
                    requestAppExit(app, ExitMode::KeepSession);
                }
            }
            return 1;
        }
    }

    if (eventType != AINPUT_EVENT_TYPE_MOTION)
    {
        if (hasImGui)
            ImGui_ImplAndroid_HandleInputEvent(event);
        return 0;
    }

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
        if (owner == GestureOwner::Canvas && g_cadApp)
            forwardToCanvas(event, action, actionIndex);
        return 1;
    }

    if (owner == GestureOwner::UI)
    {
        if (hasImGui)
            forwardToImGui(event, action, actionIndex);
    }
    else if (owner == GestureOwner::Canvas)
    {
        if (g_cadApp)
            forwardToCanvas(event, action, actionIndex);
    }
    // owner == None: a stray event without a DOWN we saw (e.g. gesture began before the window
    // existed) is dropped.
    return 1;
}

extern "C" __attribute__((visibility("default"))) void android_main(struct android_app* state)
{
    __android_log_print(ANDROID_LOG_INFO, "MobileCAD", "android_main ENTERED");

    state->onAppCmd = handleCmd;
    state->onInputEvent = handleInput;

    while (!state->destroyRequested)
    {
        int ident, events;
        android_poll_source* source = nullptr;

        // Block before first frame (no window yet) or after exit requested; poll at 0 ms while
        // rendering
        int timeoutMs = (g_cadApp && !g_exitRequested) ? 0 : -1;
        ident = ALooper_pollOnce(timeoutMs, nullptr, &events, reinterpret_cast<void**>(&source));

        if (ident >= 0 && source)
        {
            source->process(state, source);
        }

        updateSafeInsets(state);

        if (g_cadApp && !g_exitRequested)
        {
            if (!g_cadApp->drawFrame())
            {
                // vkQueueSubmit or vkQueuePresentKHR returned an error
                LOGE("drawFrame: fatal error — requesting app exit");
                requestAppExit(state, ExitMode::KeepSession);
            }
            else
            {
                g_drawCount++;
            }
        }
    }

    g_cadApp.reset();
    LOGI("android_main EXITING  (drawFrame ran %u times)", g_drawCount);
}

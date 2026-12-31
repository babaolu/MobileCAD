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
#include "platform/AndroidInsets.h"
#include "platform/FilePicker.h"
#include "platform/TouchRouter.h"
#include "platform/WebPage.h"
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
            platform::discardPickedFiles();
            std::string path = autosavePath(app);
            if (!path.empty())
            {
                std::remove(path.c_str());
                std::remove((path + ".tmp").c_str());
                std::remove(app::CADApp::projectRecordPath(path).c_str());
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
            g_cadApp->setOpenFileCallback([app]() { platform::openFilePicker(app); });
            g_cadApp->setOpenWebPageCallback([app](const char* url)
                                             { return platform::openWebPage(app, url); });
            if (app->activity && app->activity->internalDataPath)
            {
                std::string stlPath =
                    std::string(app->activity->internalDataPath) + "/part_export.stl";
                g_cadApp->setExportPath(stlPath);
                LOGI("Set STL export path: %s", stlPath.c_str());
            }
            if (platform::lastSafeInsets().valid)
                g_cadApp->setSafeInsets(
                    platform::lastSafeInsets());  // until the refresh below lands
            platform::requestSafeInsets();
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
                    if (g_cadApp->loadScene(path))
                    {
                        g_cadApp->restoreProjectRecord(path);
                        g_cadApp->markDirty();  // never saved by the user
                        LOGI("Session restored from autosave");
                    }
                    else
                    {
                        LOGE("Autosave %s could not be loaded; using default scene", path.c_str());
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
            g_cadApp->cancelJob();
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
        platform::requestSafeInsets();
        break;
    }

    case APP_CMD_CONTENT_RECT_CHANGED:
    {
        platform::requestSafeInsets();
        break;
    }

    case APP_CMD_WINDOW_RESIZED:
    {
        LOGI("APP_CMD_WINDOW_RESIZED  window=%p  size=%dx%d", (void*)app->window,
             ANativeWindow_getWidth(app->window), ANativeWindow_getHeight(app->window));
        platform::requestSafeInsets();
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

    return platform::routeMotionEvent(event, g_cadApp.get());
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

        platform::updateSafeInsets(state, g_cadApp.get());

        if (g_cadApp && !g_exitRequested)
        {
            // APP_CMD_INIT_WINDOW has restored the session by now. A file waits while a popup is
            // open.
            platform::PickedFile picked;
            if (!g_cadApp->hasOpenPopup() && platform::takePickedFile(picked))
                g_cadApp->openPickedFile(picked.path, picked.displayName, picked.error);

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

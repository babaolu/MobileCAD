#include "platform/AndroidInsets.h"

#include <android/configuration.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace platform
{

// System-bar + display-cutout insets (px), queried through JNI. getRootWindowInsets() is null
// until the decor view is attached, so a pending query is retried on later frames.
static app::CADApp::SafeInsets g_safeInsets;
static bool g_insetsPending = false;
static int g_insetsAttempts = 0;
static bool g_insetsSizeLogged = false;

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
    jobject window =
        callObjectMethod(env, app->activity->clazz, "getWindow", "()Landroid/view/Window;");
    jobject decor =
        window ? callObjectMethod(env, window, "getDecorView", "()Landroid/view/View;") : nullptr;
    jobject insets =
        decor ? callObjectMethod(env, decor, "getRootWindowInsets", "()Landroid/view/WindowInsets;")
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
                jmethodID getInsets =
                    env->GetMethodID(insetsCls, "getInsets", "(I)Landroid/graphics/Insets;");
                jobject r = (!jniFailed(env) && getInsets)
                                ? env->CallObjectMethod(insets, getInsets, mask)
                                : nullptr;
                if (!jniFailed(env) && r)
                {
                    jclass rc = env->GetObjectClass(r);
                    out.left =
                        static_cast<float>(env->GetIntField(r, env->GetFieldID(rc, "left", "I")));
                    out.top =
                        static_cast<float>(env->GetIntField(r, env->GetFieldID(rc, "top", "I")));
                    out.right =
                        static_cast<float>(env->GetIntField(r, env->GetFieldID(rc, "right", "I")));
                    out.bottom =
                        static_cast<float>(env->GetIntField(r, env->GetFieldID(rc, "bottom", "I")));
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
void updateSafeInsets(android_app* app, app::CADApp* cadApp)
{
    if (!g_insetsPending || !cadApp)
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
        cadApp->setSafeInsets(insets);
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

void requestSafeInsets()
{
    g_insetsPending = true;
    g_insetsAttempts = 0;
}

const app::CADApp::SafeInsets& lastSafeInsets()
{
    return g_safeInsets;
}

}  // namespace platform

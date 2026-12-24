#include "platform/FilePicker.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <cstdio>
#include <deque>
#include <mutex>
#include <utility>

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace platform
{

// Filled by Java threads, drained by the render thread
static std::mutex g_mutex;
static std::deque<PickedFile> g_picked;
static bool g_discard = false;  // set by an explicit exit until the picker is opened again

static void pushError(const char* message)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_picked.push_back({"", "", message});
}

void openFilePicker(android_app* app)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_discard = false;
    }
    JNIEnv* env = nullptr;
    if (!app || !app->activity || app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
    {
        LOGE("picker: no JNI environment");
        pushError("Can't open the file picker.");
        return;
    }
    jobject activity = app->activity->clazz;
    jclass cls = env->GetObjectClass(activity);
    jmethodID open = env->GetMethodID(cls, "openFilePicker", "()V");
    if (open)
        env->CallVoidMethod(activity, open);
    const bool failed = env->ExceptionCheck();
    env->ExceptionClear();
    env->DeleteLocalRef(cls);
    app->activity->vm->DetachCurrentThread();
    if (failed)
    {
        LOGE("picker: openFilePicker() failed");
        pushError("Can't open the file picker.");
    }
}

bool takePickedFile(PickedFile& out)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_picked.empty())
        return false;
    out = std::move(g_picked.front());
    g_picked.pop_front();
    return true;
}

void discardPickedFiles()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_discard = true;
    for (const auto& file : g_picked)
    {
        if (!file.path.empty())
            std::remove(file.path.c_str());
    }
    g_picked.clear();
}

}  // namespace platform

static std::string toString(JNIEnv* env, jstring s)
{
    if (!s)
        return {};
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string result = chars ? chars : "";
    if (chars)
        env->ReleaseStringUTFChars(s, chars);
    return result;
}

// Any Java thread
extern "C" JNIEXPORT void JNICALL Java_com_mobilecad_MainActivity_nativeFilePicked(
    JNIEnv* env, jclass, jstring path, jstring displayName, jstring error)
{
    platform::PickedFile file{toString(env, path), toString(env, displayName),
                              toString(env, error)};
    LOGI("picker: result %s %s", file.displayName.c_str(), file.error.c_str());
    std::lock_guard<std::mutex> lock(platform::g_mutex);
    if (platform::g_discard)
    {
        if (!file.path.empty())
            std::remove(file.path.c_str());
        return;
    }
    platform::g_picked.push_back(std::move(file));
}

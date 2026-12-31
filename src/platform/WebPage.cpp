#include "platform/WebPage.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

namespace platform
{

bool openWebPage(android_app* app, const char* url)
{
    JNIEnv* env = nullptr;
    if (!app || !app->activity || app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
        return false;
    jobject activity = app->activity->clazz;
    jclass cls = env->GetObjectClass(activity);
    jmethodID open = env->GetMethodID(cls, "openWebPage", "(Ljava/lang/String;)Z");
    jstring address = open ? env->NewStringUTF(url) : nullptr;
    bool opened = address && env->CallBooleanMethod(activity, open, address) == JNI_TRUE;
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        opened = false;
    }
    if (address)
        env->DeleteLocalRef(address);
    env->DeleteLocalRef(cls);
    app->activity->vm->DetachCurrentThread();
    __android_log_print(ANDROID_LOG_INFO, "MobileCAD", "web page: %s %s", url,
                        opened ? "opened" : "can't be opened");
    return opened;
}

}  // namespace platform

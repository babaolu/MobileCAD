#pragma once

// Stands in for the NDK header: messages go to stderr when MOBILECAD_TEST_LOG is set
enum
{
    ANDROID_LOG_INFO = 4,
    ANDROID_LOG_WARN = 5,
    ANDROID_LOG_ERROR = 6
};
int __android_log_print(int priority, const char* tag, const char* format, ...);

#!/usr/bin/env bash
# GitHub Actions only: install the NDK, platform and build-tools that releases are built with, and tell
# the later steps where they are. Build-tools older than 35 can't align an APK to 16 KB pages.
set -euo pipefail

ndk=27.1.12297006
platform=android-36
build_tools=36.0.0
# "yes" ends with a broken pipe once sdkmanager is done; only sdkmanager's own result counts
{ yes || true; } 2>/dev/null | "${ANDROID_HOME}/cmdline-tools/latest/bin/sdkmanager" \
    "ndk;${ndk}" "platforms;${platform}" "build-tools;${build_tools}" >/dev/null
{
    echo "ANDROID_NDK_HOME=${ANDROID_HOME}/ndk/${ndk}"
    echo "ANDROID_JAR=${ANDROID_HOME}/platforms/${platform}/android.jar"
    echo "BUILD_TOOLS_DIR=${ANDROID_HOME}/build-tools/${build_tools}"
} >> "${GITHUB_ENV}"

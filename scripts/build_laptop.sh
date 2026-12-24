#!/usr/bin/env bash
# Laptop (x86_64 Linux) build: CI-style NDK cross build + package + 16 KB align + sign.
#   scripts/build_laptop.sh [--install]
# --install presses HOME in the running app first (so it autosaves), then `adb install -r` and
# launches it. Set ANDROID_SERIAL when more than one device is attached.
#
# Environment (defaults in brackets):
#   ANDROID_HOME        [$HOME/Android/Sdk]
#   ANDROID_NDK_HOME    [newest $ANDROID_HOME/ndk/*]
#   BUILD_TOOLS_DIR     [newest $ANDROID_HOME/build-tools/*]
#   ANDROID_JAR         [newest $ANDROID_HOME/platforms/*/android.jar]
#   MOBILECAD_KEYSTORE  [<repo>/debug.keystore] — never generated here (see AGENTS.md "Signing")
#   BUILD_TYPE          [Debug]
#   MOBILECAD_JOBS      [2] parallel compile jobs (8 ran a 7 GB laptop out of memory)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT_DIR}"

INSTALL=0
for arg in "$@"; do
    case "${arg}" in
    --install) INSTALL=1 ;;
    -h | --help)
        sed -n '2,14p' "$0"
        exit 0
        ;;
    *)
        echo "build_laptop: unknown argument: ${arg}" >&2
        exit 2
        ;;
    esac
done

die()
{
    echo "build_laptop: ERROR: $*" >&2
    exit 1
}

newest()
{
    # newest entry of a glob (version-sorted), or empty
    # shellcheck disable=SC2012
    ls -d "$@" 2>/dev/null | sort -V | tail -n 1
}

KEYSTORE="${MOBILECAD_KEYSTORE:-${ROOT_DIR}/debug.keystore}"
[ -f "${KEYSTORE}" ] || die "signing key not found: ${KEYSTORE}
  Use the canonical debug.keystore (set MOBILECAD_KEYSTORE or place it at the repo root).
  This script never generates a key: an APK signed with a different key cannot be installed
  over the existing app without an uninstall, which wipes its data (AGENTS.md \"Signing\")."

ANDROID_HOME="${ANDROID_HOME:-${HOME}/Android/Sdk}"
ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-$(newest "${ANDROID_HOME}"/ndk/*)}"
BUILD_TOOLS_DIR="${BUILD_TOOLS_DIR:-$(newest "${ANDROID_HOME}"/build-tools/*)}"
ANDROID_JAR="${ANDROID_JAR:-$(newest "${ANDROID_HOME}"/platforms/*/android.jar)}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"
[ -d "${ANDROID_NDK_HOME}" ] || die "NDK not found (set ANDROID_NDK_HOME)"
[ -x "${BUILD_TOOLS_DIR}/aapt2" ] || die "build-tools not found (set BUILD_TOOLS_DIR)"
[ -f "${ANDROID_JAR}" ] || die "android.jar not found (set ANDROID_JAR)"
export ANDROID_NDK_HOME
NDK_PRE="${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64"

echo "=== MobileCAD laptop build ==="
echo "NDK:         ${ANDROID_NDK_HOME}"
echo "Build-tools: ${BUILD_TOOLS_DIR}"
echo "android.jar: ${ANDROID_JAR}"
echo "Keystore:    ${KEYSTORE}"

# 1. Pinned dependencies (scripts/deps.lock)
"${SCRIPT_DIR}/fetch_deps.sh"

# 2. Native library (configured like .github/workflows/release.yml)
if [ ! -f build/build.ninja ]; then
    cmake -S ndk-build -B build \
        -DCMAKE_TOOLCHAIN_FILE="${ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a \
        -DANDROID_PLATFORM=android-34 \
        -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
        -G Ninja
fi
ninja -C build -j "${MOBILECAD_JOBS:-2}"

# 3. 16 KB-aligned libc++_shared.so (cached)
LIBCXX=build/mcad-tmp/libc++_shared.so
if [ ! -f "${LIBCXX}" ]; then
    mkdir -p build/mcad-tmp
    CLANG_DIR="$(newest "${NDK_PRE}"/lib/clang/*)"
    "${NDK_PRE}/bin/clang++" -shared --target=aarch64-linux-android34 -nostdlib++ \
        -Wl,-z,max-page-size=16384 -Wl,-soname,libc++_shared.so \
        -Wl,--whole-archive \
        "${NDK_PRE}/sysroot/usr/lib/aarch64-linux-android/libc++_static.a" \
        "${NDK_PRE}/sysroot/usr/lib/aarch64-linux-android/libc++abi.a" \
        -Wl,--no-whole-archive -rtlib=compiler-rt -unwindlib=libunwind \
        -resource-dir="${CLANG_DIR}" -L"${CLANG_DIR}/lib/linux/aarch64" \
        -L"${NDK_PRE}/sysroot/usr/lib/aarch64-linux-android/34" -lc -lm -ldl \
        -o "${LIBCXX}"
fi

# 4. classes.dex: MainActivity (the file picker) and the generated stubs
rm -rf build/mcad-tmp/java build/mcad-tmp/classes build/mcad-tmp/dex
mkdir -p build/mcad-tmp/java build/mcad-tmp/classes build/mcad-tmp/dex
echo 'package com.mobilecad; public class R {}' > build/mcad-tmp/java/R.java
echo 'package com.mobilecad; public class BuildConfig {}' > build/mcad-tmp/java/BuildConfig.java
javac -Xlint:-options -source 8 -target 8 -bootclasspath "${ANDROID_JAR}" \
    -d build/mcad-tmp/classes build/mcad-tmp/java/*.java java/com/mobilecad/*.java
"${BUILD_TOOLS_DIR}/d8" --lib "${ANDROID_JAR}" --output build/mcad-tmp/dex \
    build/mcad-tmp/classes/com/mobilecad/*.class

# 5. Package (shaders: the precompiled assets/shaders/*.spv, as in CI)
rm -rf staging && mkdir -p staging/lib/arm64-v8a staging/assets
cp ndk-build/AndroidManifest.xml staging/AndroidManifest.xml
cp build/libmobilecad.so "${LIBCXX}" staging/lib/arm64-v8a/
cp -r assets/* staging/assets/
cp build/mcad-tmp/dex/classes.dex staging/
rm -f mobilecad-base.apk mobilecad-aligned.apk
"${BUILD_TOOLS_DIR}/aapt2" link -I "${ANDROID_JAR}" --manifest staging/AndroidManifest.xml \
    -A staging/assets -o mobilecad-base.apk
(cd staging && zip -qur ../mobilecad-base.apk classes.dex)
(cd staging && zip -q -0 -ur ../mobilecad-base.apk lib/arm64-v8a/)
"${BUILD_TOOLS_DIR}/zipalign" -f -P 16 4 mobilecad-base.apk mobilecad-aligned.apk

# 6. Sign with the canonical debug key
"${BUILD_TOOLS_DIR}/apksigner" sign --ks "${KEYSTORE}" --ks-pass pass:android \
    --key-pass pass:android --ks-key-alias androiddebugkey mobilecad-aligned.apk
"${BUILD_TOOLS_DIR}/apksigner" verify mobilecad-aligned.apk
echo "=== APK: ${ROOT_DIR}/mobilecad-aligned.apk ==="

# 7. Optional install: HOME first so the running app autosaves before it is replaced
if [ "${INSTALL}" -eq 1 ]; then
    command -v adb >/dev/null || die "adb not found"
    adb shell input keyevent 3
    sleep 2
    adb install -r mobilecad-aligned.apk
    adb shell am start -n com.mobilecad/.MainActivity
fi

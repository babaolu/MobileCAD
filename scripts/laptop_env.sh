# shellcheck shell=bash
# Sourced by build_laptop.sh and build_release.sh: finds the SDK tools on x86_64 Linux (laptop or CI) and
# defines build_native. Override with ANDROID_HOME, ANDROID_NDK_HOME, BUILD_TOOLS_DIR or ANDROID_JAR.

die()
{
    echo "$(basename "$0" .sh): ERROR: $*" >&2
    exit 1
}

newest()
{
    # newest entry of a glob (version-sorted), or empty
    # shellcheck disable=SC2012
    ls -d "$@" 2>/dev/null | sort -V | tail -n 1
}

ANDROID_HOME="${ANDROID_HOME:-${HOME}/Android/Sdk}"
ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-$(newest "${ANDROID_HOME}"/ndk/*)}"
BUILD_TOOLS_DIR="${BUILD_TOOLS_DIR:-$(newest "${ANDROID_HOME}"/build-tools/*)}"
ANDROID_JAR="${ANDROID_JAR:-$(newest "${ANDROID_HOME}"/platforms/*/android.jar)}"
[ -d "${ANDROID_NDK_HOME}" ] || die "NDK not found (set ANDROID_NDK_HOME)"
[ -x "${BUILD_TOOLS_DIR}/aapt2" ] || die "build-tools not found (set BUILD_TOOLS_DIR)"
[ -f "${ANDROID_JAR}" ] || die "android.jar not found (set ANDROID_JAR)"
NDK_BIN="${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64/bin"
AAPT2="${BUILD_TOOLS_DIR}/aapt2"
ZIPALIGN="${BUILD_TOOLS_DIR}/zipalign"
APKSIGNER="${BUILD_TOOLS_DIR}/apksigner"
D8="${BUILD_TOOLS_DIR}/d8"
CLANGXX="${NDK_BIN}/clang++"
LLVM_STRIP="${NDK_BIN}/llvm-strip"
READELF="${NDK_BIN}/llvm-readelf"
export ANDROID_NDK_HOME ANDROID_JAR AAPT2 ZIPALIGN APKSIGNER D8 CLANGXX LLVM_STRIP READELF

echo "NDK:         ${ANDROID_NDK_HOME}"
echo "Build-tools: ${BUILD_TOOLS_DIR}"
echo "android.jar: ${ANDROID_JAR}"

# build_native <build dir> <CMake build type>
build_native()
{
    if [ ! -f "$1/build.ninja" ]; then
        cmake -S ndk-build -B "$1" \
            -DCMAKE_TOOLCHAIN_FILE="${ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" \
            -DANDROID_ABI=arm64-v8a \
            -DANDROID_PLATFORM=android-34 \
            -DCMAKE_BUILD_TYPE="$2" \
            -DMOBILECAD_UI_PROBE="${MOBILECAD_UI_PROBE:-OFF}" \
            -G Ninja
    fi
    ninja -C "$1" -j "${MOBILECAD_JOBS:-2}"
}

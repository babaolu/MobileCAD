#!/usr/bin/env bash
# Termux build of the DEV app: "MobileCAD Dev", com.mobilecad.dev, debuggable. It installs beside the
# released app and has its own scene and settings. Releases are built on the laptop: scripts/release.sh.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT_DIR}"

# 1. Environment & Tools
export ANDROID_JAR="${ANDROID_JAR:-/data/data/com.termux/files/home/android-sdk/platforms/android-34/android.jar}"
export ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-/data/data/com.termux/files/home/android-sdk/ndk/26.1.10909125}"
BUILD_TOOLS_DIR="${BUILD_TOOLS_DIR:-/data/data/com.termux/files/home/android-sdk/build-tools/34.0.0}"
D8="${BUILD_TOOLS_DIR}/d8"
TOOLCHAIN="${TOOLCHAIN:-$HOME/AI/arm64-ndk/arm64-android.toolchain.cmake}"
# Debug signing key: must be the same file on every machine (see AGENTS.md "Signing")
KEYSTORE="${MOBILECAD_KEYSTORE:-${ROOT_DIR}/debug.keystore}"

if [ ! -f "${ANDROID_JAR}" ]; then
    echo "ERROR: ANDROID_JAR not found at ${ANDROID_JAR}" >&2
    exit 1
fi
if [ ! -d "${ANDROID_NDK_HOME}" ]; then
    echo "ERROR: ANDROID_NDK_HOME not found at ${ANDROID_NDK_HOME}" >&2
    exit 1
fi

echo "=== MobileCAD Build Pipeline ==="
echo "Project Root: ${ROOT_DIR}"
echo "Android JAR:  ${ANDROID_JAR}"
echo "Android NDK:  ${ANDROID_NDK_HOME}"

# Fetch pinned external dependencies (versions in scripts/deps.lock)
echo "--- Fetching pinned dependencies ---"
bash "${SCRIPT_DIR}/fetch_deps.sh"

# 2. Compile Shaders

echo "--- Compiling shaders ---"
bash "${SCRIPT_DIR}/compile_shaders.sh"


# 3. Native C++ Build (16 KB aligned)
echo "--- Building libmobilecad.so (Ninja) ---"
cmake -S ndk-build -B build \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" \
    -DCMAKE_BUILD_TYPE=Debug -G Ninja
ninja -C build

# 4. Package the dev app: com.mobilecad.dev, "MobileCAD Dev", debuggable
echo "--- Packaging APK ---"
export D8
bash "${SCRIPT_DIR}/package_apk.sh" dev build mobilecad-dev.apk

# Ensure debug keystore exists
if [ ! -f "${KEYSTORE}" ]; then
    echo "--- Creating ${KEYSTORE} ---"
    keytool -genkey -v -keystore "${KEYSTORE}" -storepass android -alias androiddebugkey \
      -keypass android -keyalg RSA -keysize 2048 -validity 10000 \
      -dname "CN=Android Debug,O=Android,C=US"
fi

echo "--- Signing APK ---"
apksigner sign --ks "${KEYSTORE}" --ks-pass pass:android --key-pass pass:android \
  --ks-key-alias androiddebugkey mobilecad-dev.apk
apksigner verify mobilecad-dev.apk

echo "=== Build Successful: $(pwd)/mobilecad-dev.apk ==="

# 5. Optional Auto-Install if device connected
if command -v adb &>/dev/null && adb devices | grep -E "device$" >/dev/null 2>&1; then
    DEVICE=$(adb devices | grep -E "device$" | head -n1 | awk '{print $1}')
    echo "--- Connected device found (${DEVICE}): Installing APK ---"
    adb -s "${DEVICE}" install -r mobilecad-dev.apk
    echo "--- Launching com.mobilecad.dev ---"
    ANDROID_SERIAL="${DEVICE}" bash "${SCRIPT_DIR}/on_phone.sh" "launch check" \
        bash -c 'adb shell "am force-stop com.mobilecad.dev; am start -n com.mobilecad.dev/com.mobilecad.MainActivity" && sleep 5'
fi

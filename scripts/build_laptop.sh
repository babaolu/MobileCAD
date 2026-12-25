#!/usr/bin/env bash
# Laptop (x86_64 Linux) build of the DEV app: "MobileCAD Dev", com.mobilecad.dev, debuggable. It installs
# beside the released app and has its own scene and settings. Releases: scripts/release.sh.
#   scripts/build_laptop.sh [--install]
# --install presses HOME first (so the running app autosaves), then `adb install -r` and launches it.
# Set ANDROID_SERIAL when more than one device is attached.
#
# Environment (defaults in brackets; SDK paths: see scripts/laptop_env.sh):
#   MOBILECAD_KEYSTORE  [<repo>/debug.keystore], never generated here (see AGENTS.md "Signing")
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
        sed -n '2,10p' "$0"
        exit 0
        ;;
    *)
        echo "build_laptop: unknown argument: ${arg}" >&2
        exit 2
        ;;
    esac
done

echo "=== MobileCAD Dev: laptop build ==="
# shellcheck source-path=SCRIPTDIR source=laptop_env.sh
. "${SCRIPT_DIR}/laptop_env.sh"

KEYSTORE="${MOBILECAD_KEYSTORE:-${ROOT_DIR}/debug.keystore}"
[ -f "${KEYSTORE}" ] || die "signing key not found: ${KEYSTORE}
  Use the canonical debug.keystore (set MOBILECAD_KEYSTORE or place it at the repo root).
  This script never generates a key: an APK signed with a different key cannot be installed
  over the existing app without an uninstall, which wipes its data (AGENTS.md \"Signing\")."

"${SCRIPT_DIR}/fetch_deps.sh"
build_native build Debug
"${SCRIPT_DIR}/package_apk.sh" dev build mobilecad-dev.apk
"${APKSIGNER}" sign --ks "${KEYSTORE}" --ks-pass pass:android \
    --key-pass pass:android --ks-key-alias androiddebugkey mobilecad-dev.apk
"${APKSIGNER}" verify mobilecad-dev.apk
echo "=== APK: ${ROOT_DIR}/mobilecad-dev.apk ==="

# HOME first so the running app autosaves before it is replaced
if [ "${INSTALL}" -eq 1 ]; then
    command -v adb >/dev/null || die "adb not found"
    adb shell input keyevent 3
    sleep 2
    adb install -r mobilecad-dev.apk
    adb shell am start -n com.mobilecad.dev/com.mobilecad.MainActivity
fi

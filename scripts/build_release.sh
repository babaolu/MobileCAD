#!/usr/bin/env bash
# Build the release variant from scratch, UNSIGNED: com.mobilecad, "MobileCAD", not debuggable, CMake
# Release, in its own folder build-release/. Then check it. Used by release.sh (which signs the result)
# and by the GitHub build check. Result: build-release/MobileCAD-unsigned.apk
# Environment: MOBILECAD_JOBS [2], and the SDK paths in scripts/laptop_env.sh.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT_DIR}"

echo "=== MobileCAD: release build (unsigned) ==="
# shellcheck source-path=SCRIPTDIR source=laptop_env.sh
. "${SCRIPT_DIR}/laptop_env.sh"
# shellcheck source-path=SCRIPTDIR source=version.env
. "${SCRIPT_DIR}/version.env"

grep -qF "version ${VERSION_NAME}" README.md || die "README.md doesn't mention version ${VERSION_NAME}"

"${SCRIPT_DIR}/fetch_deps.sh"
for dep in external/imgui external/manifold external/vulkan-headers; do
    [ -z "$(git -C "${dep}" status --porcelain)" ] || die "${dep} has local changes"
done

rm -rf "${ROOT_DIR:?}/build-release"
build_native build-release Release
"${SCRIPT_DIR}/package_apk.sh" release build-release build-release/MobileCAD-unsigned.apk --strip
"${SCRIPT_DIR}/check_release_apk.sh" build-release/MobileCAD-unsigned.apk

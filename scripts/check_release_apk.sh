#!/usr/bin/env bash
# Check that an APK is a correct release build: package, label, icon, version, not debuggable, 16 KB alignment.
#   scripts/check_release_apk.sh <apk>       (signed or not; the signature is checked by release.sh)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
apk="$1"
# shellcheck source-path=SCRIPTDIR source=laptop_env.sh
. "${SCRIPT_DIR}/laptop_env.sh" >/dev/null
# shellcheck source-path=SCRIPTDIR source=version.env
. "${SCRIPT_DIR}/version.env"

badging="$("${AAPT2}" dump badging "${apk}")"
expect()
{
    grep -qE "$1" <<< "${badging}" || die "wrong $2 in ${apk}"
}
expect "^package: name='com\.mobilecad' versionCode='${VERSION_CODE}' versionName='${VERSION_NAME//./\\.}' " \
    "package or version"
expect "^application-label:'MobileCAD'$" "label"
expect "^application: .* icon='[^']+'" "or missing application icon"
expect "^(minSdkVersion|sdkVersion):'${MIN_SDK}'" "minimum Android version"
! grep -q "application-debuggable" <<< "${badging}" || die "${apk} is debuggable"

"${ZIPALIGN}" -c -P 16 4 "${apk}" >/dev/null || die "${apk} is not aligned to 16 KB pages"
libs="$(mktemp -d)"
trap 'rm -rf "${libs:?}"' EXIT
unzip -q "${apk}" 'lib/*' -d "${libs}"
for lib in libmobilecad.so libc++_shared.so; do
    file="${libs}/lib/arm64-v8a/${lib}"
    [ -f "${file}" ] || die "${lib} is missing from ${apk}"
    segments="$("${READELF}" -lW "${file}" | awk '$1 == "LOAD" { print $NF }')"
    [ -n "${segments}" ] || die "${lib} has no LOAD segments"
    for align in ${segments}; do
        [ $((align)) -ge 16384 ] || die "${lib} is not aligned to 16 KB pages (${align})"
    done
done
echo "Checked: com.mobilecad ${VERSION_NAME} (${VERSION_CODE}), not debuggable, 16 KB aligned"

#!/usr/bin/env bash
# Package an already built libmobilecad.so into an aligned, UNSIGNED APK.
#   scripts/package_apk.sh dev|release <build dir> <output.apk> [--strip]
# dev:     com.mobilecad.dev, "MobileCAD Dev", debuggable
# release: com.mobilecad,     "MobileCAD",     not debuggable
# Each variant has its own icon colours; the shapes are in ndk-build/res.
# Version and SDK levels come from scripts/version.env. --strip leaves debug symbols out of the APK.
#
# Needs in the environment: ANDROID_JAR, ANDROID_NDK_HOME, and optionally AAPT2, ZIPALIGN, D8,
# CLANGXX, LLVM_STRIP (default: the ones on PATH).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

die()
{
    echo "package_apk: ERROR: $*" >&2
    exit 1
}

[ $# -ge 3 ] || { sed -n '2,11p' "$0"; exit 2; }
variant="$1"
[ -f "$2/libmobilecad.so" ] || die "no libmobilecad.so in $2"
build_dir="$(cd "$2" && pwd)"
out="$(realpath -m "$3")"
strip_symbols=0
[ "${4:-}" = "--strip" ] && strip_symbols=1

# shellcheck source-path=SCRIPTDIR source=version.env
. "${SCRIPT_DIR}/version.env"

declare -A icon
case "${variant}" in
dev)
    package=com.mobilecad.dev
    label="MobileCAD Dev"
    variant_flags=(--debug-mode)
    icon=([background]="#2A2D34" [top]="#F2B84B" [left]="#FFFFFF" [right]="#C9CDD6" [inside]="#14161A")
    ;;
release)
    package=com.mobilecad
    label="MobileCAD"
    variant_flags=()
    icon=([background]="#1D4ED8" [top]="#6C99FB" [left]="#FFFFFF" [right]="#BCD2FF" [inside]="#0F2C7A")
    ;;
*) die "unknown variant: ${variant} (dev or release)" ;;
esac

AAPT2="${AAPT2:-aapt2}"
ZIPALIGN="${ZIPALIGN:-zipalign}"
D8="${D8:-d8}"
CLANGXX="${CLANGXX:-clang++}"
ndk_pre="${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64"
sysroot_lib="${ndk_pre}/sysroot/usr/lib/aarch64-linux-android"
[ -f "${ANDROID_JAR}" ] || die "ANDROID_JAR not found: ${ANDROID_JAR}"

mkdir -p "${build_dir}/mcad-tmp"

# 1. 16 KB-aligned libc++_shared.so (cached)
libcxx="${build_dir}/mcad-tmp/libc++_shared.so"
if [ ! -f "${libcxx}" ]; then
    # shellcheck disable=SC2012
    clang_dir="$(ls -d "${ndk_pre}"/lib/clang/* | sort -V | tail -n 1)"
    "${CLANGXX}" -shared --target=aarch64-linux-android34 -nostdlib++ \
        -Wl,-z,max-page-size=16384 -Wl,-soname,libc++_shared.so \
        -Wl,--whole-archive "${sysroot_lib}/libc++_static.a" "${sysroot_lib}/libc++abi.a" \
        -Wl,--no-whole-archive -rtlib=compiler-rt -unwindlib=libunwind \
        -resource-dir="${clang_dir}" -L"${clang_dir}/lib/linux/aarch64" \
        -L"${sysroot_lib}/34" -lc -lm -ldl -o "${libcxx}.part"
    mv "${libcxx}.part" "${libcxx}"
fi

# 2. Work in a new folder each time, so nothing from an earlier run gets in
work="$(mktemp -d "${build_dir}/mcad-tmp/package.XXXXXX")"
trap 'rm -rf "${work:?}"' EXIT
staging="${work}/staging"
mkdir -p "${work}/java" "${work}/classes" "${work}/dex"
mkdir -p "${staging}/lib/arm64-v8a" "${staging}/assets" "${staging}/res/values"

# 3. classes.dex: MainActivity (the file picker) and the stubs Android expects
echo 'package com.mobilecad; public class R {}' > "${work}/java/R.java"
echo 'package com.mobilecad; public class BuildConfig {}' > "${work}/java/BuildConfig.java"
javac -Xlint:-options -source 8 -target 8 -bootclasspath "${ANDROID_JAR}" \
    -d "${work}/classes" "${work}"/java/*.java "${ROOT_DIR}"/java/com/mobilecad/*.java
bash "${D8}" --lib "${ANDROID_JAR}" --output "${work}/dex" "${work}"/classes/com/mobilecad/*.class

# 4. Contents. build_info.txt records what an APK was built from.
cp "${build_dir}/libmobilecad.so" "${libcxx}" "${staging}/lib/arm64-v8a/"
if [ "${strip_symbols}" -eq 1 ]; then
    "${LLVM_STRIP:-llvm-strip}" --strip-unneeded "${staging}"/lib/arm64-v8a/*.so
fi
cp -R "${ROOT_DIR}"/assets/* "${staging}/assets/"
cp "${work}/dex/classes.dex" "${staging}/"
commit="$(git -C "${ROOT_DIR}" rev-parse HEAD 2>/dev/null || echo unknown)"
[ -z "$(git -C "${ROOT_DIR}" status --porcelain 2>/dev/null)" ] || commit="${commit}-modified"
printf 'version=%s\ncommit=%s\nvariant=%s\n' "${VERSION_NAME}" "${commit}" "${variant}" \
    > "${staging}/assets/build_info.txt"
{
    printf '<resources>\n<string name="app_name">%s</string>\n' "${label}"
    for part in "${!icon[@]}"; do
        printf '<color name="icon_%s">%s</color>\n' "${part}" "${icon[${part}]}"
    done
    printf '</resources>\n'
} > "${staging}/res/values/strings.xml"

# 5. Package. Native libraries go in uncompressed, so that they can be page-aligned.
base="${work}/base.apk"
"${AAPT2}" compile -o "${work}" "${staging}/res/values/strings.xml"
"${AAPT2}" compile --dir "${ROOT_DIR}/ndk-build/res" -o "${work}/res.zip"
"${AAPT2}" link -I "${ANDROID_JAR}" --manifest "${ROOT_DIR}/ndk-build/AndroidManifest.xml" \
    --rename-manifest-package "${package}" "${variant_flags[@]}" \
    --version-code "${VERSION_CODE}" --version-name "${VERSION_NAME}" \
    --min-sdk-version "${MIN_SDK}" --target-sdk-version "${TARGET_SDK}" \
    -A "${staging}/assets" -o "${base}" "${work}/values_strings.arsc.flat" "${work}/res.zip"
(cd "${staging}" && zip -qur "${base}" classes.dex && zip -q -0 -ur "${base}" lib/arm64-v8a/)

# 6. Align. Build-tools before 35 can't align to 16 KB pages: good enough for a dev build, not a release.
mkdir -p "$(dirname "${out}")"
if ! "${ZIPALIGN}" -f -P 16 4 "${base}" "${out}" 2>/dev/null; then
    [ "${variant}" = dev ] || die "${ZIPALIGN} can't align to 16 KB pages (needs build-tools 35+)"
    "${ZIPALIGN}" -f -p 4 "${base}" "${out}"
    echo "package_apk: WARNING: aligned to 4 KB pages only"
fi
echo "Packaged ${label} (${package}) ${VERSION_NAME}: ${out}"

#!/usr/bin/env bash
# Sign a release APK, and check a signed one. Shared by scripts/release.sh (laptop) and the Release
# workflow on GitHub, so that every release passes the same checks.
#   scripts/sign_release.sh sign <unsigned.apk> <signed.apk>
#       Environment: KEYSTORE, the key file. apksigner asks for the password, unless
#       RELEASE_KEYSTORE_PASSWORD is set (only on GitHub).
#   scripts/sign_release.sh check <signed.apk> <commit>
#       One signer, not a debug key, the pinned certificate (scripts/release_cert.sha256), built from
#       that commit, and everything in check_release_apk.sh. Prints the certificate fingerprint last.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source-path=SCRIPTDIR source=laptop_env.sh
. "${SCRIPT_DIR}/laptop_env.sh" >/dev/null
PIN="${SCRIPT_DIR}/release_cert.sha256"

sign()
{
    local options=(--ks "${KEYSTORE}" --ks-key-alias mobilecad --v4-signing-enabled false)
    if [ -n "${RELEASE_KEYSTORE_PASSWORD:-}" ]; then
        # "env:" names the variable, so the password itself is never an argument
        "${APKSIGNER}" sign "${options[@]}" --ks-pass env:RELEASE_KEYSTORE_PASSWORD \
            --in "$1" --out "$2" </dev/null || die "signing failed"
    else
        [ "${GITHUB_ACTIONS:-}" != true ] || die "RELEASE_KEYSTORE_PASSWORD is not set"
        "${APKSIGNER}" sign "${options[@]}" --in "$1" --out "$2" || die "signing failed"
    fi
}

check()
{
    local certs fingerprint
    certs="$("${APKSIGNER}" verify --print-certs "$1" 2>/dev/null)" || die "the signature is not valid"
    [ "$(grep -c "certificate SHA-256 digest" <<< "${certs}")" -eq 1 ] || die "expected exactly one signer"
    ! grep -q "Android Debug" <<< "${certs}" || die "signed with a debug key"
    fingerprint="$(sed -n 's/.*certificate SHA-256 digest: //p' <<< "${certs}")"
    if [ -f "${PIN}" ]; then
        [ "${fingerprint}" = "$(cat "${PIN}")" ] ||
            die "signed with the wrong key: ${fingerprint} is not the certificate in scripts/release_cert.sha256"
    elif [ "${GITHUB_ACTIONS:-}" = true ]; then
        die "scripts/release_cert.sha256 is missing"
    else
        echo "sign_release: no scripts/release_cert.sha256 yet, so the certificate is not compared" >&2
    fi
    "${SCRIPT_DIR}/check_release_apk.sh" "$1"
    unzip -p "$1" assets/build_info.txt | grep -x "commit=$2" >/dev/null || die "the APK was not built from $2"
    echo "${fingerprint}"
}

case "${1:-} $#" in
"sign 3") sign "$2" "$3" ;;
"check 3") check "$2" "$3" ;;
*)
    sed -n '2,10p' "$0"
    exit 2
    ;;
esac

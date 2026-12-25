#!/usr/bin/env bash
# Build and sign a MobileCAD release. The OWNER runs this in their own terminal, because keytool and
# apksigner ask for the key's password there. This script never sees, stores or passes on the password.
#   bash scripts/release.sh               build, sign and check; the result goes to dist/
#   bash scripts/release.sh --create-key  only create the signing key
# It publishes nothing. Environment:
#   MOBILECAD_RELEASE_KEYSTORE  [$HOME/keys/mobilecad-release.jks], must be outside the repository
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT_DIR}"

create_only=0
case "${1:-}" in
"") ;;
--create-key) create_only=1 ;;
*)
    sed -n '2,8p' "$0"
    exit 2
    ;;
esac

die()
{
    echo "release: STOPPED: $*" >&2
    exit 1
}

KEYSTORE="$(realpath -m "${MOBILECAD_RELEASE_KEYSTORE:-${HOME}/keys/mobilecad-release.jks}")"
KEY_ALIAS=mobilecad
case "${KEYSTORE}/" in
"$(realpath "${ROOT_DIR}")"/*) die "the key must not be inside the repository: ${KEYSTORE}" ;;
esac

create_key()
{
    [ ! -e "${KEYSTORE}" ] && [ ! -L "${KEYSTORE}" ] ||
        die "a key already exists at ${KEYSTORE}. It is never replaced: apps signed with it could no
  longer be updated."
    cat <<TEXT

There is no release key at ${KEYSTORE}.

This key signs every future version of MobileCAD. Android only installs an update that is signed with
the same key. If you lose the file or forget its password, no update can ever be installed again: every
user would have to uninstall the app first and lose what is saved inside it. Nobody can restore it.

Keep a copy of the file somewhere other than this computer, and keep the password in a password manager.

TEXT
    local answer=""
    read -r -p "Type 'create' to create the key now: " answer || true
    [ "${answer}" = "create" ] || die "no key was created"
    mkdir -p "$(dirname "${KEYSTORE}")"
    echo "keytool now asks for a new password (at least 6 characters)."
    (umask 077 && keytool -genkeypair -keystore "${KEYSTORE}" -storetype PKCS12 -alias "${KEY_ALIAS}" \
        -keyalg RSA -keysize 4096 -validity 10950 -dname "CN=MobileCAD") || die "no key was created"
    chmod 600 "${KEYSTORE}"
    echo "Key created: ${KEYSTORE}. Copy it to a safe place before you publish anything."
}

if [ "${create_only}" -eq 1 ]; then
    create_key
    exit 0
fi

# 1. Only release what is on origin/main
check_repository()
{
    local branch
    branch="$(git symbolic-ref --quiet --short HEAD || echo "no branch")"
    [ "${branch}" = main ] || die "releases are built from main, but this is ${branch}"
    [ -z "$(git status --porcelain)" ] || die "the working tree has uncommitted changes (git status)"
    git fetch --quiet origin main || die "can't reach origin to compare with origin/main"
    [ "$(git rev-parse HEAD)" = "$(git rev-parse FETCH_HEAD)" ] ||
        die "main and origin/main are different commits. Pull or push first."
}
check_repository
commit="$(git rev-parse HEAD)"

# 2. The signing key
[ -e "${KEYSTORE}" ] || [ -L "${KEYSTORE}" ] || create_key
[ -f "${KEYSTORE}" ] && [ -r "${KEYSTORE}" ] || die "can't read the key: ${KEYSTORE}"

# 3. Build from scratch and check
"${SCRIPT_DIR}/build_release.sh"
check_repository
[ "$(git rev-parse HEAD)" = "${commit}" ] || die "the commit changed during the build"

# 4. Sign (apksigner asks for the password) and verify
# shellcheck source-path=SCRIPTDIR source=laptop_env.sh
. "${SCRIPT_DIR}/laptop_env.sh" >/dev/null
name=MobileCAD-arm64-v8a.apk
signed="build-release/${name}"
echo
echo "apksigner now asks for the password of ${KEYSTORE}."
"${APKSIGNER}" sign --ks "${KEYSTORE}" --ks-key-alias "${KEY_ALIAS}" --v4-signing-enabled false \
    --in build-release/MobileCAD-unsigned.apk --out "${signed}" || die "signing failed; dist/ is unchanged"
certs="$("${APKSIGNER}" verify --print-certs "${signed}" 2>/dev/null)" || die "the signature is not valid"
[ "$(grep -c "certificate SHA-256 digest" <<< "${certs}")" -eq 1 ] || die "expected exactly one signer"
! grep -q "Android Debug" <<< "${certs}" || die "signed with a debug key"
"${SCRIPT_DIR}/check_release_apk.sh" "${signed}"
unzip -p "${signed}" assets/build_info.txt | grep -x "commit=${commit}" >/dev/null ||
    die "the APK was not built from ${commit}"

# 5. Only now replace dist/
mkdir -p dist
mv "${signed}" "dist/${name}"
(cd dist && sha256sum "${name}" > "${name}.sha256")
fingerprint="$(sed -n 's/.*certificate SHA-256 digest: //p' <<< "${certs}")"
cat <<TEXT

=== Release ready, not published ===
APK:         ${ROOT_DIR}/dist/${name}
SHA-256:     $(cut -d' ' -f1 "dist/${name}.sha256")
Commit:      ${commit}
Certificate: ${fingerprint}
TEXT

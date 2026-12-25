#!/usr/bin/env bash
# The release key, and the laptop fallback for releases. Releases normally run on GitHub ("Releases" in
# AGENTS.md). The OWNER runs this in their own terminal, because keytool, apksigner and gh ask for the
# key's password there. This script never sees, stores or passes on the password.
#   bash scripts/release.sh --setup-github  create the key if needed, pin its certificate, store it on GitHub
#   bash scripts/release.sh                 fallback: build, sign and check here; the result goes to dist/
#   bash scripts/release.sh --create-key    only create the signing key
# It publishes nothing. Environment:
#   MOBILECAD_RELEASE_KEYSTORE  [$HOME/keys/mobilecad-release.jks], must be outside the repository
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT_DIR}"

mode=build
case "${1:-}" in
"") ;;
--create-key) mode=create ;;
--setup-github) mode=setup ;;
*)
    sed -n '2,10p' "$0"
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
PIN=scripts/release_cert.sha256
case "${KEYSTORE}/" in
"$(realpath "${ROOT_DIR}")"/*) die "the key must not be inside the repository: ${KEYSTORE}" ;;
esac

create_key()
{
    [ ! -e "${KEYSTORE}" ] && [ ! -L "${KEYSTORE}" ] ||
        die "a key already exists at ${KEYSTORE}. It is never replaced: apps signed with it could no
  longer be updated."
    [ ! -e "${PIN}" ] || die "the key is not at ${KEYSTORE}, but ${PIN} shows that one exists.
  Put your backup of the key there. A new key could never update the app."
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

# Pin the certificate and give GitHub the key. Safe to run again: it never replaces the key or the pin.
setup_github()
{
    local rules certificate fingerprint answer=""
    gh auth status >/dev/null 2>&1 || die "gh is not signed in (gh auth login)"
    rules="$(gh api 'repos/{owner}/{repo}/environments/release' --jq '.protection_rules[].type')" ||
        die "GitHub has no environment \"release\" for this repository"
    grep -qx required_reviewers <<< "${rules}" || die "the environment \"release\" has no required reviewer"

    [ -e "${KEYSTORE}" ] || [ -L "${KEYSTORE}" ] || create_key
    [ -f "${KEYSTORE}" ] && [ -r "${KEYSTORE}" ] || die "can't read the key: ${KEYSTORE}"

    echo
    echo "keytool now asks for the key's password, to read its public certificate."
    work="$(mktemp -d)"
    trap 'rm -rf "${work:?}"' EXIT
    certificate="${work}/certificate.der"
    keytool -exportcert -keystore "${KEYSTORE}" -alias "${KEY_ALIAS}" -file "${certificate}" ||
        die "can't read the certificate. Nothing was sent to GitHub."
    keytool -printcert -file "${certificate}" >/dev/null || die "keytool did not export a certificate"
    fingerprint="$(sha256sum "${certificate}" | cut -d' ' -f1)"
    if [ -e "${PIN}" ]; then
        [ "$(cat "${PIN}")" = "${fingerprint}" ] || die "this is not the release key. ${PIN} holds
  $(cat "${PIN}"), but the key at ${KEYSTORE} has
  ${fingerprint}. Nothing was changed."
    else
        echo "${fingerprint}" > "${PIN}"
    fi
    echo "Certificate: ${fingerprint}"

    cat <<TEXT

Back up the key now: copy ${KEYSTORE}
somewhere other than this computer, and keep its password in a password manager. GitHub can use the key
but never gives it back. Without the file and the password, no update can ever be installed again.

TEXT
    while [ "${answer}" != "backed up" ]; do
        read -r -p "Type 'backed up' when both are safe: " answer || die "not confirmed. Nothing was sent to GitHub."
    done

    base64 -w 0 "${KEYSTORE}" | gh secret set RELEASE_KEYSTORE_BASE64 --env release ||
        die "GitHub did not take the key"
    echo
    echo "gh now asks for the secret RELEASE_KEYSTORE_PASSWORD: enter the key's password."
    gh secret set RELEASE_KEYSTORE_PASSWORD --env release || die "GitHub did not take the password. Run this again."
    echo
    echo "=== GitHub can sign releases now. Nothing was published. ==="
    echo "Still to do: ${PIN} has to be committed and pushed."
}

case "${mode}" in
create)
    create_key
    exit 0
    ;;
setup)
    setup_github
    exit 0
    ;;
esac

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

# 4. Sign (apksigner asks for the password) and check, with the same script as GitHub
name=MobileCAD-arm64-v8a.apk
signed="build-release/${name}"
echo
echo "apksigner now asks for the password of ${KEYSTORE}."
unset RELEASE_KEYSTORE_PASSWORD
KEYSTORE="${KEYSTORE}" "${SCRIPT_DIR}/sign_release.sh" sign build-release/MobileCAD-unsigned.apk "${signed}" ||
    die "dist/ is unchanged"
result="$("${SCRIPT_DIR}/sign_release.sh" check "${signed}" "${commit}")" || die "dist/ is unchanged"

# 5. Only now replace dist/
mkdir -p dist
mv "${signed}" "dist/${name}"
(cd dist && sha256sum "${name}" > "${name}.sha256")
fingerprint="$(tail -n 1 <<< "${result}")"
cat <<TEXT

=== Release ready, not published ===
APK:         ${ROOT_DIR}/dist/${name}
SHA-256:     $(cut -d' ' -f1 "dist/${name}.sha256")
Commit:      ${commit}
Certificate: ${fingerprint}
TEXT

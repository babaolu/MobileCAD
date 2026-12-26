#!/usr/bin/env bash
# Publish a signed release on GitHub, tag included. It runs in the Release workflow, which only the owner
# approves; an agent may start that with a version only after the owner has said "release <that version>"
# in the conversation. By hand, after scripts/release.sh when GitHub Actions is unavailable: owner only.
#   scripts/publish_release.sh --check <version>   may this commit be released? Changes nothing.
#   scripts/publish_release.sh <version> <dir>     publish MobileCAD-arm64-v8a.apk and .sha256 from <dir>
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "${SCRIPT_DIR}/.."
name=MobileCAD-arm64-v8a.apk

die()
{
    echo "publish: STOPPED: $*" >&2
    exit 1
}

# Every question to GitHub must be answered: an error is never taken for "doesn't exist".
check_request()
{
    local ref main tags releases
    # shellcheck source-path=SCRIPTDIR source=version.env
    . "${SCRIPT_DIR}/version.env"
    ref="${GITHUB_REF:-$(git symbolic-ref --quiet HEAD || echo "no branch")}"
    [ "${ref}" = refs/heads/main ] || die "releases are published from main, but this is ${ref}"
    [ "${version}" = "${VERSION_NAME}" ] ||
        die "the version typed is '${version}', but scripts/version.env says ${VERSION_NAME}"
    [ "$(head -n 1 RELEASE_NOTES.md)" = "# MobileCAD ${version}" ] ||
        die "RELEASE_NOTES.md must start with '# MobileCAD ${version}'"
    if [ ! -f scripts/release_cert.sha256 ] || ! [[ "$(cat scripts/release_cert.sha256)" =~ ^[0-9a-f]{64}$ ]]; then
        die "scripts/release_cert.sha256 is missing or not one SHA-256 fingerprint"
    fi
    main="$(gh api 'repos/{owner}/{repo}/git/ref/heads/main' --jq .object.sha)" || die "can't ask GitHub for main"
    [ "${main}" = "${commit}" ] || die "main is now at ${main}, not at ${commit}"
    tags="$(gh api "repos/{owner}/{repo}/git/matching-refs/tags/${tag}" --jq '.[].ref')" ||
        die "can't ask GitHub for tags"
    ! grep -qxF "refs/tags/${tag}" <<< "${tags}" || die "the tag ${tag} already exists"
    releases="$(gh api --paginate 'repos/{owner}/{repo}/releases' --jq '.[].tag_name')" ||
        die "can't ask GitHub for releases"
    ! grep -qxF "${tag}" <<< "${releases}" || die "a release ${tag} already exists"
}

check_only=0
if [ "${1:-}" = --check ]; then
    check_only=1
    shift
fi
[ $# -eq $((2 - check_only)) ] || { sed -n '2,6p' "$0"; exit 2; }
version="$1"
tag="v${version}"
commit="$(git rev-parse HEAD)"
check_request
if [ "${check_only}" -eq 1 ]; then
    echo "${tag} can be released from ${commit}"
    exit 0
fi

dir="$(cd "$2" && pwd)"
(cd "${dir}" && [ -f "${name}" ] && sha256sum --check --strict "${name}.sha256") ||
    die "${dir} has no ${name} that matches its .sha256"
"${SCRIPT_DIR}/sign_release.sh" check "${dir}/${name}" "${commit}"

gh release create "${tag}" --target "${commit}" --title "MobileCAD ${version}" \
    --notes-file RELEASE_NOTES.md "${dir}/${name}" "${dir}/${name}.sha256" ||
    die "gh could not create the release. Look for a leftover draft or tag ${tag} before trying again."

# What people download must be what was signed
download="$(mktemp -d)"
trap 'rm -rf "${download:?}"' EXIT
for attempt in 1 2 3 4 5; do
    gh release download "${tag}" --dir "${download}" --clobber && break
    [ "${attempt}" -lt 5 ] || die "${tag} IS PUBLISHED, but it can't be downloaded to compare it"
    sleep 5
done
for file in "${name}" "${name}.sha256"; do
    cmp "${dir}/${file}" "${download}/${file}" || die "${tag} IS PUBLISHED, but its ${file} differs from the signed one"
done
tagged="$(gh api "repos/{owner}/{repo}/git/ref/tags/${tag}" --jq .object.sha)" ||
    die "${tag} IS PUBLISHED, but its tag can't be read"
[ "${tagged}" = "${commit}" ] || die "${tag} IS PUBLISHED, but its tag points to ${tagged}, not ${commit}"
echo "Published ${tag} from ${commit}: $(cut -d' ' -f1 "${dir}/${name}.sha256")"

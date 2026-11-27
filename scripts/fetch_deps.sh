#!/usr/bin/env bash
# Fetch the third-party dependencies pinned in scripts/deps.lock into external/<name>.
# Idempotent: a checkout already at the pinned commit is left alone. Never discards local edits.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

# shellcheck source-path=SCRIPTDIR source=deps.lock
. "${SCRIPT_DIR}/deps.lock"

die()
{
    echo "fetch_deps: ERROR: $*" >&2
    exit 1
}

# fetch_pinned <dir> <url> <sha>: shallow-fetch exactly <sha> and check it out detached
fetch_pinned()
{
    local dir="$1" url="$2" sha="$3"
    if git -C "${dir}" remote get-url origin >/dev/null 2>&1; then
        git -C "${dir}" remote set-url origin "${url}"
    else
        git -C "${dir}" remote add origin "${url}"
    fi
    git -C "${dir}" fetch --quiet --depth 1 origin "${sha}"
    git -C "${dir}" -c advice.detachedHead=false checkout --quiet --detach FETCH_HEAD
    local head
    head="$(git -C "${dir}" rev-parse HEAD)"
    [ "${head}" = "${sha}" ] || die "${dir}: checked out ${head}, expected ${sha}"
}

# sync_dep <name> <url> <sha>
sync_dep()
{
    local name="$1" url="$2" sha="$3"
    local dir="${ROOT_DIR}/external/${name}"
    local status

    if [ ! -e "${dir}" ]; then
        mkdir -p "${dir}"
        git -C "${dir}" init --quiet
        fetch_pinned "${dir}" "${url}" "${sha}"
        status="fetched"
    elif [ ! -e "${dir}/.git" ]; then
        die "external/${name} exists but is not a git checkout; move it away and rerun"
    else
        local head
        head="$(git -C "${dir}" rev-parse --verify --quiet HEAD || true)"
        if [ "${head}" = "${sha}" ]; then
            status="ok"
        else
            if [ -n "$(git -C "${dir}" status --porcelain)" ]; then
                die "external/${name} has uncommitted changes and is not at the pinned commit" \
                    "${sha}; commit, stash or remove them and rerun (nothing was changed)"
            fi
            fetch_pinned "${dir}" "${url}" "${sha}"
            status="updated"
        fi
    fi

    printf '%-15s %s  %s\n' "${name}" "$(printf '%s' "${sha}" | cut -c1-12)" "${status}"
}

mkdir -p "${ROOT_DIR}/external"
sync_dep imgui "${IMGUI_URL}" "${IMGUI_SHA}"
sync_dep manifold "${MANIFOLD_URL}" "${MANIFOLD_SHA}"
sync_dep vulkan-headers "${VULKAN_HEADERS_URL}" "${VULKAN_HEADERS_SHA}"

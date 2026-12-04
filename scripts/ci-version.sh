#!/usr/bin/env bash
#
# Print the release version as MAJOR.MINOR.PATCH.
#
#   scripts/ci-version.sh           resolve from the latest clean semver tag, or 0.0.0
#   scripts/ci-version.sh vX.Y.Z    validate a release tag and print X.Y.Z
#
# A release tag must be vMAJOR.MINOR.PATCH and reachable from origin/main.
set -euo pipefail

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "${repo_root}"

tag="${1:-}"

if [ -n "${tag}" ]; then
    if ! printf '%s' "${tag}" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$'; then
        echo "tag '${tag}' is not vMAJOR.MINOR.PATCH" >&2
        exit 1
    fi

    version="${tag#v}"

    git fetch --no-tags origin '+refs/heads/main:refs/remotes/origin/main'
    if ! git merge-base --is-ancestor HEAD refs/remotes/origin/main; then
        echo "tag ${tag} is not reachable from main" >&2
        exit 1
    fi
else
    # Manual dispatch / local build: use the latest clean semver tag reachable
    # from HEAD, or fall back to 0.0.0 before the first such tag.
    version="0.0.0"
    described=$(git describe --tags --abbrev=0 \
        --match 'v[0-9]*.[0-9]*.[0-9]*' \
        --exclude 'v[0-9]*.[0-9]*.[0-9]*-*' 2>/dev/null || true)
    if printf '%s' "${described}" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$'; then
        version="${described#v}"
    fi
fi

printf '%s\n' "${version}"
printf 'version: %s\n' "${version}" >&2

#!/usr/bin/env bash
#
# Print the plugin matrix as one JSON array.
#
#   scripts/ci-plugins.sh                 every plugin (release, dispatch)
#   scripts/ci-plugins.sh <base> <head>   plugins a pull request touches
#
# A pull request that changes a shared build input, or whose changes cannot be
# attributed to a plugin (for example the root CMakeLists.txt), builds everything.
# The CI recipe files are deliberately not shared build inputs: a plugin pull
# request that also touches them still only needs its own plugin.
set -euo pipefail

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "${repo_root}"

# A plugin is any plugins/<Name>/ directory that contains a CMakeLists.txt.
# This is the single source of truth; adding a plugin needs no central list.
listed=()
for manifest in plugins/*/CMakeLists.txt; do
    [ -f "${manifest}" ] || continue
    listed+=("$(basename "$(dirname "${manifest}")")")
done

if [ "${#listed[@]}" -eq 0 ]; then
    echo "no plugins found under plugins/*/CMakeLists.txt" >&2
    exit 1
fi

# Stable order (bash glob is already sorted, but keep this explicit).
sorted=()
while IFS= read -r name; do
    sorted+=("${name}")
done < <(printf '%s\n' "${listed[@]}" | LC_ALL=C sort)
listed=(${sorted[@]+"${sorted[@]}"})

plugins=()
if [ "$#" -lt 2 ]; then
    plugins=(${listed[@]+"${listed[@]}"})
else
    build_all=0
    while IFS= read -r file; do
        case "${file}" in
            cmake/*|shared/*|tests/*|.github/workflows/build.yml)
                # Shared build inputs, so rebuild all of them.
                build_all=1
                ;;
            plugins/*/*)
                name=${file#plugins/}
                name=${name%%/*}
                # A deleted plugin has no CMakeLists.txt, so it is skipped.
                [ -f "plugins/${name}/CMakeLists.txt" ] && plugins+=("${name}")
                ;;
        esac
    done < <(git diff --name-only "$1...$2")

    # The root CMakeLists.txt carries no per-plugin code. When a pull request
    # only touches it (or any other file that cannot be attributed to a plugin),
    # there is nothing to attribute, so fall back to building everything.
    if [ "${build_all}" -eq 1 ] || [ "${#plugins[@]}" -eq 0 ]; then
        plugins=(${listed[@]+"${listed[@]}"})
    fi
fi

if [ "${#plugins[@]}" -eq 0 ]; then
    json='[]'
else
    json=$(printf '%s\n' "${plugins[@]}" | awk '!seen[$0]++' |
        jq -R -s -c 'split("\n") | map(select(length > 0))')
fi

printf '%s\n' "${json}"
printf 'plugins: %s\n' "${json}" >&2

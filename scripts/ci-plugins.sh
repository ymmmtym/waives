#!/usr/bin/env bash
#
# Print the plugin matrix as one JSON array.
#
#   scripts/ci-plugins.sh                 every plugin (release, dispatch)
#   scripts/ci-plugins.sh <base> <head>   plugins a pull request touches
#
# A pull request that changes a shared build input, or whose changes cannot be
# attributed to a plugin (for example the root CMakeLists.txt), builds everything.
set -euo pipefail

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "${repo_root}"

# WAIVES_PLUGINS in the root CMakeLists.txt is the single source of truth for
# which plugins exist. The sed handles the list on one line or many, with
# semicolons or inline comments.
listed=()
while IFS= read -r name; do
    listed+=("${name}")
done < <(sed -n '/set(WAIVES_PLUGINS/,/)/p' CMakeLists.txt |
         sed -e 's/#.*//' -e 's/set(WAIVES_PLUGINS//' -e 's/).*//' |
         tr ' \t;' '\n\n\n' | sed '/^$/d')

if [ "${#listed[@]}" -eq 0 ]; then
    echo "could not read WAIVES_PLUGINS from CMakeLists.txt" >&2
    exit 1
fi

# A directory that is not registered would silently never ship, and a
# registered name without a directory breaks configure. Fail here with a
# precise message instead of a missing-artifact error later.
present=()
for dir in plugins/*/; do
    [ -f "${dir}CMakeLists.txt" ] && present+=("$(basename "${dir}")")
done

unregistered=()
for name in ${present[@]+"${present[@]}"}; do
    printf '%s\n' "${listed[@]}" | grep -qx -- "${name}" ||
        unregistered+=("${name}")
done

missing=()
for name in ${listed[@]+"${listed[@]}"}; do
    [ -f "plugins/${name}/CMakeLists.txt" ] || missing+=("${name}")
done

if [ "${#unregistered[@]}" -gt 0 ] || [ "${#missing[@]}" -gt 0 ]; then
    [ "${#unregistered[@]}" -gt 0 ] &&
        echo "not in WAIVES_PLUGINS: ${unregistered[*]}" >&2
    [ "${#missing[@]}" -gt 0 ] &&
        echo "in WAIVES_PLUGINS but missing: ${missing[*]}" >&2
    exit 1
fi

plugins=()
if [ "$#" -lt 2 ]; then
    plugins=(${listed[@]+"${listed[@]}"})
else
    build_all=0
    while IFS= read -r file; do
        case "${file}" in
            cmake/*|shared/*|tests/*|scripts/ci-plugins.sh|\
            .github/workflows/build.yml|.github/workflows/_build-plugin.yml)
                # Shared by every plugin, so rebuild all of them.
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

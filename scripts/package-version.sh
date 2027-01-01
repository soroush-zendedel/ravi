#!/usr/bin/env bash

ravi_package_version_valid() {
    [[ ${1:-} =~ ^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$ ]]
}

ravi_package_version_extract() {
    local output=${1:-}
    local first_line=${output%%$'\n'*}
    if [[ $first_line =~ ^version:[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?)([[:space:]]|$) ]]; then
        printf '%s\n' "${BASH_REMATCH[1]}"
        return 0
    fi
    return 1
}

ravi_package_version_from_binary() {
    local binary=${1:-}
    local output
    [[ -x $binary ]] || return 1
    output=$("$binary" --version 2>&1) || return 1
    ravi_package_version_extract "$output"
}

ravi_package_version_resolve() {
    local explicit=${1:-}
    local version_output=${2:-}
    local resolved=$explicit
    if [[ -z $resolved ]]; then
        resolved=$(ravi_package_version_extract "$version_output") || {
            echo "error: could not read Ravi version; pass a valid version as the third argument" >&2
            return 1
        }
    fi
    if ! ravi_package_version_valid "$resolved"; then
        echo "error: invalid Ravi package version: $resolved" >&2
        return 1
    fi
    printf '%s\n' "$resolved"
}

ravi_package_archive_stem() {
    printf 'ravi-v%s-linux-x86_64\n' "$1"
}

ravi_package_deb_name() {
    printf 'ravi-v%s-linux-amd64.deb\n' "$1"
}

ravi_package_debian_version() {
    printf '%s\n' "$1" | sed 's/-/~/1'
}

ravi_package_install_version_dir() {
    printf 'v%s\n' "$1"
}

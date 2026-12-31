#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
manifest="$repo_dir/tests/fixtures/vocab/manifest.tsv"
source_dir=${1:-}
fixture_dir=${2:-"$repo_dir/test-fixtures/vocab"}

if [[ -z "$source_dir" ]]; then
    echo "usage: $0 <local-fixture-bundle-directory> [destination-directory]" >&2
    exit 2
fi
if [[ ! -f "$manifest" ]]; then
    echo "error: vocabulary fixture manifest is missing: $manifest" >&2
    exit 1
fi
if [[ ! -d "$source_dir" ]]; then
    echo "error: local vocabulary fixture directory does not exist: $source_dir" >&2
    exit 1
fi

mkdir -p "$fixture_dir"
missing=0
mismatched=0
while IFS=$'\t' read -r filename _source_commit _version expected_sha _license_status; do
    [[ "$filename" == "filename" ]] && continue
    source="$source_dir/$filename"
    destination="$fixture_dir/$filename"
    if [[ ! -f "$source" ]]; then
        echo "error: missing source fixture: $source" >&2
        missing=1
        continue
    fi
    if ! printf '%s  %s\n' "$expected_sha" "$source" | sha256sum --check --status; then
        echo "error: source fixture checksum mismatch: $source (expected $expected_sha)" >&2
        mismatched=1
        continue
    fi
    if [[ -f "$destination" ]] && printf '%s  %s\n' "$expected_sha" "$destination" | sha256sum --check --status; then
        continue
    fi

    temporary="$destination.part"
    cp -- "$source" "$temporary"
    if ! printf '%s  %s\n' "$expected_sha" "$temporary" | sha256sum --check --status; then
        rm -f -- "$temporary"
        echo "error: copied fixture checksum mismatch: $temporary" >&2
        mismatched=1
        continue
    fi
    mv -- "$temporary" "$destination"
done < <(tail -n +2 "$manifest")

if (( missing || mismatched )); then
    echo "error: fixture restoration incomplete (missing=$missing, mismatched=$mismatched)" >&2
    exit 1
fi

echo "Vocabulary fixtures verified in $fixture_dir"

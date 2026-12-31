#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
model_path=${1:-"$repo_dir/build/release/test-model.gguf"}
model_url='https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF/resolve/9217f5db79a29953eb74d5343926648285ec7e67/qwen2.5-0.5b-instruct-q2_k.gguf'
model_sha256=9ee36184e616dfc76df4f5dd66f908dbde6979524ae36e6cefb67f532f798cb8

if [[ -e "$model_path" ]]; then
    echo "error: refusing to replace existing file: $model_path" >&2
    exit 1
fi

mkdir -p "$(dirname "$model_path")"
partial_path="$model_path.part"
trap 'rm -f "$partial_path"' EXIT
curl --fail --location --retry 3 --output "$partial_path" "$model_url"
printf '%s  %s\n' "$model_sha256" "$partial_path" | sha256sum --check
mv "$partial_path" "$model_path"
trap - EXIT
printf 'Model: %s\nSHA-256: %s\n' "$model_path" "$model_sha256"

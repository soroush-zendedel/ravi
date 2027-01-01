#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$repo_dir/scripts/package-version.sh"
build_dir=${1:-"$repo_dir/build/release"}
output_dir=${2:-"$repo_dir/dist"}
version=${3:-}
build_dir=$(cd "$build_dir" && pwd)

if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]]; then
    echo "error: Ravi release packages require Linux x86_64" >&2
    exit 1
fi
if [[ ! -x "$build_dir/bin/ravi" || ! -x "$build_dir/bin/llama-server" ]]; then
    echo "error: build directory must contain ravi and llama-server: $build_dir" >&2
    exit 1
fi
if [[ -z "$version" ]]; then
    version=$(ravi_package_version_from_binary "$build_dir/bin/ravi") || {
        echo "error: could not read Ravi version from $build_dir/bin/ravi; pass a valid version as the third argument" >&2
        exit 1
    }
else
    version=$(ravi_package_version_resolve "$version" "") || exit 1
fi
release_notes="$repo_dir/docs/releases/v${version}.md"
if [[ ! -f "$release_notes" && "$version" != *-dev ]]; then
    echo "error: release notes not found for version $version: $release_notes" >&2
    exit 1
fi
for tool in dpkg-deb dpkg-shlibdeps sha256sum strip tar gzip file ldd; do
    command -v "$tool" >/dev/null || { echo "error: required packaging tool is missing: $tool" >&2; exit 1; }
done

package_name=$(ravi_package_archive_stem "$version")
deb_name=$(ravi_package_deb_name "$version")
debian_version=$(ravi_package_debian_version "$version")
mkdir -p "$output_dir"
output_dir=$(cd "$output_dir" && pwd)
stage_dir=$(mktemp -d "$output_dir/.ravi-package.XXXXXX")
trap 'rm -rf "$stage_dir"' EXIT
payload="$stage_dir/payload"
bin_dir="$payload/bin"
mkdir -p "$bin_dir" "$payload/share/doc/ravi/docs/releases" "$payload/share/ravi/resources"

copy_runtime_elf() {
    local elf=$1
    local dep path
    local ldd_output
    ldd_output=$(ldd "$elf")
    if grep -q 'not found' <<<"$ldd_output"; then
        echo "error: unresolved runtime dependency in $elf" >&2
        return 1
    fi
    while read -r dep path; do
        [[ "$path" == "$build_dir/bin/"* ]] || continue
        cp -L "$path" "$bin_dir/$dep"
    done < <(awk '$2 == "=>" && $3 ~ /^\// { print $1, $3 }' <<<"$ldd_output")
}

copy_runtime_elf "$build_dir/bin/ravi"
copy_runtime_elf "$build_dir/bin/llama-server"
cp "$build_dir/bin/ravi" "$bin_dir/"
cp "$build_dir/bin/llama-server" "$bin_dir/"
shopt -s nullglob
cpu_modules=("$build_dir"/bin/libggml-cpu-*.so*)
if ((${#cpu_modules[@]} == 0)); then
    echo "error: no dynamically dispatched CPU backend modules found in $build_dir/bin" >&2
    exit 1
fi
for module in "${cpu_modules[@]}"; do
    cp -a "$module" "$bin_dir/"
    copy_runtime_elf "$module"
done

for path in "$bin_dir"/*; do
    [[ -f "$path" && ! -L "$path" ]] || continue
    file -b "$path" | grep -q '^ELF ' || continue
    ldd_output=$(ldd "$path")
    if grep -Eiq 'lib(gomp|omp)(\.so|[.-])' <<<"$ldd_output"; then
        echo "error: standard Ravi packages must use the persistent-worker CPU backend without an OpenMP runtime: $path" >&2
        exit 1
    fi
    strip --strip-unneeded "$path"
done

cp "$repo_dir/README.md" "$repo_dir/LICENSE" "$repo_dir/AUTHORS" "$payload/share/doc/ravi/"
cp -a "$repo_dir/licenses" "$payload/share/doc/ravi/"
cp "$repo_dir/docs/afsun.md" "$repo_dir/docs/afsun-backpressure.md" "$repo_dir/docs/build.md" "$repo_dir/docs/models.md" \
    "$repo_dir/docs/function-calling.md" "$repo_dir/docs/multimodal.md" "$repo_dir/docs/install.md" \
    "$payload/share/doc/ravi/docs/"
if [[ -f "$release_notes" ]]; then
    cp "$release_notes" "$payload/share/doc/ravi/docs/releases/"
fi
cp -a "$repo_dir/docs/stage24b" "$repo_dir/docs/stage24c" "$repo_dir/docs/stage25" "$repo_dir/docs/stage25c" \
    "$repo_dir/docs/stage26d" "$repo_dir/docs/stage26e" "$repo_dir/docs/stage26f" "$repo_dir/docs/stage27" \
    "$payload/share/doc/ravi/docs/"
cp "$repo_dir/src/server/README.md" "$payload/share/doc/ravi/docs/server.md"
cp -a "$repo_dir/resources/grammars" "$repo_dir/resources/templates" "$payload/share/ravi/resources/"

# Derive Depends from the actual packaged ELF files, resolving bundled Ravi libraries locally.
elf_args=()
while IFS= read -r -d '' path; do
    file -b "$path" | grep -q '^ELF ' && elf_args+=("-e$path")
done < <(find "$bin_dir" -maxdepth 1 -type f -print0)
if ((${#elf_args[@]} == 0)); then
    echo "error: no ELF files found in staged runtime" >&2
    exit 1
fi
mkdir -p "$stage_dir/debian"
cat > "$stage_dir/debian/control" <<CONTROL
Source: ravi
Package: ravi
Architecture: amd64
CONTROL
depends_output=$(cd "$stage_dir" && dpkg-shlibdeps -O --ignore-missing-info -l"$bin_dir" "${elf_args[@]}" 2>/dev/null)
depends=$(sed -n 's/^shlibs:Depends=//p' <<<"$depends_output")
if [[ -z "$depends" ]]; then
    echo "error: dpkg-shlibdeps did not return runtime dependencies" >&2
    exit 1
fi

archive_stage="$stage_dir/archive/$package_name"
mkdir -p "$archive_stage"
cp -a "$payload/." "$archive_stage/"
archive="$output_dir/$package_name.tar.gz"
tar --sort=name --mtime="@${SOURCE_DATE_EPOCH:-0}" --owner=0 --group=0 --numeric-owner \
    -cf - -C "$stage_dir/archive" "$package_name" | gzip -n > "$archive"

deb_root="$stage_dir/deb-root"
install_version_dir=$(ravi_package_install_version_dir "$version")
install_dir="$deb_root/usr/lib/ravi/$install_version_dir"
mkdir -p "$install_dir" "$deb_root/usr/bin" "$deb_root/usr/share/doc/ravi" "$deb_root/usr/share/ravi"
cp -a "$bin_dir" "$install_dir/"
cp -a "$payload/share/doc/ravi/." "$deb_root/usr/share/doc/ravi/"
cp "$repo_dir/LICENSE" "$deb_root/usr/share/doc/ravi/copyright"
cp -a "$payload/share/ravi/resources" "$deb_root/usr/share/ravi/"
ln -s "../lib/ravi/$install_version_dir/bin/ravi" "$deb_root/usr/bin/ravi"
ln -s "../lib/ravi/$install_version_dir/bin/llama-server" "$deb_root/usr/bin/llama-server"
mkdir -p "$deb_root/DEBIAN"
cat > "$deb_root/DEBIAN/control" <<CONTROL
Package: ravi
Version: ${debian_version}
Section: utils
Priority: optional
Architecture: amd64
Maintainer: Ravi maintainers <ravi-maintainers@users.noreply.github.com>
Depends: ${depends}
Description: CPU-only GGUF inference engine
 Ravi loads and executes prepared GGUF models on Linux x86_64 CPUs.
 It provides a command-line interface and a headless HTTP inference server.
CONTROL
chmod 0644 "$deb_root/DEBIAN/control"

deb="$output_dir/$deb_name"
SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0} dpkg-deb --root-owner-group --build "$deb_root" "$deb"

(
    cd "$output_dir"
    sha256sum "$package_name.tar.gz" "$deb_name" > SHA256SUMS
)
printf 'Archive: %s\nDebian package: %s\nDepends: %s\nChecksums: %s\n' \
    "$archive" "$deb" "$depends" "$output_dir/SHA256SUMS"

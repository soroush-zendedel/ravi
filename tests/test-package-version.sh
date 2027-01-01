#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$repo_dir/scripts/package-version.sh"
test_dir=$(mktemp -d)
trap 'rm -f "$test_dir/ravi"; rmdir "$test_dir"' EXIT

assert_eq() {
    [[ $1 == "$2" ]] || {
        echo "expected '$2', got '$1'" >&2
        exit 1
    }
}

assert_eq "$(ravi_package_version_extract 'version: 0.3.0-dev (build 1, commit 9ba62a3)')" '0.3.0-dev'
assert_eq "$(ravi_package_version_extract 'version: 0.3.0-alpha.1 (build 9, commit abcdef0)')" '0.3.0-alpha.1'
cat > "$test_dir/ravi" <<'MOCK'
#!/usr/bin/env bash
echo 'version: 0.3.0-dev (build 1, commit 9ba62a3)' >&2
MOCK
chmod +x "$test_dir/ravi"
assert_eq "$(ravi_package_version_from_binary "$test_dir/ravi")" '0.3.0-dev'
assert_eq "$(ravi_package_version_resolve '0.3.0-alpha.1' 'version: 8.8.8-dev (build 1, commit abcdef0)')" '0.3.0-alpha.1'
assert_eq "$(ravi_package_archive_stem '0.3.0-alpha.1')" 'ravi-v0.3.0-alpha.1-linux-x86_64'
assert_eq "$(ravi_package_deb_name '0.3.0-alpha.1')" 'ravi-v0.3.0-alpha.1-linux-amd64.deb'
assert_eq "$(ravi_package_debian_version '0.3.0-alpha.1')" '0.3.0~alpha.1'
assert_eq "$(ravi_package_install_version_dir '0.3.0-alpha.1')" 'v0.3.0-alpha.1'
assert_eq "$(ravi_package_archive_stem '0.3.0-dev')" 'ravi-v0.3.0-dev-linux-x86_64'
assert_eq "$(ravi_package_debian_version '0.3.0-dev')" '0.3.0~dev'

if ravi_package_version_extract 'Ravi version: 0.3.0-dev' >/dev/null; then
    echo 'invalid version output was accepted' >&2
    exit 1
fi
if ravi_package_version_resolve '0.3.0/invalid' '' >/dev/null 2>&1; then
    echo 'invalid explicit version was accepted' >&2
    exit 1
fi

echo 'package version parsing: passed'

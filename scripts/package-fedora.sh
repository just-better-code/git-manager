#!/usr/bin/env bash
# Build a native Fedora x86_64 or aarch64 RPM using system libraries.
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$project_dir/build/release"
engine="$project_dir/build/tools/git-flow"
. /etc/os-release
architecture="$(uname -m)"
if [[ "$ID" != fedora || ( "$architecture" != x86_64 && "$architecture" != aarch64 ) ]]; then
  echo 'Build this native RPM on Fedora x86_64 or aarch64 (see pack/fedora/Dockerfile).' >&2
  exit 1
fi
if [[ ! -f "$build_dir/CMakeCache.txt" || ! -f "$build_dir/Version.txt" ]]; then
  echo 'Configure Git Manager first using scripts/dev.sh.' >&2
  exit 1
fi
if [[ ! -x "$engine" || ! -s "$project_dir/build/tools/git-flow-LICENSE" ]]; then
  echo 'Prepare the bundled engine and license using scripts/setup-git-flow.sh.' >&2
  exit 1
fi
cmake --build "$build_dir" --target gittyup --parallel "${BUILD_JOBS:-2}"
version="$(cat "$build_dir/Version.txt")"
if [[ ! "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "Unsupported RPM version: $version" >&2
  exit 1
fi
stage="$(mktemp -d "$project_dir/build/fedora-package.XXXXXX")"
trap 'rm -rf -- "$stage"' EXIT
root="$stage/root"
mkdir -p "$root" "$project_dir/build/packages"
DESTDIR="$root" cmake --install "$build_dir" --prefix /usr --component 'Git Manager' --strip
install -Dm755 "$engine" "$root/usr/libexec/git-manager/git-flow"
install -Dm644 "$project_dir/build/tools/git-flow-LICENSE" "$root/usr/share/licenses/git-manager/git-flow-LICENSE"
install -Dm644 "$project_dir/LICENSE.md" "$root/usr/share/licenses/git-manager/LICENSE"
install -Dm644 "$project_dir/rsrc/lucide/LICENSE" "$root/usr/share/licenses/git-manager/lucide-LICENSE"
install -Dm644 "$project_dir/README.md" "$root/usr/share/doc/git-manager/README.md"
install -Dm644 "$project_dir/docs/DEVELOPMENT.md" "$root/usr/share/doc/git-manager/DEVELOPMENT.md"
# RPM's native dependency generators inspect all four ELF executables as well
# as the engine. Only the non-ELF-discoverable requirements are in the spec.
rpmbuild -bb --define "_topdir $stage/rpmbuild" \
  --define "stage_root $root" --define "package_version $version" \
  "$project_dir/pack/fedora/git-manager.spec"
package="$stage/rpmbuild/RPMS/$architecture/git-manager-$version-1.$architecture.rpm"
test -s "$package"
test "$(rpm -qp --qf '%{ARCH}' "$package")" = "$architecture"
rpm -qp --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n' "$package"
rpm -qp --requires "$package"
install -m644 "$package" "$project_dir/build/packages/"
echo "Package: $project_dir/build/packages/${package##*/} ($PRETTY_NAME)"

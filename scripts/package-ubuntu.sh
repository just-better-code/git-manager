#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$project_dir/build/release"
engine="$project_dir/build/tools/git-flow"
if [[ ! -f "$build_dir/CMakeCache.txt" || ! -f "$build_dir/Version.txt" ]]; then
  echo "Configure Git Manager first using scripts/dev.sh." >&2
  exit 1
fi
if [[ ! -x "$engine" || ! -f "$project_dir/build/tools/git-flow-LICENSE" ]]; then
  echo "Run scripts/setup-git-flow.sh first to prepare the bundled Flow engine and license." >&2
  exit 1
fi
# Rebuild application and helpers before staging. The CMake application target
# is gittyup; git-manager is its output filename and can be treated as an
# already-existing file target by Make, leaving an older binary untouched.
cmake --build "$build_dir" --parallel "${BUILD_JOBS:-2}"
version="${1:-$(cat "$build_dir/Version.txt")~preview$(date -u +%Y%m%d)}"
architecture="$(dpkg --print-architecture)"
stage="$(mktemp -d "$project_dir/build/ubuntu-package.XXXXXX")"
package_root="$stage/root"
mkdir -p "$package_root/DEBIAN" "$stage/debian" "$project_dir/build/packages"
DESTDIR="$package_root" cmake --install "$build_dir" --prefix /usr --component "Git Manager" --strip

install -Dm755 "$engine" "$package_root/usr/libexec/git-manager/git-flow"
install -Dm644 "$project_dir/build/tools/git-flow-LICENSE" "$package_root/usr/share/doc/git-manager/git-flow-LICENSE"
install -Dm644 "$project_dir/LICENSE.md" "$package_root/usr/share/doc/git-manager/copyright"
install -Dm644 "$project_dir/rsrc/lucide/LICENSE" "$package_root/usr/share/doc/git-manager/lucide-LICENSE"
install -Dm644 "$project_dir/README.md" "$package_root/usr/share/doc/git-manager/README.md"
install -Dm644 "$project_dir/docs/DEVELOPMENT.md" "$package_root/usr/share/doc/git-manager/DEVELOPMENT.md"

# Resolve runtime libraries against the installed system and its symbols
# database. Build-only sysroots must not shadow registered runtime packages.
cat > "$stage/debian/control" <<'CONTROL'
Source: git-manager
Section: devel
Priority: optional
Maintainer: Git Manager project <noreply@localhost>

Package: git-manager
Architecture: any
Description: Personal Git client based on Gittyup
CONTROL
dependencies="$(cd "$stage" && dpkg-shlibdeps -O \
  -e"$package_root/usr/bin/git-manager" \
  -e"$package_root/usr/bin/gittyup-indexer" -e"$package_root/usr/bin/gittyup-relauncher")"
dependencies="${dependencies#shlibs:Depends=}"
dependencies="${dependencies:+$dependencies, }git"
installed_size="$(du -sk "$package_root/usr" | cut -f1)"
cat > "$package_root/DEBIAN/control" <<CONTROL
Package: git-manager
Version: $version
Architecture: $architecture
Section: devel
Priority: optional
Maintainer: Git Manager project <noreply@localhost>
Depends: $dependencies
Installed-Size: $installed_size
Homepage: https://github.com/just-better-code/git-manager
Description: Personal Linux Git client with SmartGit-style workspace and Git Flow
 Based on Gittyup and GitAhead. Includes Main and History perspectives,
 side-by-side and unified diffs, staging, repository navigation, and
 full or simplified Git Flow using the bundled git-flow-next engine.
CONTROL
chmod 755 "$package_root/DEBIAN"
output="$project_dir/build/packages/git-manager_${version}_${architecture}.deb"
dpkg-deb --root-owner-group --build "$package_root" "$output"
dpkg-deb --info "$output"
echo "Package: $output"

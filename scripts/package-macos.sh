#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$project_dir"
[[ "$(uname -s)" == Darwin ]] || { echo 'Build the DMG on a native macOS runner.' >&2; exit 1; }
arch="$(uname -m)"
case "$arch" in arm64|x86_64) ;; *) echo "Unsupported Mac architecture: $arch" >&2; exit 1;; esac
if [[ -n "${MACOS_ARCH:-}" && "$MACOS_ARCH" != "$arch" ]]; then
  echo "Expected $MACOS_ARCH, running on $arch" >&2
  exit 1
fi
build_dir="$project_dir/build/macos"
output_dir="$project_dir/build/packages"
qt="${MACOS_QT_ROOT:-${QT_ROOT_DIR:-$project_dir/build/qt/6.8.3/macos}}"
if [[ ! -x "$qt/bin/macdeployqt" && "$qt" == "$project_dir/build/qt/6.8.3/macos" ]]; then
  qt="$project_dir/build/qt/6.8.3/clang_64"
fi
openssl="$(brew --prefix openssl@3)"
libssh2="$(brew --prefix libssh2)"
export PKG_CONFIG_PATH="$libssh2/lib/pkgconfig:$openssl/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
qt_deploy="$qt/bin/macdeployqt"
if [[ ! -x "$qt_deploy" ]]; then
  echo 'Set MACOS_QT_ROOT to the installed Qt 6.8.3 macOS SDK (including qt5compat).' >&2
  exit 1
fi
if [[ ! -x "$project_dir/build/tools/git-flow" || ! -f "$project_dir/build/tools/git-flow-LICENSE" ]]; then
  [[ ${GIT_MANAGER_OFFLINE_BUILD:-0} != 1 ]] || { echo 'Missing prepared git-flow-next engine or license.' >&2; exit 1; }
  bash scripts/setup-git-flow.sh
fi
engine="$project_dir/build/tools/git-flow"
lipo "$engine" -verify_arch "$arch"
"$engine" version | grep -F '2.1.0 (git-flow-next)'

# Use the native architecture and SDK. The deployment target of the final
# bundle also depends on the installed Qt binaries (not just our compiler flags).
set --
if [[ ${GIT_MANAGER_OFFLINE_BUILD:-0} == 1 ]]; then
  set -- -DFETCHCONTENT_FULLY_DISCONNECTED=ON "-DFETCHCONTENT_SOURCE_DIR_SCINTILLA=${SCINTILLA_SOURCE_DIR:?}"
fi
cmake -S . -B "$build_dir" -G Ninja "$@" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="$arch" \
  -DCMAKE_PREFIX_PATH="$qt;$openssl;$libssh2" \
  -DOPENSSL_ROOT_DIR="$openssl" \
  -DUSE_SYSTEM_GIT=ON -DUSE_SYSTEM_QT=ON -DENABLE_TESTS=OFF
cmake --build "$build_dir" --target gittyup --parallel "${BUILD_JOBS:-2}"
version="$(cat "$build_dir/Version.txt")"
test -n "$version"
if [[ "${GITHUB_REF_TYPE:-}" == tag ]]; then
  test "${GITHUB_REF_NAME:-}" = "v$version"
fi
mkdir -p "$output_dir"
stage="$(mktemp -d "$project_dir/build/macos-package.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
cmake --install "$build_dir" --prefix "$stage" --component "Git Manager" --strip
app="$stage/Git Manager.app"
mv "$stage/git-manager.app" "$app"
contents="$app/Contents"
bin="$contents/MacOS"
resources="$contents/Resources"
mkdir -p "$bin/tools" "$resources/licenses"
install -m 755 "$engine" "$bin/tools/git-flow"
install -m 644 build/tools/git-flow-LICENSE "$resources/licenses/git-flow-LICENSE"
install -m 644 LICENSE.md "$resources/licenses/LICENSE"
install -m 644 rsrc/lucide/LICENSE "$resources/licenses/lucide-LICENSE"
# macdeployqt 6.8 resolves @rpath framework names using the binary's
# LC_RPATH entries. CMake has already replaced the build RPATH at install
# time, so temporarily add the SDK path for deployment of the staged copies.
rpaths() {
  otool -arch "$arch" -l "$1" | awk '
    $1 == "cmd" && $2 == "LC_RPATH" { active=1; next }
    active && $1 == "path" { sub(/^[[:space:]]*path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print; active=0 }
  '
}
for helper in git-manager gittyup-indexer gittyup-relauncher git-manager-commit-job; do
  if ! rpaths "$bin/$helper" | grep -Fx "$qt/lib" >/dev/null; then
    install_name_tool -add_rpath "$qt/lib" "$bin/$helper"
  fi
done
# Explicit helper executable inputs tell macdeployqt to deploy the libraries
# reachable from those executables as well as the main application. Qt 6.8.3
# leaves signing disabled unless -codesign is supplied.
"$qt_deploy" "$app" -verbose=2 \
  "-executable=$bin/gittyup-indexer" "-executable=$bin/gittyup-relauncher" \
  "-executable=$bin/git-manager-commit-job" \
  "-libpath=$qt/lib" \
  "-libpath=$openssl/lib" "-libpath=$libssh2/lib"

# Finish every load-command edit before signing anything. Record a NUL-
# separated list so paths with spaces are preserved and the same Mach-O
# inventory is used by both passes.
find "$contents" -type f -print0 > "$stage/bundle-files"
: > "$stage/macho-files"
while IFS= read -r -d '' path; do
  description="$(file -b "$path")"
  if [[ "$description" == *Mach-O* ]]; then
    printf '%s\0' "$path" >> "$stage/macho-files"
    # No deployed binary should retain absolute build-system library paths.
    # macdeployqt rewrites the used paths; remove any unused developer RPATHs.
    runtime_paths="$(rpaths "$path" | sort -u)"
    while IFS= read -r rpath; do
      case "$rpath" in
        /System/Library/*|/usr/lib|/usr/lib/*) ;;
        /*) install_name_tool -delete_rpath "$rpath" "$path";;
      esac
    done <<< "$runtime_paths"
  fi
done < "$stage/bundle-files"
test -s "$stage/macho-files"

# codesign treats a bundle's principal binary as the whole bundle. Skip
# those files in the nested-code loop and sign their containing bundles only
# after all the nested executables/dylibs have been signed.
framework_binary() {
  local path="$1" current="${1%/*}" basename
  while [[ "$current" == "$contents/"* ]]; do
    if [[ "$current" == *.framework ]]; then
      basename="${current##*/}"
      basename="${basename%.framework}"
      [[ "$path" == "$current/$basename" || "$path" == "$current/Versions/"*/"$basename" ]]
      return $?
    fi
    current="${current%/*}"
  done
  return 1
}

# Ad-hoc signing needs no Developer ID, keychain credentials or notarization
# account. It is not a Developer ID signature and does not confer Gatekeeper
# trust. Sign leaf code first, framework bundles inside-out, and the app last.
while IFS= read -r -d '' path; do
  if [[ "$path" == "$bin/git-manager" ]] || framework_binary "$path"; then continue; fi
  codesign --force --sign - --timestamp=none "$path"
done < "$stage/macho-files"
find "$contents/Frameworks" -depth -type d -name '*.framework' -print0 > "$stage/frameworks"
while IFS= read -r -d '' framework; do
  codesign --force --sign - --timestamp=none "$framework"
done < "$stage/frameworks"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --deep --strict --verbose=2 "$app"

# DMG uses a standard Applications shortcut instead of an upstream branded
# background. Only signed bundle contents and this shortcut are included.
image_root="$stage/image"
mkdir "$image_root"
mv "$app" "$image_root/"
ln -s /Applications "$image_root/Applications"
output="$output_dir/git-manager_${version}_${arch}.dmg"
hdiutil create -ov -format UDZO -fs HFS+ -volname 'Git Manager' -srcfolder "$image_root" "$output"
cp "$build_dir/Version.txt" "$output_dir/Version.txt"
echo "Package: $output"

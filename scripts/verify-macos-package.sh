#!/usr/bin/env bash
set -euo pipefail
[[ "$(uname -s)" == Darwin ]] || { echo 'Verify the DMG on macOS.' >&2; exit 1; }
[[ $# -eq 1 ]] || { echo "Usage: $0 <git-manager_version_arch.dmg>" >&2; exit 2; }
dmg="$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")"
arch="$(uname -m)"
name="$(basename "$dmg")"
[[ "$name" == git-manager_*_"$arch".dmg ]] || { echo "Wrong package name or architecture: $name" >&2; exit 1; }
version="${name#git-manager_}"
version="${version%_$arch.dmg}"
work="$(mktemp -d)"
work="$(cd "$work" && pwd -P)"
mount="$work/mounted"
pid=''
mounted=0
cleanup() {
  if [[ -n "$pid" ]]; then
    kill -KILL "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
  fi
  if [[ "$mounted" == 1 ]]; then
    hdiutil detach "$mount" >/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT
mkdir "$mount" "$work/Applications" "$work/home" "$work/repo"
hdiutil verify "$dmg"
hdiutil attach -readonly -nobrowse -mountpoint "$mount" "$dmg"
mounted=1
test "$(readlink "$mount/Applications")" = /Applications
app="$work/Applications/Git Manager.app"
ditto "$mount/Git Manager.app" "$app"
hdiutil detach "$mount"
mounted=0

contents="$app/Contents"
bin="$contents/MacOS"
res="$contents/Resources"
plist="$contents/Info.plist"
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$plist")" = io.github.justbettercode.GitManager
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleDisplayName' "$plist")" = "Git Manager"
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleExecutable' "$plist")" = git-manager
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$plist")" = "$version"
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleIconFile' "$plist")" = GitManager.icns
for resource in GitManager.icns emoji.json changelog.html acknowledgments.html privacy.html l10n/supported-languages.txt l10n/gittyup_en.qm l10n/gittyup_uk.qm licenses/LICENSE licenses/git-flow-LICENSE licenses/lucide-LICENSE; do
  test -s "$res/$resource"
done
for resource_dir in dictionaries themes lexers; do
  test -n "$(find "$res/$resource_dir" -type f -print -quit)"
done
for executable in git-manager gittyup-indexer gittyup-relauncher git-manager-commit-job tools/git-flow; do
  test -x "$bin/$executable"
  test "$(lipo -archs "$bin/$executable")" = "$arch"
done
test -e "$contents/PlugIns/platforms/libqcocoa.dylib"
codesign --verify --strict --deep --verbose=2 "$app"

# Check every shipped Mach-O, including plugins and helper dependencies.
# Absolute non-system load commands are not portable to a clean Mac. RPATH
# references must resolve to an actual path in the copied app, not Homebrew.
mach_count=0
while IFS= read -r -d '' path; do
  if ! file -b "$path" | grep -q 'Mach-O'; then continue; fi
  mach_count=$((mach_count + 1))
  lipo "$path" -verify_arch "$arch"
  deps="$(otool -arch "$arch" -L "$path")"
  if otool -arch "$arch" -l "$path" | awk '
    $1 == "cmd" && $2 == "LC_RPATH" { active=1; next }
    active && $1 == "path" { sub(/^[[:space:]]*path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print; active=0 }
  ' | grep -E '^/' | grep -Ev '^(/System/Library/|/usr/lib(/|$))'; then
    echo "Unexpected absolute runtime search path: $path" >&2
    exit 1
  fi
  while IFS= read -r dependency; do
    case "$dependency" in
      /System/Library/*|/usr/lib/*|/Library/Apple/System/Library/*) continue;;
      @rpath/*) candidate="$contents/Frameworks/${dependency#@rpath/}";;
      @loader_path/*) candidate="$(dirname "$path")/${dependency#@loader_path/}";;
      @executable_path/*) candidate="$bin/${dependency#@executable_path/}";;
      *) echo "External or invalid dependency: $path -> $dependency" >&2; exit 1;;
    esac
    if [[ ! -e "$candidate" ]]; then
      echo "Missing bundled dependency: $path -> $dependency ($candidate)" >&2
      exit 1
    fi
    resolved="$(realpath "$candidate")"
    [[ "$resolved" == "$contents/"* ]] || { echo "Dependency escaped bundle: $resolved" >&2; exit 1; }
  done < <(printf '%s\n' "$deps" | sed -n 's/^[[:space:]]*\(.*\) (compatibility version.*$/\1/p')
done < <(find "$contents" -type f -print0)
[[ "$mach_count" -ge 6 ]]

# Start from a copied (installed) bundle under a minimal system PATH and no
# developer Qt/Flow overrides. A fixture repository avoids touching user repos.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export HOME="$work/home" CFFIXED_USER_HOME="$work/home" XDG_CONFIG_HOME="$work/home/config" XDG_DATA_HOME="$work/home/data"
export GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL="$work/home/.gitconfig"
export QT_QPA_PLATFORM=cocoa
unset QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH DYLD_LIBRARY_PATH DYLD_FRAMEWORK_PATH DYLD_FALLBACK_LIBRARY_PATH DYLD_FALLBACK_FRAMEWORK_PATH GIT_MANAGER_GIT_FLOW
git config --global user.name 'Git Manager package verifier'
git config --global user.email 'package@example.invalid'
git -C "$work/repo" init -q
printf 'fixture\n' > "$work/repo/file.txt"
git -C "$work/repo" add file.txt
git -C "$work/repo" commit --quiet -m 'Fixture'
printf 'change\n' >> "$work/repo/file.txt"
"$bin/tools/git-flow" version | grep -F '2.1.0 (git-flow-next)'
"$bin/git-manager-commit-job" --version | grep -F "Git Manager commit job $version"
"$bin/gittyup-indexer" --help >/dev/null
# The relauncher with no arguments performs a harmless early exit (status 1).
status=0
"$bin/gittyup-relauncher" || status=$?
test "$status" -eq 1
"$bin/git-manager" --version | grep -F "Git Manager $version"
"$bin/git-manager" "$work/repo" > "$work/startup.log" 2>&1 &
pid=$!
for _ in {1..10}; do
  sleep 1
  if ! kill -0 "$pid" 2>/dev/null; then
    cat "$work/startup.log"
    echo 'Installed application exited during Cocoa startup.' >&2
    exit 1
  fi
done
cat "$work/startup.log"
kill -TERM "$pid"
for _ in {1..5}; do
  if ! kill -0 "$pid" 2>/dev/null; then break; fi
  sleep 1
done
if kill -0 "$pid" 2>/dev/null; then
  echo 'Installed application did not terminate after smoke test.' >&2
  exit 1
fi
wait "$pid" 2>/dev/null || true
pid=''
echo "macOS $(sw_vers -productVersion) ($arch): disk image, installed bundle, signature, bundled linkage, Flow, helpers and Cocoa startup verified."

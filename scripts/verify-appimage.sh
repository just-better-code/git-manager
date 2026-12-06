#!/usr/bin/env bash
# Extract and launch the finished AppImage; no FUSE, installation or user settings.
# Also used in a minimal Ubuntu 24.04 container without Qt or build dependencies.
set -euo pipefail
project="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$project/pack/appimage/host-libraries.sh"
export LC_ALL=C
image="$(realpath -- "${1:?Pass the AppImage to verify}")"
arch="$(uname -m)"
[[ "${image##*/}" =~ ^git-manager_([0-9]+\.[0-9]+\.[0-9]+([.-][a-zA-Z0-9.-]+)?)_${arch}\.AppImage$ ]]
version="${BASH_REMATCH[1]}"
test -x "$image"
test "$(od -An -tx1 -j8 -N3 "$image" | tr -d ' \n')" = 414902
machine="$(readelf -h "$image" | awk -F: '/Machine:/ {print $2}')"
case "$arch" in
    x86_64) [[ "$machine" == *X86-64* ]];;
    aarch64) [[ "$machine" == *AArch64* ]];;
    *) exit 1 ;;
esac
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
unset LD_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH GIT_MANAGER_GIT_FLOW
unset QT_QPA_PLATFORM
export HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
export XDG_CACHE_HOME="$work/cache" XDG_STATE_HOME="$work/state" XDG_RUNTIME_DIR="$work/runtime"
export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent
mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"

cd "$work"
"$image" --appimage-extract > extract.log
root="$work/squashfs-root"
desktop=io.github.justbettercode.GitManager.desktop
icon=io.github.justbettercode.GitManager.app.png
notices="$root/usr/share/doc/git-manager"
plugins="$root/usr/lib/qt6/plugins"
for binary in AppRun usr/bin/git-manager usr/bin/gittyup-indexer \
              usr/bin/gittyup-relauncher usr/bin/git-manager-commit-job \
              usr/libexec/git-manager/git-flow; do
    test -x "$root/$binary"
done
for file in "$root/$desktop" "$root/$icon" "$root/.DirIcon" \
    "$root/usr/share/applications/$desktop" "$root/usr/bin/qt.conf" \
    "$notices/copyright" "$notices/lucide-LICENSE" "$notices/git-flow-LICENSE" \
    "$notices/bundled-packages.tsv" "$plugins/platforms/libqxcb.so" \
    "$plugins/platforms/libqoffscreen.so" "$plugins/imageformats/libqjpeg.so" \
    "$plugins/imageformats/libqsvg.so" "$plugins/iconengines/libqsvgicon.so" \
    "$plugins/tls/libqopensslbackend.so"; do
    test -s "$file"
done
cmp "$root/$icon" "$project/rsrc/git-manager.png"
cmp "$root/.DirIcon" "$root/$icon"
desktop-file-validate "$root/$desktop"
grep -Fx "Icon=${icon%.png}" "$root/$desktop"
grep -Eq '^Exec=git-manager( %[FU])?$' "$root/$desktop"
manifest="$(find "$root/usr" -name supported-languages.txt -print)"
test -f "$manifest"
expected="$(sort "$manifest")"
actual="$(find "$(dirname "$manifest")" -maxdepth 1 -name 'gittyup_*.qm' -printf '%f\n' | sed 's/^gittyup_//;s/\.qm$//' | sort)"
test "$expected" = "$actual"

# All non-host DT_NEEDED entries must resolve to this AppImage, even when
# verification happens on a runner with a separately installed system Qt.
shopt -s nullglob
elfs=( "$root/usr/bin/git-manager" "$root/usr/bin/gittyup-indexer"
       "$root/usr/bin/gittyup-relauncher" "$root/usr/bin/git-manager-commit-job"
       "$root/usr/lib/"*.so* "$plugins"/*/*.so )
for elf in "${elfs[@]}"; do
    dynamic="$(readelf -d "$elf")"
    while read -r runpath; do
        if [[ "$runpath" != '$ORIGIN/'* ]]; then
            echo "Non-relative library path: $elf: $runpath" >&2
            exit 1
        fi
    done < <(sed -nE '/\((RPATH|RUNPATH)\)/s/.*\[(.*)\].*/\1/p' <<< "$dynamic" | tr ':' '\n')
    linking="$(ldd "$elf")"
    if [[ "$linking" == *'not found'* ]]; then
        printf 'Unresolved runtime dependency: %s\n%s\n' "$elf" "$linking" >&2
        exit 1
    fi
    while read -r library; do
        if is_host_library "$library"; then continue; fi
        location="$(awk -v library="$library" '$1 == library && $2 == "=>" {print $3}' <<< "$linking")"
        if [[ "$location" != "$root/"* ]]; then
            printf 'Dependency escaped the AppImage: %s -> %s (%s)\n' "$elf" "$library" "$location" >&2
            exit 1
        fi
    done < <(sed -nE '/\(NEEDED\)/s/.*\[(.*)\].*/\1/p' <<< "$dynamic")
done

QT_QPA_PLATFORM=offscreen "$root/AppRun" --version | tee version.log
grep -F "$version" version.log
"$root/usr/bin/git-manager-commit-job" --version | grep -F "$version"
"$root/usr/libexec/git-manager/git-flow" version | grep -E '2\.1\.0.*git-flow-next|git-flow-next.*2\.1\.0'

# Exercise both the packaged runtime's no-FUSE launch and its actual X11
# platform plugin, with a disposable display and fully isolated settings.
status=0
QT_QPA_PLATFORM=xcb APPIMAGE_EXTRACT_AND_RUN=1 xvfb-run -a timeout --kill-after=5s 12s "$image" > startup.log 2>&1 || status=$?
cat startup.log
test "$status" = 124
if grep -Eiq 'could not load the Qt platform plugin|no Qt platform plugin could be initialized|error while loading shared libraries' startup.log; then
    exit 1
fi
echo 'AppImage verified: extraction, bundled runtime, original icon, launcher, versions, Flow engine and X11 startup.'
sha256sum "$image"

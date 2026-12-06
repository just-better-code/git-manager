#!/usr/bin/env bash
# Run only in a disposable Fedora container; dnf performs an actual install.
set -euo pipefail
trap 'printf "RPM runtime verification failed at line %s: %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR
package="${1:?Pass the RPM to install}"
. /etc/os-release
test "$ID" = fedora
test "$VERSION_ID" = 43
architecture="$(uname -m)"
[[ "$architecture" = x86_64 || "$architecture" = aarch64 ]]
test "$(rpm -qp --qf '%{NAME} %{ARCH}' "$package")" = "git-manager $architecture"
version="$(rpm -qp --qf '%{VERSION}' "$package")"
dnf -y --setopt=install_weak_deps=False install "$package"
test "$(rpm -q --qf '%{VERSION}' git-manager)" = "$version"
rpm -V git-manager

desktop=/usr/share/applications/io.github.justbettercode.GitManager.desktop
desktop-file-validate "$desktop"
grep -Eq '^Exec=git-manager( %[FU])?$' "$desktop"
test -s /usr/share/icons/hicolor/512x512/apps/io.github.justbettercode.GitManager.app.png
test -s "/usr/share/locale/Git Manager/supported-languages.txt"
test -s "/usr/share/Git Manager/emoji.json"
for notice in LICENSE git-flow-LICENSE lucide-LICENSE; do
  test -s "/usr/share/licenses/git-manager/$notice"
done
for binary in /usr/bin/git-manager /usr/bin/gittyup-indexer /usr/bin/gittyup-relauncher /usr/bin/git-manager-commit-job; do
  linking="$(ldd "$binary")"
  if [[ "$linking" == *'not found'* ]]; then
    echo "$linking" >&2
    exit 1
  fi
  if readelf -d "$binary" | grep -E '\((RPATH|RUNPATH)\)' | grep -v '\$ORIGIN'; then
    echo "Non-portable runtime path in $binary" >&2
    exit 1
  fi
done
temporary="$(mktemp -d)"
xvfb_pid=
trap 'if [[ -n "$xvfb_pid" ]]; then kill "$xvfb_pid" 2>/dev/null || true; fi; rm -rf "$temporary"' EXIT
export XDG_CONFIG_HOME="$temporary/config" XDG_DATA_HOME="$temporary/data"
export XDG_CACHE_HOME="$temporary/cache" XDG_RUNTIME_DIR="$temporary/runtime"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent
unset LD_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH GIT_MANAGER_GIT_FLOW
QT_QPA_PLATFORM=offscreen git-manager --version | grep -F "$version"
git-manager-commit-job --version
/usr/libexec/git-manager/git-flow version | grep -F '2.1.0'

# Run the actual X11 application, not only the offscreen version check.
Xvfb -displayfd 3 -screen 0 1280x800x24 -nolisten tcp \
  3>"$temporary/display" >"$temporary/xvfb.log" 2>&1 &
xvfb_pid=$!
for i in {1..50}; do
  [[ ! -s "$temporary/display" ]] || break
  kill -0 "$xvfb_pid"
  sleep 0.1
done
test -s "$temporary/display"
export DISPLAY=":$(cat "$temporary/display")"
status=0
QT_QPA_PLATFORM=xcb timeout --kill-after=5s 5s git-manager >"$temporary/startup.log" 2>&1 || status=$?
cat "$temporary/startup.log"
test "$status" = 124
echo "Fedora 43 ($architecture): RPM installation, launcher, runtime libraries, Flow engine and X11 startup passed."
sha256sum "$package"

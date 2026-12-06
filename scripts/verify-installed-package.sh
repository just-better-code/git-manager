#!/usr/bin/env bash
# Run only in a disposable distro container (this installs the supplied package).
set -euo pipefail
trap 'printf "Runtime verification failed at line %s: %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR
package="${1:?Pass the package to install}"
. /etc/os-release
test "$ID" = ubuntu
test "$VERSION_ID" = 24.04
# The minimal Ubuntu container excludes documentation by default. A desktop
# install retains it, so include this package's notices in the runtime fixture.
printf 'path-include=/usr/share/doc/git-manager\npath-include=/usr/share/doc/git-manager/*\n' > /etc/dpkg/dpkg.cfg.d/zz-git-manager-verification
apt-get update
apt-get install -y --no-install-recommends "$package"
test "$(dpkg-query -W -f='${Status}' git-manager)" = 'install ok installed'
desktop=/usr/share/applications/io.github.justbettercode.GitManager.desktop
desktop-file-validate "$desktop"
grep -Eq '^Exec=git-manager( %[FU])?$' "$desktop"
test -f /usr/share/icons/hicolor/512x512/apps/io.github.justbettercode.GitManager.app.png
test -s /usr/share/doc/git-manager/git-flow-LICENSE
test -s /usr/share/doc/git-manager/lucide-LICENSE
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
export XDG_CONFIG_HOME="$temporary/config" XDG_DATA_HOME="$temporary/data"
export XDG_CACHE_HOME="$temporary/cache" XDG_RUNTIME_DIR="$temporary/runtime"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent
unset LD_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
QT_QPA_PLATFORM=offscreen git-manager --version
git-manager-commit-job --version
/usr/libexec/git-manager/git-flow version | grep git-flow-next
# Exercise the actual X11 desktop plugin, not just Qt's offscreen plugin.
status=0
QT_QPA_PLATFORM=xcb xvfb-run -a timeout --kill-after=5s 5s git-manager > "$temporary/startup.log" 2>&1 || status=$?
cat "$temporary/startup.log"
test "$status" = 124
echo 'Ubuntu 24.04: apt installation, launcher, runtime libraries, Flow engine and X11 startup passed.'
sha256sum "$package"

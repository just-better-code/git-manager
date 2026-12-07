#!/usr/bin/env bash
# Package an existing, already-built Ubuntu 24.04 x86_64 or aarch64 Release configuration.
set -euo pipefail
project="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build="$project/build/release"
pack="$project/pack/appimage"
source "$pack/host-libraries.sh"
. /etc/os-release
[[ "$ID" == ubuntu && "$VERSION_ID" == 24.04 && "$(uname -m)" =~ ^(x86_64|aarch64)$ ]] || {
    echo 'AppImage packaging requires an Ubuntu 24.04 x86_64 or aarch64 build environment.' >&2
    exit 1
}
arch=$(uname -m)
tools_dir=${APPIMAGE_TOOLS_DIR:-$project/build/tools}
case "$arch" in
    x86_64)
        appimagetool_digest=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
        runtime_digest=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
        ;;
    aarch64)
        appimagetool_digest=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
        runtime_digest=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
        ;;
esac
if [[ ${GIT_MANAGER_OFFLINE_BUILD:-0} == 1 || ${1:-} == --check-tools ]]; then
    printf '%s  %s\n' "$appimagetool_digest" "$tools_dir/appimagetool-$arch.AppImage" \
        "$runtime_digest" "$tools_dir/runtime-$arch" | sha256sum --check --strict
fi
for command in patchelf qmake6 ldd readelf desktop-file-validate dpkg-query file; do
    command -v "$command" >/dev/null
done
if [[ ${1:-} == --check-tools ]]; then exit 0; fi
version="$(cat "$build/Version.txt")"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+([.-][a-zA-Z0-9.-]+)?$ ]]
for binary in git-manager gittyup-indexer gittyup-relauncher git-manager-commit-job; do
    test -x "$build/$binary"
done
test -x "$project/build/tools/git-flow"
test -s "$project/build/tools/git-flow-LICENSE"

work="$(mktemp -d "$project/build/appimage.XXXXXX")"
trap 'rm -rf -- "$work"' EXIT
appdir="$work/GitManager.AppDir"
mkdir -p "$appdir/usr/lib" "$project/build/packages"
export LC_ALL=C
unset LD_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH

# Use the exact staged CMake component, including built-in resources and languages.
DESTDIR="$appdir" cmake --install "$build" --prefix /usr --component "Git Manager" --strip
install -Dm755 "$project/build/tools/git-flow" "$appdir/usr/libexec/git-manager/git-flow"
notices="$appdir/usr/share/doc/git-manager"
install -Dm644 "$project/build/tools/git-flow-LICENSE" "$notices/git-flow-LICENSE"
install -Dm644 "$project/LICENSE.md" "$notices/copyright"
install -Dm644 "$project/rsrc/lucide/LICENSE" "$notices/lucide-LICENSE"
install -Dm644 "$project/README.md" "$notices/README.md"
install -Dm755 "$pack/AppRun" "$appdir/AppRun"
install -Dm644 "$pack/qt.conf" "$appdir/usr/bin/qt.conf"
desktop=io.github.justbettercode.GitManager.desktop
icon=io.github.justbettercode.GitManager.app.png
# TryExec would make this launcher disappear on systems without a host installation.
sed '/^TryExec=/d' "$appdir/usr/share/applications/$desktop" > "$appdir/$desktop"
desktop-file-validate "$appdir/$desktop"
ln -s "usr/share/icons/hicolor/512x512/apps/$icon" "$appdir/$icon"
ln -s "$icon" "$appdir/.DirIcon"

# Copy only the system Qt runtime plugins, not development tools or host desktop themes.
qt_plugins="$(qmake6 -query QT_INSTALL_PLUGINS)"
plugin_dest="$appdir/usr/lib/qt6/plugins"
for relative in platforms/libqxcb.so platforms/libqoffscreen.so \
    platforminputcontexts/libcomposeplatforminputcontextplugin.so \
    imageformats/libqjpeg.so imageformats/libqsvg.so iconengines/libqsvgicon.so \
    tls/libqopensslbackend.so; do
    install -Dm644 "$qt_plugins/$relative" "$plugin_dest/$relative"
done
shopt -s nullglob
for directory in imageformats iconengines platforminputcontexts tls xcbglintegrations \
    wayland-decoration-client wayland-graphics-integration-client wayland-shell-integration; do
    for plugin in "$qt_plugins/$directory"/lib*.so; do
        # All selected plugin directories come from the baseline Qt installation.
        install -Dm644 "$plugin" "$plugin_dest/$directory/${plugin##*/}"
    done
done
for plugin in "$qt_plugins/platforms"/libqwayland*.so; do
    install -Dm644 "$plugin" "$plugin_dest/platforms/${plugin##*/}"
done

# Keep license/attribution of each bundled distribution package, including Qt
# plugin packages, and a manifest identifying its exact corresponding source.
manifest="$notices/bundled-packages.tsv"
mkdir -p "$notices/dependencies"
cp -aL /usr/share/common-licenses "$notices/dependencies/common-licenses"
printf 'binary package\tbinary version\tsource package\tsource version\n' > "$manifest"
record_license() {
    local file="$1" package result='' candidate canonical alternate
    canonical="$(readlink -f "$file")"
    # Debian package metadata can use pre- or post-usrmerge paths.
    if [[ "$canonical" == /usr/lib/* ]]; then
        alternate="${canonical#/usr}"
    else
        alternate="/usr$canonical"
    fi
    for candidate in "$file" "$canonical" "$alternate"; do
        if result="$(dpkg-query -S "$candidate" 2>/dev/null)"; then
            result="${result%%$'\n'*}"
            break
        fi
    done
    package="${result%%: /*}"
    if [[ -z "$package" ]]; then
        echo "Missing distribution license metadata for $file" >&2
        return 1
    fi
    if [[ ! -e "$notices/dependencies/$package.copyright" ]]; then
        install -m644 "/usr/share/doc/${package%%:*}/copyright" "$notices/dependencies/$package.copyright"
        dpkg-query -W -f='${binary:Package}\t${Version}\t${source:Package}\t${source:Version}\n' "$package" >> "$manifest"
    fi
}
for plugin in "$plugin_dest"/*/*.so; do
    record_license "$qt_plugins/${plugin#"$plugin_dest/"}"
done

# ldd provides the full transitive linkage of the trustworthy, locally compiled
# application and distro plugins. Copy dependencies by the requested SONAME
# rather than by their real filename (which may be a versioned symlink target).
roots=( "$appdir/usr/bin/git-manager" "$appdir/usr/bin/gittyup-indexer"
        "$appdir/usr/bin/gittyup-relauncher" "$appdir/usr/bin/git-manager-commit-job"
        "$plugin_dest"/*/*.so )
for elf in "${roots[@]}"; do
    linking="$(ldd "$elf")"
    if [[ "$linking" == *'not found'* ]]; then
        printf 'Missing dependencies for %s:\n%s\n' "$elf" "$linking" >&2
        exit 1
    fi
    while read -r library source_file; do
        if is_host_library "$library"; then continue; fi
        [[ -f "$source_file" ]]
        destination="$appdir/usr/lib/$library"
        if [[ ! -f "$destination" ]]; then
            install -m644 "$source_file" "$destination"
            record_license "$source_file"
        fi
    done < <(awk '$2 == "=>" && $3 ~ /^\// {print $1, $3}' <<< "$linking")
done
# Qt's OpenSSL plugin may dlopen rather than directly link the SSL libraries.
for library in libssl.so.3 libcrypto.so.3; do
    if [[ ! -f "$appdir/usr/lib/$library" ]]; then
        source_file="$(ldconfig -p | awk -v so="$library" '$1 == so {if(!found++) print $NF}')"
        test -f "$source_file"
        install -m644 "$source_file" "$appdir/usr/lib/$library"
        record_license "$source_file"
    fi
done

# Relative per-object RUNPATH preserves direct launches of sibling helpers and
# does not leak a bundled LD_LIBRARY_PATH into host git/ssh subprocesses.
for elf in "${roots[@]}" "$appdir/usr/lib/"*.so*; do
    relative="$(realpath --relative-to="$(dirname "$elf")" "$appdir/usr/lib")"
    patchelf --set-rpath "\$ORIGIN/$relative" "$elf"
done

# Official fixed releases, with the SHA-256 recorded by their GitHub release
# asset metadata and independently checked against the downloaded binaries.
download() {
    local url="$1" digest="$2" file="$3"
    curl --fail --location --silent --show-error --retry 3 --max-time 180 "$url" -o "$file"
    printf '%s  %s\n' "$digest" "$file" | sha256sum --check --strict
}
if [[ ${GIT_MANAGER_OFFLINE_BUILD:-0} == 1 ]]; then
    cp "$tools_dir/appimagetool-$arch.AppImage" "$work/appimagetool"
    cp "$tools_dir/runtime-$arch" "$work/runtime"
else
    download "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-$arch.AppImage" \
        "$appimagetool_digest" "$work/appimagetool"
    download "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-$arch" \
        "$runtime_digest" "$work/runtime"
fi
chmod 755 "$work/appimagetool"
# An embedded runtime license is accessible with --appimage-license.
ARCH="$arch" VERSION="$version" APPIMAGE_EXTRACT_AND_RUN=1 "$work/appimagetool" \
    --no-appstream --runtime-file "$work/runtime" "$appdir" "$work/git-manager.AppImage"
output="$project/build/packages/git-manager_${version}_$arch.AppImage"
install -m755 "$work/git-manager.AppImage" "$output"
echo "AppImage: $output"

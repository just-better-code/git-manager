#!/usr/bin/env bash
set -euo pipefail
export GIT_NO_LAZY_FETCH=1

fail() { echo "$*" >&2; exit 1; }
case "${1:-}" in
  deb|app|rpm|dmg|source) ;;
  *) fail 'Expected package format deb, rpm, app, dmg or source.' ;;
esac
format=$1
if [[ $format == source ]]; then
  [[ $# == 1 ]] || fail 'Usage: package-target.sh source'
else
  [[ $# == 2 ]] || fail 'Usage: package-target.sh FORMAT ARCH'
  case "$2" in
    amd64) linux_arch=x86_64; mac_arch=x86_64 ;;
    arm64) linux_arch=aarch64; mac_arch=arm64 ;;
    *) fail 'Expected architecture amd64 or arm64.' ;;
  esac
fi
project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$project"
archive_tar=tar
build=$project/build/release

if [[ $format == dmg ]]; then
  [[ $(uname -s) == Darwin && $(uname -m) == "$mac_arch" && $(sysctl -n sysctl.proc_translated 2>/dev/null || true) != 1 ]] ||
    fail "Building dmg:$2 requires native $mac_arch macOS."
  qt=${MACOS_QT_ROOT:-${QT_ROOT_DIR:-}}
  if [[ -z $qt ]]; then
    qt=$project/build/qt/6.8.3/macos
    [[ -x $qt/bin/macdeployqt ]] || qt=$project/build/qt/6.8.3/clang_64
  fi
  [[ -x $qt/bin/macdeployqt ]] || fail 'Set MACOS_QT_ROOT to the Qt 6.8.3 macOS SDK with qt5compat.'
  MACOS_QT_ROOT=$(cd "$qt" && pwd)
  export MACOS_QT_ROOT
  build=$project/build/macos
  commands=(cmake ninja brew lipo hdiutil codesign)
elif [[ $format != source ]]; then
  [[ $(uname -s) == Linux && $(uname -m) == "$linux_arch" ]] ||
    fail "Building $format:$2 requires native $linux_arch Linux."
  [[ -r /etc/os-release ]] || fail 'Cannot identify the build distribution.'
  . /etc/os-release
  case $format in
    deb)
      [[ " $ID ${ID_LIKE:-} " =~ [[:space:]](ubuntu|debian)[[:space:]] ]] ||
        fail 'Build the DEB on Ubuntu or Debian.'
      commands=(cmake dpkg dpkg-deb dpkg-shlibdeps readelf)
      [[ $(dpkg --print-architecture) == "$2" ]] || fail "The native dpkg architecture must be $2."
      ;;
    rpm)
      [[ $ID == fedora ]] || fail 'Build the RPM on Fedora.'
      commands=(cmake rpm rpmbuild readelf)
      ;;
    app)
      [[ $ID == ubuntu && $VERSION_ID == 24.04 ]] || fail 'Build the AppImage on Ubuntu 24.04.'
      commands=(cmake readelf)
      ;;
  esac
fi
if [[ $format != source ]]; then
  for tool in "${commands[@]}"; do
    command -v "$tool" >/dev/null || fail "Missing build tool: $tool."
  done
  status=$(git status --porcelain --untracked-files=all --ignore-submodules=none)
  [[ -z $status ]] ||
    fail 'Packaging requires a clean checkout and pinned submodules. Commit or set aside local changes first.'
  engine=$project/build/tools/git-flow
  [[ -x $engine && -s $project/build/tools/git-flow-LICENSE ]] ||
    fail 'Prepare build/tools/git-flow and git-flow-LICENSE before packaging.'
  if [[ $format == dmg ]]; then
    lipo "$engine" -verify_arch "$mac_arch" || fail "Expected a $mac_arch git-flow-next engine."
  else
    machine=$(LC_ALL=C readelf -h "$engine" | sed -n 's/^ *Machine: *//p')
    case "$linux_arch:$machine" in
      'x86_64:Advanced Micro Devices X86-64'|'aarch64:AArch64') ;;
      *) fail "Expected a $linux_arch git-flow-next engine, found $machine." ;;
    esac
  fi
  [[ $("$engine" version) == '2.1.0 (git-flow-next)' ]] || fail 'Expected git-flow-next 2.1.0.'
  if [[ $format == app ]]; then bash scripts/package-appimage.sh --check-tools; fi
fi
if ! tar --version 2>/dev/null | grep -F 'GNU tar' >/dev/null; then
  command -v gtar >/dev/null || fail 'Install GNU tar (brew install gnu-tar on macOS) to create the source kit.'
  archive_tar=gtar
fi

scintilla_archive=${SCINTILLA_ARCHIVE:-$project/build/tools/scintilla566.tgz}
if [[ ! -f $scintilla_archive && -z ${SCINTILLA_ARCHIVE:-} ]]; then
  scintilla_archive=$build/_deps/scintilla-subbuild/scintilla-populate-prefix/src/scintilla566.tgz
fi
[[ -f $scintilla_archive ]] || fail 'Set SCINTILLA_ARCHIVE to the prepared Scintilla 5.6.6 source archive.'
scintilla_digest=b6b08598c68fac90990d010c1142494d707530602b5320753274d045c2b02189
if command -v sha256sum >/dev/null; then
  checksum=(sha256sum)
else
  checksum=(shasum -a 256)
fi
printf '%s  %s\n' "$scintilla_digest" "$scintilla_archive" | "${checksum[@]}" -c -

output=$project/build/packages
mkdir -p "$output"
work=$(mktemp -d "$project/build/package-target.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
source_dir=$work/git-manager
mkdir "$source_dir" "$work/result"
revision=$(git rev-parse --verify HEAD)
echo "Packaging commit $revision for $format${2:+:$2}"
git archive "$revision" | tar -xf - -C "$source_dir"
printf 'Git Manager %s\n' "$revision" > "$source_dir/SOURCE-REVISION.txt"
git ls-tree -rz "$revision" > "$work/tree"
while IFS= read -r -d '' entry; do
  [[ $entry == '160000 commit '* ]] || continue
  path=${entry#*$'\t'}
  oid=${entry%%$'\t'*}
  oid=${oid##* }
  if [[ ! -e "$path/.git" ]] || ! git -C "$path" cat-file -e "$oid^{commit}" 2>/dev/null; then
    fail "Prepare pinned submodule $path at $oid before packaging."
  fi
  if [[ $format != source && $(git -C "$path" rev-parse HEAD) != "$oid" ]]; then
    fail "$path must be checked out at $oid."
  fi
  mkdir -p "$source_dir/$path"
  git -C "$path" archive "$oid" | tar -xf - -C "$source_dir/$path"
  printf '%s %s\n' "$path" "$oid" >> "$source_dir/SOURCE-REVISION.txt"
done < "$work/tree"
mkdir -p "$source_dir/dep/scintilla"
tar -xzf "$scintilla_archive" -C "$source_dir/dep/scintilla"
printf 'Scintilla 5.6.6\n%s\nSHA-256 %s\n' \
  'https://downloads.sourceforge.net/project/scintilla/scintilla/5.6.6/scintilla566.tgz' \
  "$scintilla_digest" > "$source_dir/SOURCE-INPUTS.txt"
if [[ $format != source ]]; then
  scintilla=$project/dep/scintilla/scintilla
  if [[ ! -e $scintilla/include/Scintilla.h ]]; then
    scintilla=${SCINTILLA_SOURCE_DIR:-$build/_deps/scintilla-src}
  fi
  [[ -f $scintilla/include/Scintilla.h ]] || fail 'Prepare an extracted Scintilla 5.6.6 source tree and set SCINTILLA_SOURCE_DIR.'
  diff -qr "$source_dir/dep/scintilla/scintilla" "$scintilla" ||
    fail 'The prepared Scintilla sources differ from the pinned archive.'
  SCINTILLA_SOURCE_DIR=$(cd "$scintilla" && pwd)
  export SCINTILLA_SOURCE_DIR GIT_MANAGER_OFFLINE_BUILD=1 HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_ANALYTICS=1
fi

# Normalize tar headers across builders. Archive the clean inputs before CMake
# writes generated files into the native build.
timestamp=$(git show -s --format=%ct "$revision")
LC_ALL=C "$archive_tar" --format=gnu --sort=name --mtime="@$timestamp" \
  --owner=0 --group=0 --numeric-owner --mode='a=rX,u+w' \
  -C "$work" -cf - git-manager | gzip -n > "$work/source.tar.gz"

if [[ $format == source ]]; then
  # A source-only export has no configured CMake build directory.
  version=
  for component in MAJOR MINOR PATCH; do
    number=$(sed -nE "s/^set\\(GITTYUP_VERSION_$component ([0-9]+)\\)$/\\1/p" "$source_dir/CMakeLists.txt")
    [[ $number =~ ^[0-9]+$ ]] || fail "Cannot read GITTYUP_VERSION_$component from commit $revision."
    version=${version:+$version.}$number
  done
elif [[ $format == dmg ]]; then
  MACOS_ARCH=$mac_arch bash scripts/package-macos.sh
  version=$(cat "$build/Version.txt")
else
  bash scripts/dev.sh configure -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    "-DFETCHCONTENT_SOURCE_DIR_SCINTILLA=$SCINTILLA_SOURCE_DIR"
  case "$format" in
    deb) bash scripts/package-ubuntu.sh ;;
    rpm) bash scripts/package-fedora.sh ;;
    app)
      cmake --build "$build" --target gittyup --parallel "${BUILD_JOBS:-2}"
      bash scripts/package-appimage.sh
      ;;
  esac
  version=$(cat "$build/Version.txt")
fi

[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+([.-][a-zA-Z0-9.-]+)?$ ]] || fail 'Invalid package version.'
source_name=git-manager_${version}_source.tar.gz
mv "$work/source.tar.gz" "$work/result/$source_name"
(
  cd "$work/result"
  "${checksum[@]}" "$source_name"
) > "$work/result/$source_name.sha256"

for artifact in "$work/result/"*; do
  [[ -s $artifact ]] || fail 'The packaging script produced no artifact.'
  mv -f "$artifact" "$output/"
  echo "Package: $output/${artifact##*/}"
done

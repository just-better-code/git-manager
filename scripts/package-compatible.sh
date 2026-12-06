#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
action="${1:-help}"
builder=git-manager-build:ubuntu24.04
runtime=git-manager-runtime:ubuntu24.04
export BUILDX_CONFIG="${BUILDX_CONFIG:-$project_dir/build/docker-buildx}"
case "$action" in
  prepare)
    docker build --target builder -t "$builder" "$project_dir/pack/ubuntu"
    docker build --target runtime -t "$runtime" "$project_dir/pack/ubuntu"
    ;;
  build)
    source_dir="$(realpath "${2:?Usage: package-compatible.sh build SOURCE_SNAPSHOT [OUTPUT_DIRECTORY]}")"
    output_dir="${3:-$project_dir/build/packages}"
    mkdir -p "$output_dir"
    output_dir="$(realpath "$output_dir")"
    # Accept an explicit, prepared snapshot only. Never expose repository
    # metadata or the host build/sysroot to the build container.
    if [[ -n "$(find "$source_dir" -name .git -print -quit)" ]]; then
      echo 'SOURCE_SNAPSHOT must not contain Git metadata (.git).' >&2
      exit 1
    fi
    test -f "$source_dir/CMakeLists.txt"
    test ! -f "$source_dir/build/release/CMakeCache.txt"
    docker run --rm --network none \
      --mount "type=bind,source=$source_dir,target=/source" \
      --mount "type=bind,source=$output_dir,target=/packages" \
      -e BUILD_JOBS="${BUILD_JOBS:-2}" "$builder" bash -euc '
        test -f dep/scintilla/scintilla/include/Scintilla.h
        test -x build/tools/git-flow
        cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release \
          -DUSE_SYSTEM_GIT=ON -DUSE_SYSTEM_QT=ON
        bash scripts/package-ubuntu.sh
        cp build/packages/*.deb /packages/
        cp build/release/Version.txt /packages/
      '
    ;;
  verify)
    package="$(realpath "${2:?Usage: package-compatible.sh verify PACKAGE.deb}")"
    # apt installs in a disposable Ubuntu 24.04 container, never on the host.
    docker run --rm \
      --mount "type=bind,source=$package,target=/package.deb,readonly" \
      --mount "type=bind,source=$project_dir/scripts/verify-installed-package.sh,target=/verify.sh,readonly" \
      "$runtime" bash /verify.sh /package.deb
    ;;
  *)
    echo 'Usage: scripts/package-compatible.sh {prepare|build SOURCE_SNAPSHOT [OUTPUT_DIRECTORY]|verify PACKAGE.deb}' >&2
    exit 2
    ;;
esac

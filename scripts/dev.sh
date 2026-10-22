#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$project_dir/build/release"
action="${1:-build}"
if (($#)); then shift; fi
case "$action" in
  configure)
    cmake -S "$project_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release -DUSE_SYSTEM_GIT=ON "$@"
    ;;
  build)
    cmake --build "$build_dir" --parallel "${BUILD_JOBS:-2}" "$@"
    ;;
  test)
    cmake --build "$build_dir" --target check_build --parallel "${BUILD_JOBS:-2}"
    export GIT_MANAGER_GIT_FLOW="${GIT_MANAGER_GIT_FLOW:-$project_dir/build/tools/git-flow}"
    ctest --test-dir "$build_dir" --output-on-failure "$@"
    ;;
  run)
    exec "$build_dir/git-manager" "$@"
    ;;
  package)
    exec bash "$project_dir/scripts/package-ubuntu.sh" "$@"
    ;;
  verify-package)
    exec python3 "$project_dir/scripts/verify-ubuntu-package.py" "$@"
    ;;
  *)
    echo "Usage: scripts/dev.sh {configure|build|test|run|package|verify-package} [arguments]" >&2
    exit 2
    ;;
esac

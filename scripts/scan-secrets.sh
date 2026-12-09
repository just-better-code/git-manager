#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
version=8.30.1
tool_dir="$project_dir/build/tools/gitleaks"
binary="$tool_dir/gitleaks"

if [[ ! -x "$binary" ]] || [[ "$("$binary" version)" != "$version" ]]; then
  case "$(uname -s)/$(uname -m)" in
    Linux/x86_64)
      arch=x64
      archive_sha=551f6fc83ea457d62a0d98237cbad105af8d557003051f41f3e7ca7b3f2470eb
      ;;
    Linux/aarch64|Linux/arm64)
      arch=arm64
      archive_sha=e4a487ee7ccd7d3a7f7ec08657610aa3606637dab924210b3aee62570fb4b080
      ;;
    *)
      echo 'The pinned scanner bootstrap supports Linux x86_64 and ARM64. Run Gitleaks 8.30.1 with .gitleaks.toml on other systems.' >&2
      exit 1
      ;;
  esac
  mkdir -p "$tool_dir"
  stage="$(mktemp -d "$tool_dir/download.XXXXXX")"
  trap 'rm -rf -- "$stage"' EXIT
  archive="gitleaks_${version}_linux_${arch}.tar.gz"
  curl --fail --location --retry 2 --proto '=https' \
    "https://github.com/gitleaks/gitleaks/releases/download/v${version}/${archive}" \
    -o "$stage/$archive"
  printf '%s  %s\n' "$archive_sha" "$stage/$archive" | sha256sum --check -
  tar -xzf "$stage/$archive" -C "$stage" gitleaks LICENSE
  install -m755 "$stage/gitleaks" "$binary"
  install -m644 "$stage/LICENSE" "$tool_dir/LICENSE"
fi

exec "$binary" git "$project_dir" --log-opts='--all --full-history' \
  --config "$project_dir/.gitleaks.toml" --redact=100 --no-banner

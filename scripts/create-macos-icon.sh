#!/usr/bin/env bash
set -euo pipefail
source_image="$1"
destination="$2"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
iconset="$work/App.iconset"
mkdir "$iconset"
for size in 16 32 128 256 512; do
  sips -z "$size" "$size" "$source_image" --out "$iconset/icon_${size}x${size}.png" >/dev/null
  sips -z "$((size * 2))" "$((size * 2))" "$source_image" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
mkdir -p "$(dirname "$destination")"
iconutil -c icns "$iconset" -o "$destination"

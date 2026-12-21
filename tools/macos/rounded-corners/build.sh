#!/usr/bin/env bash
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
OUT="${1:-$ROOT/build/rounded-corners}"
APP="$OUT/X1RoundedCorners.app"

mkdir -p "$APP/Contents/MacOS"
xcrun swiftc -O -target arm64-apple-macos15.0 \
  -framework AppKit \
  "$HERE/RoundedCornersCore.swift" "$HERE/main.swift" \
  -o "$APP/Contents/MacOS/X1RoundedCorners"
cp "$HERE/Info.plist" "$APP/Contents/Info.plist"
codesign --force --sign - --identifier com.x1.roundedcorners "$APP"
codesign --verify --strict "$APP"
echo "$APP"

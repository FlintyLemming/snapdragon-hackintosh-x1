#!/usr/bin/env bash
# Cross-compile the camera user-space tools (arm64, macOS 15+ ABI) -> build/stage5-camera/
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
if [[ -n "${MACOS_SDK:-}" ]]; then
  SDK="$MACOS_SDK"
elif [[ -d "$HOME/Documents/Github/xnulinux-dvm/toolchains/sdks/MacOSX26.1.sdk" ]]; then
  SDK="$HOME/Documents/Github/xnulinux-dvm/toolchains/sdks/MacOSX26.1.sdk"
elif command -v xcrun >/dev/null 2>&1; then
  SDK="$(xcrun --show-sdk-path)"
else
  echo "error: set MACOS_SDK to a macOS SDK path" >&2
  exit 1
fi
OUT="${OUT_DIR:-$ROOT/build/stage5-camera}"
CC=(/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -O2 -Wall -Wextra -Werror)
[[ "$(uname -s)" == "Darwin" ]] || CC+=(-fuse-ld=lld)
mkdir -p "$OUT"
"${CC[@]}" -I"$ROOT/tools/stage5-camera" -o "$OUT/x1-camsnap" "$ROOT/tools/stage5-camera/x1-camsnap.c"
file "$OUT/x1-camsnap"

# X1 Camera.app: the live preview window
APP="$OUT/X1 Camera.app"
mkdir -p "$APP/Contents/MacOS"
"${CC[@]}" -fobjc-arc -Wno-deprecated-declarations -I"$ROOT/tools/stage5-camera" \
  -framework AppKit -framework QuartzCore -framework ImageIO -framework CoreGraphics \
  -o "$APP/Contents/MacOS/X1Camera" "$ROOT/tools/stage5-camera/X1CameraViewer.m"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.x1.camera.viewer</string>
  <key>CFBundleName</key><string>X1 Camera</string>
  <key>CFBundleDisplayName</key><string>X1 Camera</string>
  <key>CFBundleExecutable</key><string>X1Camera</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.1</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSPrincipalClass</key><string>NSApplication</string>
</dict></plist>
EOF
file "$APP/Contents/MacOS/X1Camera"

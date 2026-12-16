#!/usr/bin/env bash
# Cross-compile the camera user-space tools (arm64, macOS 15+ ABI) -> build/stage5-camera/
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDK="${MACOS_SDK:-$HOME/Documents/Github/xnulinux-dvm/toolchains/sdks/MacOSX26.1.sdk}"
OUT="$ROOT/build/stage5-camera"
mkdir -p "$OUT"
/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -fuse-ld=lld -O2 -Wall -Wextra -Werror \
  -I"$ROOT/tools/stage5-camera" -o "$OUT/x1e-camsnap" "$ROOT/tools/stage5-camera/x1e-camsnap.c"
file "$OUT/x1e-camsnap"

# X1E Camera.app: the live preview window
APP="$OUT/X1E Camera.app"
mkdir -p "$APP/Contents/MacOS"
/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -fuse-ld=lld -O2 -Wall -Wextra -Werror -fobjc-arc \
  -Wno-deprecated-declarations -I"$ROOT/tools/stage5-camera" -framework AppKit -framework QuartzCore -framework ImageIO \
  -framework CoreGraphics -o "$APP/Contents/MacOS/X1ECamera" "$ROOT/tools/stage5-camera/X1ECameraViewer.m"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.x1e.camera.viewer</string>
  <key>CFBundleName</key><string>X1E Camera</string>
  <key>CFBundleDisplayName</key><string>X1E Camera</string>
  <key>CFBundleExecutable</key><string>X1ECamera</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.1</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSPrincipalClass</key><string>NSApplication</string>
</dict></plist>
EOF
file "$APP/Contents/MacOS/X1ECamera"

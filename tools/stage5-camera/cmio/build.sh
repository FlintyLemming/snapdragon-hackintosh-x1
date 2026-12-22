#!/usr/bin/env bash
# C5: cross-compile the CMIO camera extension and its installer app -> build/stage5-camera/X1 Camera Extension.app
# Signing happens on the target (codesign is there): sign the extension and its containing app separately.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
SRC="$ROOT/tools/stage5-camera/cmio"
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
APP="$OUT/X1 Camera Extension.app"
EXT_ID=com.x1.camera.sysext.Extension
EXT="$APP/Contents/Library/SystemExtensions/$EXT_ID.systemextension"
VERSION="${C5_VERSION:-1}"
# registerassistantservice: the Mach service name must start with one of the extension's App Groups (measured, 27.3)
APP_GROUP=com.x1.camera
# launchd runs CMIO extensions under the system "cmioextension" sandbox profile whatever the entitlements say (measured);
# temporary-exception.sbpl is not honoured there (deny sysctl-write). Kept for the record; C5_SANDBOX=false changes nothing.
SANDBOX="${C5_SANDBOX:-true}"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$EXT/Contents/MacOS"
CC=(/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -O2 -Wall -Wextra -Werror -fobjc-arc)
[[ "$(uname -s)" == "Darwin" ]] || CC+=(-fuse-ld=lld)
"${CC[@]}" -framework Foundation -framework SystemExtensions -o "$APP/Contents/MacOS/X1CameraInstaller" "$SRC/installer.m"
# Keep device and stream identities stable across local rebuilds.
ids="$OUT/camera-ids.h"
if [[ ! -s "$ids" ]]; then
  python3 - "$ids" <<'PYTHON'
import sys
import uuid
with open(sys.argv[1], 'x') as output:
    for name in ('DEVICE', 'STREAM'):
        print(f'#define X1_CAMERA_{name} "{uuid.uuid4()}"', file=output)
PYTHON
fi
"${CC[@]}" -include "$ids" -Wno-unused-parameter -framework Foundation -framework CoreMediaIO -framework CoreMedia -framework CoreVideo \
  -framework Accelerate -I"$ROOT/tools/stage5-camera" -o "$EXT/Contents/MacOS/$EXT_ID" "$SRC/X1CameraExtension.m"

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.x1.camera.sysext</string>
  <key>CFBundleName</key><string>X1 Camera Extension</string>
  <key>CFBundleExecutable</key><string>X1CameraInstaller</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>LSUIElement</key><true/>
</dict></plist>
EOF
cat > "$EXT/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>$EXT_ID</string>
  <key>CFBundleName</key><string>X1 Camera</string>
  <key>CFBundleDisplayName</key><string>X1 Camera</string>
  <key>CFBundleExecutable</key><string>$EXT_ID</string>
  <key>CFBundlePackageType</key><string>SYSX</string>
  <key>CFBundleShortVersionString</key><string>0.$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>NSSystemExtensionUsageDescription</key><string>X1 front camera (OV02C10)</string>
  <key>CMIOExtension</key><dict>
    <key>CMIOExtensionMachServiceName</key><string>$APP_GROUP.service</string>
  </dict>
</dict></plist>
EOF
cat > "$OUT/c5-host.entitlements" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>com.apple.developer.system-extension.install</key><true/>
</dict></plist>
EOF
# The CMIO extension runs sandboxed; the kext interface is sysctl, which the app sandbox does not open by itself.
# The SBPL exception (honoured because AMFI is off on this machine) allows the two sysctls and the Mach service name.
cat > "$OUT/c5-ext.entitlements" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>com.apple.security.app-sandbox</key><$SANDBOX/>
  <key>com.apple.security.application-groups</key><array><string>$APP_GROUP</string></array>
  <key>com.apple.security.temporary-exception.sbpl</key><array>
    <string>(allow sysctl-read sysctl-write (sysctl-name-prefix "debug.x1_camera"))</string>
    <string>(allow mach-register (global-name "$APP_GROUP.service"))</string>
  </array>
</dict></plist>
EOF
file "$APP/Contents/MacOS/X1CameraInstaller" "$EXT/Contents/MacOS/$EXT_ID"
echo "built $APP"

#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
MAC_HOST="${MAC_HOST:-mac-builder}"
REMOTE_DIR="/tmp/x1-vt-encoderd-build"
OUT_DIR="$ROOT/build/stage5-video"
mkdir -p "$OUT_DIR"

echo "==> Syncing x1-vt-encoderd sources to $MAC_HOST:$REMOTE_DIR..."
ssh "$MAC_HOST" "rm -rf $REMOTE_DIR && mkdir -p $REMOTE_DIR/daemon"
scp -q "$ROOT/tools/stage1-kc/native-video/X1VideoParavirtAbi.h" "$MAC_HOST:$REMOTE_DIR/"
scp -q "$ROOT/tools/stage1-kc/native-video/daemon/HevcMultiTileDpbRewriter.h" \
       "$ROOT/tools/stage1-kc/native-video/daemon/X1EmitWindow.h" \
       "$ROOT/tools/stage1-kc/native-video/daemon/X1Vpu33Limits.h" \
       "$ROOT/tools/stage1-kc/native-video/daemon/X1VtDecoder.h" \
       "$ROOT/tools/stage1-kc/native-video/daemon/x1_vt_encoderd.mm" "$MAC_HOST:$REMOTE_DIR/daemon/"

echo "==> Compiling universal (arm64 + arm64e) x1-vt-encoderd on $MAC_HOST..."
ssh "$MAC_HOST" "bash -lc '
set -euo pipefail
trap \"rm -rf $REMOTE_DIR\" ERR
cd $REMOTE_DIR
COMMON_FLAGS=\"-std=c++20 -fobjc-arc -O2 -Wall -Wextra -Wno-deprecated-declarations -I. -Idaemon \
  -framework Foundation -framework IOKit -framework CoreMedia -framework CoreVideo -framework VideoToolbox\"
clang++ -arch arm64  \$COMMON_FLAGS daemon/x1_vt_encoderd.mm -o x1-vt-encoderd.arm64
clang++ -arch arm64e \$COMMON_FLAGS daemon/x1_vt_encoderd.mm -o x1-vt-encoderd.arm64e
lipo -create x1-vt-encoderd.arm64 x1-vt-encoderd.arm64e -output x1-vt-encoderd
codesign --force --sign - x1-vt-encoderd
file x1-vt-encoderd
ls -lh x1-vt-encoderd
'"

scp -q "$MAC_HOST:$REMOTE_DIR/x1-vt-encoderd" "$OUT_DIR/x1-vt-encoderd"
ssh "$MAC_HOST" "rm -rf $REMOTE_DIR"
chmod +x "$OUT_DIR/x1-vt-encoderd"
echo "==> Built: $OUT_DIR/x1-vt-encoderd"

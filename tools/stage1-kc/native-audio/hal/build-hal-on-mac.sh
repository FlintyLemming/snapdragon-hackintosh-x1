#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
MAC_HOST="${MAC_HOST:-mac-builder}"
X1_BOARD="${X1_BOARD:-${X1E_BOARD:-asus-x1407qa}}"
case "$X1_BOARD" in
  asus-x1407qa) BOARD_CFLAGS="-DX1_BOARD_ASUS_X1407QA=1" ;;
  lenovo-83ed)  BOARD_CFLAGS="" ;;
  *) echo "ERROR: unsupported X1_BOARD='$X1_BOARD' (expected asus-x1407qa or lenovo-83ed)" >&2; exit 1 ;;
esac
REMOTE_DIR="~/x1-audio-hal"
OUT_DIR="$ROOT/build/stage5-audio"

mkdir -p "$OUT_DIR"
ssh -o BatchMode=yes "$MAC_HOST" "mkdir -p $REMOTE_DIR/hal"
scp -q "$ROOT/tools/stage1-kc/native-audio/X1AudioAbi.h" "$MAC_HOST:$REMOTE_DIR/"
scp -q "$ROOT/tools/stage1-kc/native-audio/hal/X1AudioPlugIn.c" \
       "$ROOT/tools/stage1-kc/native-audio/hal/Info.plist" \
       "$MAC_HOST:$REMOTE_DIR/hal/"

ssh -o BatchMode=yes "$MAC_HOST" "bash -euo pipefail -c '
cd $REMOTE_DIR
rm -rf X1Audio.driver
mkdir -p X1Audio.driver/Contents/MacOS
cp hal/Info.plist X1Audio.driver/Contents/Info.plist
# Build universal arm64 + arm64e slice so arm64e coreaudiod loads cleanly
clang -O2 -Wall -Wextra -Werror $BOARD_CFLAGS -bundle -arch arm64e -arch arm64 \
  -mmacosx-version-min=14.0 \
  -framework CoreAudio -framework CoreFoundation -framework IOKit \
  hal/X1AudioPlugIn.c -o X1Audio.driver/Contents/MacOS/X1Audio
codesign --force --sign - --timestamp=none X1Audio.driver
file X1Audio.driver/Contents/MacOS/X1Audio
codesign -dvvv X1Audio.driver 2>&1 | head -n 6
'"

rm -rf "$OUT_DIR/X1Audio.driver"
scp -rq "$MAC_HOST:$REMOTE_DIR/X1Audio.driver" "$OUT_DIR/X1Audio.driver"
echo "Built: $OUT_DIR/X1Audio.driver"

#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build the Hexagon payload on Linux or the host components on an arm64 Mac.
set -euo pipefail
cd "$(dirname "$0")"
out="$PWD/../../build/cdsp-npu"
mkdir -p "$out"
case "$(uname -s)" in
  Linux)
    clang --target=hexagon -mv73 -mhvx -mhvx-length=128b -O2 -fPIC -shared -nostdlib -fuse-ld=lld \
      -Wl,--hash-style=sysv -T hexagon_skel.lds -o "$out/libx1_npu_skel.so" npu_skel.c
    ;;
  Darwin)
    clang -arch arm64 -O2 -dynamiclib libcdsprpc.c ../stage1-kc/native-display/X1FastRpcCore.c \
      -framework CoreFoundation -framework IOKit -install_name /usr/local/lib/libcdsprpc.dylib \
      -o "$out/libcdsprpc.dylib"
    clang -arch arm64 -O2 npud/x1_npud.c "$out/libcdsprpc.dylib" -o "$out/x1-npud"
    clang++ -arch arm64 -std=c++17 -O2 -DACCELERATE_NEW_LAPACK -fobjc-arc ane_system/x1_aned.mm \
      -framework Foundation -framework IOSurface -framework IOKit -framework CoreFoundation \
      -framework Accelerate -o "$out/x1-aned"
    clang -arch arm64 -O2 ane_bridge/x1_ane_stat.c -o "$out/x1-ane-stat"
    xcrun swiftc -swift-version 5 -O -target arm64-apple-macos13.0 tests/live-text.swift -o "$out/live-text"
    for file in libcdsprpc.dylib x1-npud x1-ane-stat live-text; do
      codesign --force --sign - "$out/$file"
      codesign --verify --strict "$out/$file"
    done
    codesign --force --sign - --entitlements ane_system/x1-aned.entitlements "$out/x1-aned"
    codesign --verify --strict "$out/x1-aned"
    ;;
  *) echo 'Use Linux for Hexagon or macOS for arm64.' >&2; exit 1 ;;
esac

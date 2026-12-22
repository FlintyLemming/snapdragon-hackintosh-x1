#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cdsp=../../stage1-kc/native-cdsp
display=../../stage1-kc/native-display
flags=(-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -I"$cdsp" -I"$display")
clang "${flags[@]}" -c "$cdsp/X1CdspCore.c" -o "$tmp/cdsp.o"
clang "${flags[@]}" -c "$display/X1FastRpcCore.c" -o "$tmp/rpc.o"
clang++ -std=c++17 "${flags[@]}" "$cdsp/test_cdsp_host.cpp" "$tmp/cdsp.o" "$tmp/rpc.o" -o "$tmp/host"
"$tmp/host"
# X1PlatformShared.h under a mock IOKit: empty stand-in headers, the test itself supplies the types
mkdir -p "$tmp/stub/IOKit" "$tmp/stub/kern" "$tmp/stub/libkern/c++"
touch "$tmp/stub/IOKit/IOLib.h" "$tmp/stub/IOKit/IOLocks.h" "$tmp/stub/IOKit/IOService.h" "$tmp/stub/kern/clock.h" "$tmp/stub/libkern/c++/OSNumber.h"
for k in 0 1; do
  clang++ -std=c++17 "${flags[@]}" -I"$tmp/stub" -DKEXT="$k" -c "$display/test_platform_shared_host.cpp" -o "$tmp/kext$k.o"
done
clang++ -std=c++17 "${flags[@]}" "$display/test_platform_shared_host.cpp" "$tmp/kext0.o" "$tmp/kext1.o" -pthread -o "$tmp/shared"
"$tmp/shared"
clang++ -std=c++17 "${flags[@]}" test_compare.cpp -o "$tmp/compare"
"$tmp/compare"
python3 test_measure.py
python3 test_boot.py

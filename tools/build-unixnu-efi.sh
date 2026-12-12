#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_ROOT="$ROOT_DIR/build/edk2-env"
EDK2_DIR="$BUILD_ROOT/mu_basecore"
SRC_STAGE="$BUILD_ROOT/src"
WORK_DIR="$BUILD_ROOT/work"
OUT_EFI="$ROOT_DIR/build/efi"
JOBS="$(nproc 2>/dev/null || echo 8)"

mkdir -p "$BUILD_ROOT" "$SRC_STAGE" "$WORK_DIR" "$OUT_EFI"

if [ ! -f "$EDK2_DIR/MdePkg/MdePkg.dec" ]; then
  echo "==> Cloning microsoft/mu_basecore (release/202608, shallow)..."
  git clone --depth 1 -b release/202608 https://github.com/microsoft/mu_basecore.git "$EDK2_DIR"
fi

if [ ! -f "$EDK2_DIR/MdePkg/Library/BaseFdtLib/libfdt/libfdt/fdt.c" ] || \
   [ ! -d "$EDK2_DIR/MdePkg/Library/MipiSysTLib/mipisyst/library/include" ] || \
   [ ! -d "$EDK2_DIR/BaseTools/Source/C/BrotliCompress/brotli/c" ]; then
  echo "==> Initializing required mu_basecore submodules..."
  git -C "$EDK2_DIR" submodule update --init --depth 1 \
    MdePkg/Library/BaseFdtLib/libfdt \
    MdePkg/Library/MipiSysTLib/mipisyst \
    BaseTools/Source/C/BrotliCompress/brotli
fi

if [ ! -x "$EDK2_DIR/BaseTools/Source/C/bin/GenFw" ]; then
  echo "==> Building EDK2 BaseTools C utilities..."
  make -C "$EDK2_DIR/BaseTools/Source/C" -j"$JOBS"
fi

# Copy read-only refs into build staging so refs/ stays 100% untouched
rm -rf "$SRC_STAGE/package" "$SRC_STAGE/DarwinBoot"
cp -a "$ROOT_DIR/refs/UniXNU_UniXNU/package" "$SRC_STAGE/package"
cp -a "$ROOT_DIR/refs/UniXNU_DarwinBoot" "$SRC_STAGE/DarwinBoot"
for p in "$ROOT_DIR"/patches/efi/darwinboot-*.patch; do
  [ -f "$p" ] && patch -p1 -d "$SRC_STAGE/DarwinBoot" -i "$p"
done

export WORKSPACE="$WORK_DIR"
export PACKAGES_PATH="$SRC_STAGE/package:$SRC_STAGE/DarwinBoot:$EDK2_DIR"
export EDK_TOOLS_PATH="$EDK2_DIR/BaseTools"
export CONF_PATH="$WORK_DIR/Conf"
export PYTHON_COMMAND="python3"
export CLANG_BIN="/usr/bin/"
export PATH="$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:$PATH"

mkdir -p "$CONF_PATH"
for f in target tools_def build_rule; do
  cp -f "$EDK_TOOLS_PATH/Conf/$f.template" "$CONF_PATH/$f.txt"
done

echo "==> Building UniXNUPkg (RELEASE, AARCH64, CLANGPDB)..."
build -p UniXNUPkg/UniXNUPkg.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n "$JOBS"

echo "==> Building DarwinBootPkg (RELEASE, AARCH64, CLANGPDB)..."
build -p DarwinBootPkg/DarwinBoot.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n "$JOBS"

cp -f "$WORK_DIR/Build/UniXNU/RELEASE_CLANGPDB/AARCH64/UniXNU.efi" "$OUT_EFI/UniXNU.efi"
cp -f "$WORK_DIR/Build/UniXNU/RELEASE_CLANGPDB/AARCH64/HelloPayload.efi" "$OUT_EFI/HelloPayload.efi"
cp -f "$WORK_DIR/build/DarwinBoot/RELEASE_CLANGPDB/AARCH64/DarwinBoot.efi" "$OUT_EFI/DarwinBoot.efi"

echo "==> Built EFI binaries in $OUT_EFI:"
ls -lh "$OUT_EFI"

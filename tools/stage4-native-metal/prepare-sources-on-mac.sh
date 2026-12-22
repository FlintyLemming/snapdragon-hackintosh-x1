#!/usr/bin/env bash
# Lay out ~/x1-native-metal on a Mac (Apple Silicon or Intel x86_64) so build-bundle-on-mac.sh can build
# NativeAdrenoMetalV2.bundle (v59 + compat + x145 + ds-mips + astc + rha, universal Adreno X1-85 & X1-45).
#
#   src/                 UniXNU/NativeMetal f884d7e (MIT) + v59 + compat + x145 + ds-mips + astc + rha (see LICENSE.NativeMetal)
#   mesa/                Mesa 85fda3b36405 (MIT) + patches/mesa-85fda3b-x1-ir3.patch (ir3 offset / subgroup / preamble / atomic fixes)
#   build-mesa-arm64e/   static arm64e Mesa compiler archives the bundle links against
#   venv/                Python with meson's mako dependency
#
# The v59 and Mesa patches are cumulative: they replace x1e-native-metal-all.patch, x1e-wave1-16-gpu-opt.patch,
# trackA-rt-pass-opt.patch, ui-smoothness-6layer-b1-b4.patch and air-absdiff-and-opencl.patch, which are kept
# only as history in history/. NativeMetal-x1-x145.patch layers universal runtime Adreno X1-45 (0x43030c00)
# support on top of v59 + compat without altering Adreno 740/750/X1-85 paths. NativeMetal-x1-ds-mips.patch
# adds Depth32Float_Stencil8 mip pyramids, enabled on X1-45 only. NativeMetal-x1-astc.patch adds
# the ASTC LDR and sRGB 2D formats. NativeMetal-x1-rha.patch imports '&RhA' (lossless RGBA16Float) IOSurfaces.
#
# Needs on the Mac: Xcode (macOS 27 SDK), Homebrew python (>= 3.10) meson ninja bison llvm@22 (or llvm), rustup nightly with rust-src.
# Usage: MAC_HOST=<ssh alias of your Mac | local> tools/stage4-native-metal/prepare-sources-on-mac.sh [--force]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MAC_HOST="${MAC_HOST:-mac-builder}"
FORCE="${1:-}"

WORK_DIR="${X1_NM_WORK:-${X1E_NM_WORK:-x1-native-metal}}"   # relative to the Mac user's home; build-bundle-on-mac.sh expects the default
PATCH_FILES=(
  "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1-v59.patch"
  "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1-compat.patch"
  "$ROOT/tools/stage4-native-metal/patches/mesa-85fda3b-x1-ir3.patch"
  "$ROOT/tools/stage4-native-metal/NativeMetal-x1-x145.patch"
  "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1-ds-mips.patch"
  "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1-astc.patch"
  "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1-rha.patch"
)

run_prepare() {
  if [ "$MAC_HOST" = "local" ]; then
    local local_nm_ref=""
    if [ -d "$ROOT/refs/UniXNU_NativeMetal/.git" ]; then
      local_nm_ref="$ROOT/refs/UniXNU_NativeMetal"
    fi
    mkdir -p "$HOME/$WORK_DIR/patches"
    cp "${PATCH_FILES[@]}" "$HOME/$WORK_DIR/patches/"
    FORCE="$FORCE" WORK_DIR="$WORK_DIR" LOCAL_NM_REF="$local_nm_ref" bash -s
  else
    ssh "$MAC_HOST" "mkdir -p ~/$WORK_DIR/patches"
    scp -q "${PATCH_FILES[@]}" "$MAC_HOST":"$WORK_DIR"/patches/
    ssh "$MAC_HOST" "FORCE=$FORCE WORK_DIR=$WORK_DIR LOCAL_NM_REF= bash -s"
  fi
}

run_prepare <<'REMOTE_EOF'
set -euo pipefail
WORK="$HOME/$WORK_DIR"
cd "$WORK"
if [ "$FORCE" = --force ]; then rm -rf src mesa build-mesa-arm64e; fi

if [ ! -d src ]; then
  if [ -n "${LOCAL_NM_REF:-}" ] && [ -d "$LOCAL_NM_REF/.git" ]; then
    git clone -q --no-hardlinks "$LOCAL_NM_REF" src
  else
    git clone -q https://github.com/UniXNU/NativeMetal.git src
  fi
  git -C src checkout -q f884d7ea60213e366d6b3da4d3427ac151b41ad2
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-v59.patch"
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-compat.patch"
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-x145.patch"
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-ds-mips.patch"
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-astc.patch"
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1-rha.patch"
fi

# Keep an old source directory intact if it lacks the compat + x145 + ds-mips + astc + rha stack.
# The patches touch the same files, so reverse them in order on a temporary clone.
check_stack() {
  local tmp p rc=0
  tmp="$(mktemp -d)"
  git clone -q --no-hardlinks src "$tmp/src" || rc=1
  # Patches also add files; a private index with intent-to-add entries puts those in the diff too.
  cp src/.git/index "$tmp/index" || rc=1
  GIT_INDEX_FILE="$tmp/index" git -C src add -A -N || rc=1
  GIT_INDEX_FILE="$tmp/index" git -C src diff --binary > "$tmp/dirty.patch"
  [ "$rc" != 0 ] || git -C "$tmp/src" apply --whitespace=nowarn "$tmp/dirty.patch" 2>/dev/null || rc=1
  for p in NativeMetal-x1-rha.patch NativeMetal-x1-astc.patch NativeMetal-x1-ds-mips.patch NativeMetal-x1-x145.patch NativeMetal-x1-compat.patch; do
    [ "$rc" = 0 ] || break
    git -C "$tmp/src" apply -R --whitespace=nowarn "$WORK/patches/$p" 2>/dev/null || rc=1
  done
  rm -rf "$tmp"
  return "$rc"
}
if ! check_stack; then
  echo "Source tree needs a refresh. Save any local changes before preparing again with --force." >&2
  exit 1
fi

if [ ! -d mesa ]; then
  git clone -q --filter=blob:none https://gitlab.freedesktop.org/mesa/mesa.git mesa
  git -C mesa checkout -q 85fda3b36405bcaea8bffc64aa4f2651dc90770d
  git -C mesa apply --whitespace=nowarn "$WORK/patches/mesa-85fda3b-x1-ir3.patch"
fi

BREW_PREFIX="$(brew --prefix 2>/dev/null || ([ -x /opt/homebrew/bin/brew ] && echo /opt/homebrew || echo /usr/local))"

if [ ! -x venv/bin/python3 ]; then
  # Mesa's meson.build needs Python >= 3.10; macOS's /usr/bin/python3 is 3.9, so use Homebrew's.
  "$BREW_PREFIX/bin/python3" -m venv venv
  venv/bin/pip install -q mako pyyaml packaging
fi

if [ ! -f build-mesa-arm64e/src/freedreno/ir3/libfreedreno_ir3.a ]; then
  export PATH="$WORK/venv/bin:$BREW_PREFIX/opt/bison/bin:$BREW_PREFIX/bin:$PATH"
  SDK=$(xcrun --sdk macosx --show-sdk-path)
  MESON_ARGS=(
    -Dbuildtype=release -Dplatforms= -Dgallium-drivers=softpipe -Dvulkan-drivers= -Dglx=disabled -Degl=disabled
    -Dopengl=true -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dshared-llvm=disabled -Dfreedreno-kmds=
    -Dtools=freedreno -Dxmlconfig=disabled -Dzstd=disabled -Dexpat=disabled -Dlibunwind=disabled -Dvalgrind=disabled
  )
  if [ "$(uname -m)" = "x86_64" ]; then
    cat > "$WORK/mesa-cross.ini" <<CROSS_EOF
[binaries]
c = ['xcrun', 'clang']
cpp = ['xcrun', 'clang++']
objc = ['xcrun', 'clang']
objcpp = ['xcrun', 'clang++']
ar = ['xcrun', 'ar']
strip = ['xcrun', 'strip']
python = '$WORK/venv/bin/python3'
python3 = '$WORK/venv/bin/python3'

[built-in options]
c_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']
cpp_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']
objc_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']
objcpp_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']
c_link_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']
cpp_link_args = ['-target', 'arm64e-apple-macos27.0', '-isysroot', '$SDK']

[host_machine]
system = 'darwin'
cpu_family = 'aarch64'
cpu = 'arm64e'
endian = 'little'
CROSS_EOF
    CC="xcrun clang" CXX="xcrun clang++" \
    meson setup build-mesa-arm64e mesa --cross-file "$WORK/mesa-cross.ini" "${MESON_ARGS[@]}"
  else
    printf "[binaries]\npython = '%s'\npython3 = '%s'\n" "$WORK/venv/bin/python3" "$WORK/venv/bin/python3" > "$WORK/mesa-native.ini"
    CC="xcrun clang" CXX="xcrun clang++" \
    CFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" CXXFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
    LDFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
    meson setup build-mesa-arm64e mesa --native-file "$WORK/mesa-native.ini" "${MESON_ARGS[@]}"
  fi
  ninja -C build-mesa-arm64e \
    src/c11/impl/libmesa_util_c11.a src/compiler/isaspec/libisaspec.a src/compiler/libcompiler.a \
    src/compiler/nir/libnir.a src/freedreno/common/libfreedreno_common.a src/freedreno/ir3/libfreedreno_ir3.a \
    src/freedreno/isa/libir3decode.a src/freedreno/isa/libir3encode.a src/util/blake3/libblake3.a \
    src/util/libmesa_util.a src/util/libmesa_util_simd.a
fi
echo "~/$WORK_DIR ready: NativeMetal f884d7e + v59 + compat + x145 + ds-mips + astc + rha, Mesa 85fda3b + ir3 fixes"
REMOTE_EOF

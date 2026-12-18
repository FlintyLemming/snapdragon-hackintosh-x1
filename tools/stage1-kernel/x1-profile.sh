# 由内核和 KC 两个构建入口共同加载。每个试验使用独立的版本头、链接布局和产物。
X1_KC_PROFILE="${X1_KC_PROFILE:-${X1E_KC_PROFILE:-legacy}}"
export X1_KC_PROFILE
X1_SOURCE="$ROOT/build/xnu-x1"
WORK="$X1_SOURCE"
OUT_EFI="$ROOT/build/efi"
KC27_BIN="$DVM/out/kc/kc27.bin"
DARWIN_VERSION=25.5.0
case "$X1_KC_PROFILE" in
  legacy) ;;
  26C60-control|26C60)
    WORK="$X1_SOURCE/$X1_KC_PROFILE"
    OUT_EFI="$WORK/efi"
    DARWIN_VERSION=27.3.0
    if [[ "$X1_KC_PROFILE" == 26C60 ]]; then
      KC27_BIN="$ROOT/build/26C60/kc-26C60-vma2.bin"
    fi
    ;;
  *) echo "Unknown X1_KC_PROFILE: $X1_KC_PROFILE" >&2; exit 1 ;;
esac

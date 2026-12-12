#!/bin/bash
# Shallow-clone (or refresh) the reference projects listed in docs/handbook/07-references-map.md into refs/.
# refs/ is git-ignored; the clones are read-only study material. Nothing here is built or executed.
#
# Usage: tools/fetch-refs.sh [--update]
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p refs

REPOS=(
  UniXNU/UniXNU UniXNU/DarwinBoot UniXNU/ArmCpu UniXNU/ArmDTPlatform UniXNU/Adreno740 UniXNU/AdrenoMetal
  UniXNU/GopFramebuffer UniXNU/Ath12kWifi UniXNU/ShengHidInput UniXNU/ShengUfs UniXNU/QcomBaseband
  UniXNU/UniXNU-sm8550-common UniXNU/UniXNU-sheng IssacL04/UniXNU-sm8750-common lenzhang/UniXNU-xiaomipad8pro
  Emilelu/UniXNU-sm8475-common
  Snapintosh/Snapintosh Snapintosh/q1n1 Snapintosh/SnapI2CHID Snapintosh/SnapAdreno Snapintosh/air2ir3 adamikoo/Snapintosh
  TravMurav/slbounce stephan-gh/qebspil sqlsec/meridian-woa
  CrossDarwin/macOS-ForSheng chiba233/Trogdor-ipadOS ry-diffusion/Chlorophyll yzddmr6/apfsprogs u0er/Unixnu-WCN7860-WiFiDriver
  yzddmr6/onepluspad-2pro-macos
  Denis0x00/UniXNU-j716f UniXNU/LLM-Docs UniXNU/NativeMetal
  zheznanohana/nekodrop
)

for r in "${REPOS[@]}"; do
  d="refs/${r//\//_}"
  if [ -d "$d/.git" ]; then
    if [ "${1:-}" = --update ]; then
      if git -C "$d" pull -q --ff-only 2>/dev/null; then
        echo "updated $r"
      else
        def_branch=$(git -C "$d" ls-remote --symref origin HEAD 2>/dev/null | awk '/^ref: refs\/heads\//{sub(/^refs\/heads\//,"",$2); print $2; exit}')
        if [ -n "${def_branch:-}" ] && git -C "$d" fetch -q --depth 1 --filter=blob:limit=2m origin "$def_branch" 2>/dev/null && git -C "$d" checkout -q -B "$def_branch" FETCH_HEAD 2>/dev/null; then
          echo "switched $r -> $def_branch"
        else
          echo "kept    $r"
        fi
      fi
    else
      echo "kept    $r"
    fi
  else
    # blobs over 2 MiB (images, firmware dumps, prebuilt archives) are skipped; source and docs are small
    timeout 600 git clone -q --depth 1 --filter=blob:limit=2m "https://github.com/$r" "$d" && echo "cloned  $r"
  fi
done
du -sh refs

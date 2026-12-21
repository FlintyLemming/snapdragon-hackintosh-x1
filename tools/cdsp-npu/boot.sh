#!/bin/sh
# SPDX-License-Identifier: MIT
# Optional wrappers for the two X1 launchd jobs. RunAtLoad owns the single PAS
# attempt. KeepAlive may restart npud but must never boot PAS.
#
# Environment overrides (default "auto"):
#   X1_CDSP_WAIT_VPU=auto|1|0  Wait for Iris VPU st=20 before PAS (auto skips when x1-vtpv=0)
#   X1_CDSP_IRQ=auto|1|0       Enable/require debug.x1_cdsp_irq (auto: 1 on 83ED, 0 on X1407QA)
#   X1_CDSP_COHERENT=auto|1|0  Enable/require debug.x1_cdsp_coherent (auto: 1 on 83ED, 0 on X1407QA)
set -eu
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH

fail() { echo "x1-npu: $*" >&2; exit 1; }
read_knob() { sysctl -n "debug.x1_$1" 2>/dev/null; }
set_knob() { sysctl -w "debug.x1_$1=$2" >/dev/null || fail "cannot set $1"; }

parse_mode() {
    case $2 in
        0|1) echo "$2" ;;
        ''|auto) echo "$3" ;;
        *) fail "invalid $1=$2" ;;
    esac
}

default_wait_vpu=1
bootargs=$(sysctl -n kern.bootargs 2>/dev/null || true)
case " $bootargs " in
    *' x1-vtpv=0 '*) default_wait_vpu=0 ;;
esac
if [ "$(read_knob vtpv_enable || true)" = 0 ]; then
    default_wait_vpu=0
fi

default_opt=1
case "${X1_BOARD:-}" in
    asus-x1407qa) default_opt=0 ;;
    lenovo-83ed|'')
        case "$(sysctl -d debug.x1_cdsp_fw 2>/dev/null || true)" in
            *X1407QA*) default_opt=0 ;;
        esac ;;
esac

want_vpu=$(parse_mode X1_CDSP_WAIT_VPU "${X1_CDSP_WAIT_VPU:-auto}" "$default_wait_vpu")
want_irq=$(parse_mode X1_CDSP_IRQ "${X1_CDSP_IRQ:-auto}" "$default_opt")
want_coherent=$(parse_mode X1_CDSP_COHERENT "${X1_CDSP_COHERENT:-auto}" "$default_opt")

desktop_ready() {
    pgrep -x WindowServer >/dev/null
}

video_ready() {
    desktop_ready || return 1
    case $(read_knob vpu_status) in
        'st=20 err=0 '*' sysErr=0 '* ) return 0 ;;
        *) return 1 ;;
    esac
}

transport_ready() {
    [ "$(read_knob cdsp_fw)" = 1 ] || return 1
    case "$(read_knob cdsp_stats) " in
        'stage=11 glinkUp=1 '*' rootPdStage=5 '*) return 0 ;;
        *) return 1 ;;
    esac
}

npud_ready() {
    transport_ready || return 1
    if [ "$want_irq" = 1 ]; then
        [ "$(read_knob cdsp_irq)" = 1 ] || return 1
    fi
    if [ "$want_coherent" = 1 ]; then
        [ "$(read_knob cdsp_coherent)" = 1 ] || return 1
    fi
    return 0
}

wait_for() {
    remaining=$2
    while ! "$1"; do
        [ "$remaining" -gt 0 ] || fail "timed out waiting for $1"
        remaining=$((remaining - 1))
        sleep 1
    done
}

case ${0##*/} in
    x1-npud-launch.sh)
        wait_for npud_ready 180
        exec /usr/local/bin/x1-npud ;;
    x1-cdsp-npu-boot.sh) ;;
    *) fail 'Install only as a CDSP boot or npud launch wrapper.' ;;
esac

read_knob cdsp_irq >/dev/null || fail "missing CDSP IRQ support"
read_knob cdsp_coherent >/dev/null || fail "missing CDSP coherency support"

# The VPU and CDSP both initialize the applications SMMU during startup.
# WindowServer can appear long before the first VPU initialization completes.
case $(read_knob cdsp_pas) in
    0)
        if [ "$want_vpu" = 1 ]; then
            # Let login and the first hardware video sessions settle. Readiness
            # alone was insufficient on 26C60. Never boot on a timeout.
            sleep 60
            wait_for video_ready 90
            sleep 3
            video_ready || fail 'VPU readiness changed'
            echo 'x1-npu: VPU ready, starting CDSP'
        else
            # VPU disabled (e.g. x1-vtpv=0 on X1407QA): wait for desktop settle.
            wait_for desktop_ready 90
            sleep 3
            desktop_ready || fail 'WindowServer readiness changed'
            echo 'x1-npu: VPU wait skipped, starting CDSP'
        fi
        [ "$(read_knob cdsp_pas)" = 0 ] || fail 'PAS stage changed'
        set_knob cdsp_fw 1
        set_knob cdsp_pas 2 ;;
    11) ;;
    *) fail 'unknown or intermediate PAS stage' ;;
esac
wait_for transport_ready 15
if [ "$want_irq" = 1 ]; then
    [ "$(read_knob cdsp_irq)" = 1 ] || set_knob cdsp_irq 1
fi
if [ "$want_coherent" = 1 ]; then
    [ "$(read_knob cdsp_coherent)" = 1 ] || set_knob cdsp_coherent 1
fi
npud_ready || fail 'CDSP settings did not take effect'
echo 'x1-npu: transport ready'

// SPDX-License-Identifier: MIT
// Clean-room Qualcomm SPMI PMIC Arbiter v7 + PMK8550 LPG PWM backlight driver
// for ASUS Vivobook 14 X1407QA (Snapdragon X / Purwa / qcom,x1p42100).
//
// Hardware specification (measured from live X1407QA DT/sysfs + upstream SPMI v7 /
// QCOM LPG / PMIC GPIO register specifications):
//   - SPMI v7 Arbiter (bus 0, EE 0):
//       core   = 0x0C400000 (0x3000)  ver @ +0x0, features @ +0x4, chnl map @ +0x2000 + 4*apid
//       cnfg   = 0x0C42D000 (0x4000)  owner table @ +0x0 + 4*apid (bits [2:0] = write EE)
//       obsrvr = 0x0C440000 (0x80000) offset = 0x8000 * ee + 0x20 * apid (read-only)
//       chnls  = 0x0C500000 (0x400000) offset = 0x1000 * apid (read/write, EE owner required)
//   - Backlight PWM: PMK8550 SID 0, LPG ch 0 base 0xE800 -> PPID 0x0E8 (routed via PMIC0 gpio5 func3)
//       0x05 PERPH_SUBTYPE  (0x0B PWM, 0x0C HI_RES_PWM, 0x02 LPG, 0x11 LPG_LITE)
//       0x41 PWM_SIZE_CLK   (preserved from UEFI; decodes active PWM bit width)
//       0x44 PWM_VALUE_LSB  (duty bits [7:0])
//       0x45 PWM_VALUE_MSB  (duty upper bits; 4-bit for 12-bit PWM)
//       0x46 ENABLE_CONTROL (bit 7 = output enable; lower bits preserved from UEFI)
//       0x47 PWM_SYNC       (bit 0 = latch shadow duty register)
//   - Optional Backlight Enable GPIO: PMC8380 SID 3, gpio4 base 0x8B00 -> PPID 0x38B (active-high)
//       0x05 PERPH_SUBTYPE  (0x10 LV, 0x11 MV, 0x12 LV_VIN2, 0x13 MV_VIN3)
//       0x40 MODE_CTL       (LV/MV bits [1:0] == 1 -> digital output)
//       0x44 DIG_OUT_SRC_CTL (bits [3:0] == 0 normal GPIO source; bit 7 = output level/invert)
//       0x46 EN_CTL         (bit 7 = pad enable)
//
// Safety: fails closed without writing hardware if Arbiter != v7, PPID 0x0E8 is not owned
// by EE0, UEFI clock/size is unconfigured, or any SPMI transaction returns an error.
#pragma once

#include <stdint.h>
#include <stddef.h>

namespace x1e_spmi_bl {

// SPMI PMIC Arbiter v7 physical windows (bus 0, EE 0)
static constexpr uint64_t kSpmiCorePhys      = 0x0C400000ULL;
static constexpr uint64_t kSpmiCoreSize      = 0x00003000ULL;
static constexpr uint64_t kSpmiCnfgPhys      = 0x0C42D000ULL;
static constexpr uint64_t kSpmiCnfgSize      = 0x00004000ULL;
static constexpr uint64_t kSpmiObsrvrPhys    = 0x0C440000ULL;
static constexpr uint64_t kSpmiObsrvrSize    = 0x00008000ULL; // EE0: 1024 * 0x20
static constexpr uint64_t kSpmiChnlsPhys     = 0x0C500000ULL;
static constexpr uint64_t kSpmiChnlsSize     = 0x00400000ULL; // 1024 * 0x1000
static constexpr uint64_t kSpmiChnlPageSize  = 0x00001000ULL;

// Arbiter v7 geometry & register indices
static constexpr uint32_t kSpmiVerMajor7     = 7u;
static constexpr uint32_t kMaxApids          = 1024u;
static constexpr uint32_t kAppsEe            = 0u;
static constexpr uint32_t kCoreChnlTableOff  = 0x2000u;
static constexpr uint32_t kObsrvrEeStride    = 0x8000u;
static constexpr uint32_t kObsrvrApidStride  = 0x20u;
static constexpr uint32_t kChnlApidStride    = 0x1000u;

// Per-channel register dword indices (within 0x20 observer or 0x1000 rw channel)
static constexpr uint32_t kChCmd             = 0u; // 0x00
static constexpr uint32_t kChConfig          = 1u; // 0x04
static constexpr uint32_t kChStatus          = 2u; // 0x08
static constexpr uint32_t kChWdata0          = 4u; // 0x10
static constexpr uint32_t kChWdata1          = 5u; // 0x14
static constexpr uint32_t kChRdata0          = 6u; // 0x18
static constexpr uint32_t kChRdata1          = 7u; // 0x1C

static constexpr uint32_t kStatusDone        = 1u << 0;
static constexpr uint32_t kStatusErrMask     = 0xEu; // FAILURE | DENIED | DROPPED
static constexpr uint8_t  kOpExtWriteL       = 0u;
static constexpr uint8_t  kOpExtReadL        = 1u;

// X1407QA PMIC peripheral addresses
static constexpr uint8_t  kPwmSid            = 0u;
static constexpr uint16_t kPwmPeriphBase     = 0xE800u;
static constexpr uint32_t kPwmPpid           = 0x0E8u;

static constexpr uint8_t  kBlEnSid           = 3u;
static constexpr uint16_t kBlEnPeriphBase    = 0x8B00u; // pmc8380 gpio@8800 + (4-1)*0x100
static constexpr uint32_t kBlEnPpid          = 0x38Bu;

// Qualcomm LPG / PWM register offsets
static constexpr uint8_t  kRegPerphSubtype   = 0x05u;
static constexpr uint8_t  kSubtypeLpg        = 0x02u;
static constexpr uint8_t  kSubtypePwm        = 0x0Bu;
static constexpr uint8_t  kSubtypeHiResPwm   = 0x0Cu;
static constexpr uint8_t  kSubtypeLpgLite    = 0x11u;

static constexpr uint8_t  kRegSizeClk        = 0x41u;
static constexpr uint8_t  kRegPwmValueLsb    = 0x44u;
static constexpr uint8_t  kRegPwmValueMsb    = 0x45u;
static constexpr uint8_t  kRegEnableCtrl     = 0x46u;
static constexpr uint8_t  kRegPwmSync        = 0x47u;

static constexpr uint8_t  kEnableCtrlOutBit  = 0x80u;
static constexpr uint8_t  kPwmSyncBit        = 0x01u;

static constexpr uint16_t kDefaultMaxRaw     = 4095u; // 12-bit default
static constexpr uint16_t kDefaultWakeRaw    = 2048u; // 50% of 12-bit

// Qualcomm SPMI LV/MV GPIO register offsets (PMC8380)
static constexpr uint8_t  kGpioSubtypeLv      = 0x10u;
static constexpr uint8_t  kGpioSubtypeMv      = 0x11u;
static constexpr uint8_t  kGpioSubtypeLvVin2  = 0x12u;
static constexpr uint8_t  kGpioSubtypeMvVin3  = 0x13u;
static constexpr uint8_t  kGpioRegModeCtl     = 0x40u;
static constexpr uint8_t  kGpioLvMvModeDirMask = 0x03u;
static constexpr uint8_t  kGpioModeOutput     = 0x01u;
static constexpr uint8_t  kGpioRegDigOutSrc   = 0x44u;
static constexpr uint8_t  kGpioDigOutSrcMask  = 0x0Fu;
static constexpr uint8_t  kGpioOutLevelBit    = 0x80u;
static constexpr uint8_t  kGpioRegEnCtl       = 0x46u;
static constexpr uint8_t  kGpioEnBit          = 0x80u;

static inline void ioBarrier()
{
#if defined(__aarch64__) || defined(__arm64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline constexpr uint32_t makePpid(uint8_t sid, uint16_t periphBase)
{
    return (static_cast<uint32_t>(sid & 0x0Fu) << 8) |
           static_cast<uint32_t>((periphBase >> 8) & 0xFFu);
}

static inline constexpr uint32_t obsrvrOffset(uint32_t ee, uint32_t apid)
{
    return kObsrvrEeStride * ee + kObsrvrApidStride * apid;
}

static inline constexpr uint32_t chnlOffset(uint32_t apid)
{
    return kChnlApidStride * apid;
}

static inline constexpr uint32_t encodeCmd(uint8_t opcode, uint8_t regOff, uint8_t byteCount)
{
    return (static_cast<uint32_t>(opcode & 0x1Fu) << 27) |
           (static_cast<uint32_t>(regOff) << 4) |
           static_cast<uint32_t>((byteCount > 0u ? (byteCount - 1u) : 0u) & 0x7u);
}

static inline bool hasClockConfigured(uint8_t subtype, uint8_t sizeClk)
{
    if (subtype == kSubtypeHiResPwm)
        return (sizeClk & 0x07u) != 0u;
    if (subtype == kSubtypePwm || subtype == kSubtypeLpg || subtype == kSubtypeLpgLite)
        return (sizeClk & 0x03u) != 0u;
    return sizeClk != 0u;
}

static inline uint16_t decodeMaxRaw(uint8_t subtype, uint8_t sizeClk)
{
    if (subtype == kSubtypeHiResPwm) {
        const uint32_t bits = 8u + static_cast<uint32_t>((sizeClk >> 4) & 0x07u); // 8..15 bits
        return static_cast<uint16_t>((1u << bits) - 1u);
    }
    if (subtype == kSubtypePwm || subtype == kSubtypeLpg || subtype == kSubtypeLpgLite) {
        const uint32_t bits = (sizeClk & 0x04u) ? 9u : 6u;
        return static_cast<uint16_t>((1u << bits) - 1u);
    }
    return kDefaultMaxRaw;
}

static inline void packPwmValue(uint16_t raw, uint16_t maxRaw, uint8_t out[2])
{
    if (raw > maxRaw)
        raw = maxRaw;
    const uint8_t hiMask = static_cast<uint8_t>((maxRaw >> 8) & 0xFFu);
    out[0] = static_cast<uint8_t>(raw & 0xFFu);
    out[1] = static_cast<uint8_t>((raw >> 8) & hiMask);
}

static inline uint16_t unpackPwmValue(const uint8_t in[2], uint16_t maxRaw)
{
    const uint8_t hiMask = static_cast<uint8_t>((maxRaw >> 8) & 0xFFu);
    const uint16_t val = static_cast<uint16_t>(
        static_cast<uint32_t>(in[0]) | (static_cast<uint32_t>(in[1] & hiMask) << 8));
    return (val <= maxRaw) ? val : maxRaw;
}

struct ApidLookup {
    int      apid;
    uint32_t owner;
    bool     found;
    bool     ownedByTargetEe;
    uint32_t arbVer;
    uint32_t apidCount;
};

static inline ApidLookup findApid(volatile const uint32_t *core,
                                  volatile const uint32_t *cnfg,
                                  uint32_t ppid,
                                  uint32_t targetEe = kAppsEe)
{
    ApidLookup res = { -1, 0xFFu, false, false, 0u, 0u };
    if (!core || !cnfg)
        return res;

    res.arbVer = core[0];
    res.apidCount = core[1] & 0x7FFu;
    if ((res.arbVer >> 28) != kSpmiVerMajor7 || res.apidCount == 0u || res.apidCount > kMaxApids)
        return res;

    const uint32_t tableBase = kCoreChnlTableOff >> 2;
    for (uint32_t i = 0u; i < res.apidCount; ++i) {
        const uint32_t map = core[tableBase + i];
        if (map == 0u || ((map >> 8) & 0xFFFu) != ppid)
            continue;
        const uint32_t owner = cnfg[i] & 0x7u;
        if (owner == targetEe) {
            res.apid = static_cast<int>(i);
            res.owner = owner;
            res.found = true;
            res.ownedByTargetEe = true;
            return res;
        }
        if (!res.found) {
            res.apid = static_cast<int>(i);
            res.owner = owner;
            res.found = true;
            res.ownedByTargetEe = false;
        }
    }
    return res;
}

static inline bool waitChannelDone(volatile uint32_t *statusReg,
                                   void (*delayUs)(uint32_t),
                                   uint32_t *outStatus = nullptr)
{
    uint32_t st = 0u;
    for (unsigned i = 0u; i < 2000u; ++i) {
        st = statusReg[0];
        if (st & kStatusDone) {
            if (outStatus)
                *outStatus = st;
            return (st & kStatusErrMask) == 0u;
        }
        if (delayUs)
            delayUs(5u);
    }
    if (outStatus)
        *outStatus = st;
    return false;
}

static inline int obsrvrRead(volatile uint32_t *obsrvrBase,
                             uint32_t ee,
                             uint32_t apid,
                             uint8_t regOff,
                             uint8_t *out,
                             uint8_t len,
                             void (*delayUs)(uint32_t),
                             uint32_t *outStatus = nullptr)
{
    if (!obsrvrBase || !out || apid >= kMaxApids || len == 0u || len > 8u)
        return -1;
    volatile uint32_t *ch = obsrvrBase + (obsrvrOffset(ee, apid) >> 2);
    ch[kChCmd] = encodeCmd(kOpExtReadL, regOff, len);
    ioBarrier();
    if (delayUs)
        delayUs(1u);
    if (!waitChannelDone(&ch[kChStatus], delayUs, outStatus))
        return -2;
    const uint32_t lo = ch[kChRdata0];
    const uint32_t hi = (len > 4u) ? ch[kChRdata1] : 0u;
    for (uint8_t b = 0u; b < len; ++b) {
        out[b] = static_cast<uint8_t>(((b < 4u) ? lo : hi) >> (8u * (b & 3u)));
    }
    return 0;
}

static inline int chnlWrite(volatile uint32_t *chnlPage,
                            uint8_t regOff,
                            const uint8_t *data,
                            uint8_t len,
                            void (*delayUs)(uint32_t),
                            uint32_t *outStatus = nullptr)
{
    if (!chnlPage || !data || len == 0u || len > 8u)
        return -1;
    uint32_t lo = 0u;
    uint32_t hi = 0u;
    for (uint8_t b = 0u; b < len; ++b) {
        if (b < 4u)
            lo |= static_cast<uint32_t>(data[b]) << (8u * b);
        else
            hi |= static_cast<uint32_t>(data[b]) << (8u * (b - 4u));
    }
    chnlPage[kChWdata0] = lo;
    if (len > 4u)
        chnlPage[kChWdata1] = hi;
    ioBarrier();
    chnlPage[kChCmd] = encodeCmd(kOpExtWriteL, regOff, len);
    ioBarrier();
    if (delayUs)
        delayUs(1u);
    if (!waitChannelDone(&chnlPage[kChStatus], delayUs, outStatus))
        return -2;
    return 0;
}

struct State {
    bool     ready;
    bool     probed;
    int      failCode;       // 0 = ok, -1 = bad arb/maps, -2 = ppid missing, -3 = not EE0 owner, -4 = spmi err, -5 = clk off
    uint32_t arbVer;
    uint32_t apidCount;

    int      pwmApid;
    uint32_t pwmOwner;
    bool     pwmOwnedByEe0;
    uint8_t  pwmSubtype;
    uint8_t  pwmSizeClk;
    uint8_t  enableCtrlBase; // bits [6:0] preserved from UEFI
    bool     pwmOutputOn;

    uint16_t maxRaw;
    uint16_t curRaw;
    uint16_t wakeRaw;

    int      blEnApid;
    uint32_t blEnOwner;
    bool     blEnReady;      // true iff PMC8380 SID3 gpio4 is EE0-owned active-high output
    uint8_t  blEnDigOutBase; // bits [6:0] preserved from UEFI

    uint32_t lastStatus;
};

static inline void resetState(State &st)
{
    st = {};
    st.pwmApid = -1;
    st.pwmOwner = 0xFFu;
    st.blEnApid = -1;
    st.blEnOwner = 0xFFu;
    st.maxRaw = kDefaultMaxRaw;
    st.curRaw = kDefaultWakeRaw;
    st.wakeRaw = kDefaultWakeRaw;
}

// Read-only probe via core/cnfg/obsrvr: verifies SPMI v7 + EE0 ownership of PPID 0x0E8,
// preserves UEFI's SIZE_CLK (0x41) and ENABLE_CONTROL (0x46) lower bits, and reads initial
// duty cycle from 0x44..0x45. Never writes hardware.
static inline bool probe(State &st,
                         volatile const uint32_t *core,
                         volatile const uint32_t *cnfg,
                         volatile uint32_t *obsrvr,
                         void (*delayUs)(uint32_t))
{
    resetState(st);
    st.probed = true;

    if (!core || !cnfg || !obsrvr) {
        st.failCode = -1;
        return false;
    }

    const ApidLookup pwm = findApid(core, cnfg, kPwmPpid, kAppsEe);
    st.arbVer = pwm.arbVer;
    st.apidCount = pwm.apidCount;
    st.pwmApid = pwm.apid;
    st.pwmOwner = pwm.owner;
    st.pwmOwnedByEe0 = pwm.ownedByTargetEe;

    if ((pwm.arbVer >> 28) != kSpmiVerMajor7 || pwm.apidCount == 0u || pwm.apidCount > kMaxApids) {
        st.failCode = -1;
        return false;
    }
    if (!pwm.found) {
        st.failCode = -2;
        return false;
    }
    if (!pwm.ownedByTargetEe) {
        st.failCode = -3;
        return false;
    }

    uint8_t subtype = 0u;
    uint8_t sizeClk = 0u;
    uint8_t dutyBytes[2] = { 0u, 0u };
    uint8_t enCtrl = 0u;

    if (obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(pwm.apid), kRegPerphSubtype, &subtype, 1u, delayUs, &st.lastStatus) != 0 ||
        obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(pwm.apid), kRegSizeClk, &sizeClk, 1u, delayUs, &st.lastStatus) != 0 ||
        obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(pwm.apid), kRegPwmValueLsb, dutyBytes, 2u, delayUs, &st.lastStatus) != 0 ||
        obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(pwm.apid), kRegEnableCtrl, &enCtrl, 1u, delayUs, &st.lastStatus) != 0) {
        st.failCode = -4;
        return false;
    }

    st.pwmSubtype = subtype;
    st.pwmSizeClk = sizeClk;
    st.enableCtrlBase = static_cast<uint8_t>(enCtrl & ~kEnableCtrlOutBit);
    st.pwmOutputOn = (enCtrl & kEnableCtrlOutBit) != 0u;

    if (!hasClockConfigured(subtype, sizeClk)) {
        // Fail closed rather than reprogramming unknown clock/prediv registers.
        st.failCode = -5;
        return false;
    }

    st.maxRaw = decodeMaxRaw(subtype, sizeClk);
    st.curRaw = unpackPwmValue(dutyBytes, st.maxRaw);
    const uint16_t halfRaw = static_cast<uint16_t>((static_cast<uint32_t>(st.maxRaw) + 1u) / 2u);
    st.wakeRaw = (st.curRaw > 0u) ? st.curRaw : halfRaw;

    // Optional: verify PMC8380 SID3 gpio4 (PPID 0x38B) for clean blank/unblank gating.
    const ApidLookup blEn = findApid(core, cnfg, kBlEnPpid, kAppsEe);
    st.blEnApid = blEn.apid;
    st.blEnOwner = blEn.owner;
    if (blEn.found && blEn.ownedByTargetEe) {
        uint8_t gSub = 0u, gMode = 0u, gOut = 0u, gEn = 0u;
        uint32_t gSt = 0u;
        if (obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(blEn.apid), kRegPerphSubtype, &gSub, 1u, delayUs, &gSt) == 0 &&
            obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(blEn.apid), kGpioRegModeCtl, &gMode, 1u, delayUs, &gSt) == 0 &&
            obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(blEn.apid), kGpioRegDigOutSrc, &gOut, 1u, delayUs, &gSt) == 0 &&
            obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(blEn.apid), kGpioRegEnCtl, &gEn, 1u, delayUs, &gSt) == 0) {
            const bool isLvMv = (gSub == kGpioSubtypeLv || gSub == kGpioSubtypeMv ||
                                 gSub == kGpioSubtypeLvVin2 || gSub == kGpioSubtypeMvVin3);
            const bool isOut = (gMode & kGpioLvMvModeDirMask) == kGpioModeOutput;
            const bool isNormalSrc = (gOut & kGpioDigOutSrcMask) == 0u;
            const bool isEnabledHigh = ((gEn & kGpioEnBit) != 0u) && ((gOut & kGpioOutLevelBit) != 0u);
            if (isLvMv && isOut && isNormalSrc && isEnabledHigh) {
                st.blEnDigOutBase = static_cast<uint8_t>(gOut & ~kGpioOutLevelBit);
                st.blEnReady = true;
            }
        }
    }

    st.failCode = 0;
    st.ready = true;
    return true;
}

// Program PWM duty (0x44..0x45) + PWM_SYNC (0x47=1), toggling ENABLE_CONTROL (0x46 bit 7)
// and optional PMC8380 gpio4 on blank (raw==0) / unblank (raw>0).
static inline int setBrightness(State &st,
                                volatile uint32_t *pwmChnlPage,
                                volatile uint32_t *obsrvr,
                                volatile uint32_t *blEnChnlPage,
                                uint16_t raw,
                                bool saveForWake,
                                uint16_t *outReadback,
                                void (*delayUs)(uint32_t))
{
    if (!st.ready || !st.pwmOwnedByEe0 || !pwmChnlPage || st.pwmApid < 0)
        return -1;

    if (raw > st.maxRaw)
        raw = st.maxRaw;

    uint8_t dutyBytes[2] = { 0u, 0u };
    packPwmValue(raw, st.maxRaw, dutyBytes);
    const uint8_t syncByte = kPwmSyncBit;

    if (raw == 0u) {
        if (chnlWrite(pwmChnlPage, kRegPwmValueLsb, dutyBytes, 2u, delayUs, &st.lastStatus) != 0)
            return -2;
        if (chnlWrite(pwmChnlPage, kRegPwmSync, &syncByte, 1u, delayUs, &st.lastStatus) != 0)
            return -3;
        const uint8_t dis = static_cast<uint8_t>(st.enableCtrlBase & ~kEnableCtrlOutBit);
        if (chnlWrite(pwmChnlPage, kRegEnableCtrl, &dis, 1u, delayUs, &st.lastStatus) != 0)
            return -4;
        st.pwmOutputOn = false;
        if (st.blEnReady && blEnChnlPage) {
            const uint8_t lo = static_cast<uint8_t>(st.blEnDigOutBase & ~kGpioOutLevelBit);
            (void)chnlWrite(blEnChnlPage, kGpioRegDigOutSrc, &lo, 1u, delayUs, nullptr);
        }
    } else {
        if (!st.pwmOutputOn && st.blEnReady && blEnChnlPage) {
            const uint8_t hi = static_cast<uint8_t>(st.blEnDigOutBase | kGpioOutLevelBit);
            (void)chnlWrite(blEnChnlPage, kGpioRegDigOutSrc, &hi, 1u, delayUs, nullptr);
        }
        if (chnlWrite(pwmChnlPage, kRegPwmValueLsb, dutyBytes, 2u, delayUs, &st.lastStatus) != 0)
            return -2;
        if (!st.pwmOutputOn) {
            const uint8_t en = static_cast<uint8_t>(st.enableCtrlBase | kEnableCtrlOutBit);
            if (chnlWrite(pwmChnlPage, kRegEnableCtrl, &en, 1u, delayUs, &st.lastStatus) != 0)
                return -4;
            st.pwmOutputOn = true;
        }
        if (chnlWrite(pwmChnlPage, kRegPwmSync, &syncByte, 1u, delayUs, &st.lastStatus) != 0)
            return -3;
    }

    st.curRaw = raw;
    if (saveForWake && raw > 0u)
        st.wakeRaw = raw;

    if (outReadback) {
        *outReadback = raw;
        if (obsrvr) {
            uint8_t rb[2] = { 0u, 0u };
            if (obsrvrRead(obsrvr, kAppsEe, static_cast<uint32_t>(st.pwmApid), kRegPwmValueLsb, rb, 2u, delayUs, nullptr) == 0) {
                *outReadback = unpackPwmValue(rb, st.maxRaw);
            }
        }
    }
    return 0;
}

} // namespace x1e_spmi_bl

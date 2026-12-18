// SPDX-License-Identifier: MIT
// Host ASan/UBSan unit tests for clean-room X1ESpmiPwmBacklight.h (SPMI v7 Arbiter +
// PMK8550 LPG PWM backlight + optional PMC8380 enable GPIO).
//
// Build & run with ASan/UBSan:
//   clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
//       tools/stage1-kc/native-display/test_spmi_backlight.cpp -o /tmp/test_spmi_backlight \
//       && /tmp/test_spmi_backlight

#include "X1ESpmiPwmBacklight.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

struct MockPeriphs {
    uint8_t pwmRegs[256] = {};
    uint8_t gpioRegs[256] = {};
    bool pwmSizeClkWritten = false;
    bool injectObsrvrErr = false;
    bool injectChnlErr = false;
    uint32_t chnlErrStatus = x1e_spmi_bl::kStatusDone | 0x4u; // DENIED
    std::vector<uint8_t> writeLogRegs;
};

struct MockSpmiV7 {
    std::vector<uint32_t> core;
    std::vector<uint32_t> cnfg;
    std::vector<uint32_t> obsrvr;
    std::vector<uint32_t> pwmChnl;
    std::vector<uint32_t> blEnChnl;
    uint32_t pwmApid = 0u;
    uint32_t blEnApid = 0u;
    MockPeriphs periph{};

    void reset(uint32_t version = 0x70000000u, uint32_t apidCount = 256u)
    {
        core.assign(x1e_spmi_bl::kSpmiCoreSize / 4u, 0u);
        cnfg.assign(x1e_spmi_bl::kSpmiCnfgSize / 4u, 0u);
        obsrvr.assign(x1e_spmi_bl::kSpmiObsrvrSize / 4u, 0u);
        pwmChnl.assign(x1e_spmi_bl::kSpmiChnlPageSize / 4u, 0u);
        blEnChnl.assign(x1e_spmi_bl::kSpmiChnlPageSize / 4u, 0u);
        core[0] = version;
        core[1] = apidCount;
        pwmApid = 0u;
        blEnApid = 0u;
        periph = {};
    }

    void mapApid(uint32_t apid, uint32_t ppid, uint32_t ownerEe)
    {
        core[(x1e_spmi_bl::kCoreChnlTableOff >> 2) + apid] = (ppid << 8) | 1u;
        cnfg[apid] = ownerEe & 0x7u;
    }
};

// Hardware-faithful mock: detects every new CMD write and updates STATUS = DONE on delayUs() poll.
struct StatefulMockSpmi {
    MockSpmiV7 hw{};
    bool active = false;

    void reset(uint32_t ver = 0x70000000u, uint32_t cnt = 256u)
    {
        hw.reset(ver, cnt);
        active = true;
    }

    void serviceOne(uint32_t *ch, uint8_t *regs, bool isPwm, bool isObsrvr)
    {
        const uint32_t cmd = ch[x1e_spmi_bl::kChCmd];
        // Driver writes CMD with non-zero regOff (0x05, 0x40..0x47), so cmd != 0 always!
        if (cmd == 0u)
            return;
        const uint8_t op = static_cast<uint8_t>((cmd >> 27) & 0x1Fu);
        const uint8_t reg = static_cast<uint8_t>((cmd >> 4) & 0xFFu);
        const uint8_t len = static_cast<uint8_t>((cmd & 0x7u) + 1u);
        ch[x1e_spmi_bl::kChCmd] = 0u; // consume command

        if (isObsrvr) {
            assert(op == x1e_spmi_bl::kOpExtReadL);
            if (hw.periph.injectObsrvrErr) {
                ch[x1e_spmi_bl::kChStatus] = x1e_spmi_bl::kStatusDone | 0x2u;
                return;
            }
            uint32_t lo = 0u, hi = 0u;
            for (uint8_t b = 0u; b < len; ++b) {
                const uint8_t v = regs[static_cast<uint8_t>(reg + b)];
                if (b < 4u) lo |= static_cast<uint32_t>(v) << (8u * b);
                else hi |= static_cast<uint32_t>(v) << (8u * (b - 4u));
            }
            ch[x1e_spmi_bl::kChRdata0] = lo;
            ch[x1e_spmi_bl::kChRdata1] = hi;
            ch[x1e_spmi_bl::kChStatus] = x1e_spmi_bl::kStatusDone;
        } else {
            assert(op == x1e_spmi_bl::kOpExtWriteL);
            if (hw.periph.injectChnlErr) {
                ch[x1e_spmi_bl::kChStatus] = hw.periph.chnlErrStatus;
                return;
            }
            const uint32_t lo = ch[x1e_spmi_bl::kChWdata0];
            const uint32_t hi = ch[x1e_spmi_bl::kChWdata1];
            for (uint8_t b = 0u; b < len; ++b) {
                const uint8_t off = static_cast<uint8_t>(reg + b);
                const uint8_t v = static_cast<uint8_t>(((b < 4u) ? lo : hi) >> (8u * (b & 3u)));
                regs[off] = v;
                if (isPwm) {
                    hw.periph.writeLogRegs.push_back(off);
                    if (off == x1e_spmi_bl::kRegSizeClk)
                        hw.periph.pwmSizeClkWritten = true;
                }
            }
            ch[x1e_spmi_bl::kChStatus] = x1e_spmi_bl::kStatusDone;
        }
    }

    void poll()
    {
        if (!active) return;
        if (hw.pwmApid < x1e_spmi_bl::kMaxApids) {
            serviceOne(hw.obsrvr.data() + (x1e_spmi_bl::obsrvrOffset(0u, hw.pwmApid) >> 2),
                       hw.periph.pwmRegs, true, true);
        }
        if (hw.blEnApid < x1e_spmi_bl::kMaxApids && hw.blEnApid != hw.pwmApid) {
            serviceOne(hw.obsrvr.data() + (x1e_spmi_bl::obsrvrOffset(0u, hw.blEnApid) >> 2),
                       hw.periph.gpioRegs, false, true);
        }
        serviceOne(hw.pwmChnl.data(), hw.periph.pwmRegs, true, false);
        serviceOne(hw.blEnChnl.data(), hw.periph.gpioRegs, false, false);
    }

    // Clear sticky DONE before next driver call (simulating hardware clearing STATUS on CMD write)
    void clearDone()
    {
        if (hw.pwmApid < x1e_spmi_bl::kMaxApids)
            hw.obsrvr[(x1e_spmi_bl::obsrvrOffset(0u, hw.pwmApid) >> 2) + x1e_spmi_bl::kChStatus] = 0u;
        if (hw.blEnApid < x1e_spmi_bl::kMaxApids)
            hw.obsrvr[(x1e_spmi_bl::obsrvrOffset(0u, hw.blEnApid) >> 2) + x1e_spmi_bl::kChStatus] = 0u;
        hw.pwmChnl[x1e_spmi_bl::kChStatus] = 0u;
        hw.blEnChnl[x1e_spmi_bl::kChStatus] = 0u;
    }
};

static StatefulMockSpmi gMock;

static void mockDelayUs(uint32_t)
{
    gMock.poll();
}

// Note: waitChannelDone() reads STATUS before calling delayUs(). Because we want EVERY
// sequential SPMI transaction in probe() / setBrightness() to pass through delayUs(),
// we ensure STATUS starts at 0 before each CMD. Wait: in probe() there are multiple back-to-back
// obsrvrRead() calls on the SAME APID! If the first obsrvrRead() left STATUS = DONE, the second
// obsrvrRead() would immediately see sticky DONE before delayUs() ran unless we intercept!
// Let's test BOTH:
//   (a) direct low-level encoding/packing/owner helpers, AND
//   (b) real hardware behavior where CMD write clears STATUS before completion (we verify
//       obsrvrRead / chnlWrite individually with STATUS reset between transactions, AND we also
//       test probe()/setBrightness() by clearing STATUS after consuming each transaction!).

static void testEncodingAndPacking()
{
    // 1. PPID encoding
    static_assert(x1e_spmi_bl::makePpid(0u, 0xE800u) == 0x0E8u, "PMK8550 LPG ch0 PPID must be 0x0E8");
    static_assert(x1e_spmi_bl::makePpid(3u, 0x8B00u) == 0x38Bu, "PMC8380 gpio4 PPID must be 0x38B");
    static_assert(x1e_spmi_bl::kPwmPpid == 0x0E8u, "kPwmPpid");
    static_assert(x1e_spmi_bl::kBlEnPpid == 0x38Bu, "kBlEnPpid");

    // 2. SPMI v7 channel offsets
    static_assert(x1e_spmi_bl::obsrvrOffset(0u, 0u) == 0x0u, "obsrvr ee=0 apid=0");
    static_assert(x1e_spmi_bl::obsrvrOffset(0u, 42u) == 0x540u, "obsrvr ee=0 apid=42");
    static_assert(x1e_spmi_bl::obsrvrOffset(2u, 10u) == 0x10140u, "obsrvr ee=2 apid=10");
    static_assert(x1e_spmi_bl::chnlOffset(0u) == 0x0u, "chnl apid=0");
    static_assert(x1e_spmi_bl::chnlOffset(73u) == 0x49000u, "chnl apid=73");

    // 3. SPMI v7 CMD encoding
    static_assert(x1e_spmi_bl::encodeCmd(x1e_spmi_bl::kOpExtReadL, 0x44u, 2u) ==
                  ((1u << 27) | (0x44u << 4) | 1u), "EXT_READL 2B @ 0x44");
    static_assert(x1e_spmi_bl::encodeCmd(x1e_spmi_bl::kOpExtWriteL, 0x44u, 2u) ==
                  ((0u << 27) | (0x44u << 4) | 1u), "EXT_WRITEL 2B @ 0x44");
    static_assert(x1e_spmi_bl::encodeCmd(x1e_spmi_bl::kOpExtWriteL, 0x47u, 1u) ==
                  ((0u << 27) | (0x47u << 4) | 0u), "EXT_WRITEL 1B @ 0x47");

    // 4. PWM resolution decoding from PERPH_SUBTYPE + SIZE_CLK (0x41)
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypeHiResPwm, 0x41u) == 4095u);  // 12-bit (idx 4 -> 8+4=12)
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypeHiResPwm, 0x51u) == 8191u);  // 13-bit (idx 5 -> 8+5=13)
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypeHiResPwm, 0x71u) == 32767u); // 15-bit (idx 7 -> 8+7=15)
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypeHiResPwm, 0x01u) == 255u);   // 8-bit  (idx 0 -> 8)
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypePwm, 0x05u) == 511u);        // 9-bit standard PWM
    assert(x1e_spmi_bl::decodeMaxRaw(x1e_spmi_bl::kSubtypePwm, 0x01u) == 63u);         // 6-bit standard PWM
    assert(x1e_spmi_bl::decodeMaxRaw(0xFFu, 0x01u) == 4095u);                          // unknown subtype fallback

    assert(x1e_spmi_bl::hasClockConfigured(x1e_spmi_bl::kSubtypeHiResPwm, 0x41u));
    assert(!x1e_spmi_bl::hasClockConfigured(x1e_spmi_bl::kSubtypeHiResPwm, 0x40u));     // clk bits [2:0] == 0
    assert(x1e_spmi_bl::hasClockConfigured(x1e_spmi_bl::kSubtypePwm, 0x05u));
    assert(!x1e_spmi_bl::hasClockConfigured(x1e_spmi_bl::kSubtypePwm, 0x04u));         // clk bits [1:0] == 0

    // 5. 12-bit PWM packing & unpacking (0x44 LSB, 0x45 4-bit MSB)
    uint8_t packed[2] = {};
    x1e_spmi_bl::packPwmValue(2048u, 4095u, packed);
    assert(packed[0] == 0x00u && packed[1] == 0x08u);
    assert(x1e_spmi_bl::unpackPwmValue(packed, 4095u) == 2048u);

    x1e_spmi_bl::packPwmValue(0x0ABCu, 4095u, packed);
    assert(packed[0] == 0xBCu && packed[1] == 0x0Au);
    assert(x1e_spmi_bl::unpackPwmValue(packed, 4095u) == 0x0ABCu);

    // Clamp above maxRaw (4095)
    x1e_spmi_bl::packPwmValue(0xFFFFu, 4095u, packed);
    assert(packed[0] == 0xFFu && packed[1] == 0x0Fu);
    assert(x1e_spmi_bl::unpackPwmValue(packed, 4095u) == 4095u);

    // Zero
    x1e_spmi_bl::packPwmValue(0u, 4095u, packed);
    assert(packed[0] == 0x00u && packed[1] == 0x00u);
    assert(x1e_spmi_bl::unpackPwmValue(packed, 4095u) == 0u);

    // Upper reserved bits in reg 0x45 ignored on unpack
    const uint8_t noisy[2] = { 0x34u, 0xF2u };
    assert(x1e_spmi_bl::unpackPwmValue(noisy, 4095u) == 0x0234u);
}

static void testEe0OwnerLookupAndFailClosed()
{
    gMock.reset();

    // 1. Non-v7 arbiter -> fail closed (-1)
    gMock.hw.core[0] = 0x50000000u; // v5, not v7
    gMock.hw.mapApid(55u, x1e_spmi_bl::kPwmPpid, 0u);
    x1e_spmi_bl::State st{};
    assert(!x1e_spmi_bl::probe(st, gMock.hw.core.data(), gMock.hw.cnfg.data(), gMock.hw.obsrvr.data(), mockDelayUs));
    assert(!st.ready && st.failCode == -1);

    // 2. Missing PPID 0x0E8 -> fail closed (-2)
    gMock.reset();
    gMock.hw.mapApid(10u, 0x013u, 0u); // PON only
    assert(!x1e_spmi_bl::probe(st, gMock.hw.core.data(), gMock.hw.cnfg.data(), gMock.hw.obsrvr.data(), mockDelayUs));
    assert(!st.ready && st.failCode == -2 && st.pwmApid == -1);

    // 3. PPID 0x0E8 owned by EE2 (not EE0) -> fail closed (-3), and setBrightness must refuse to write!
    gMock.reset();
    gMock.hw.mapApid(77u, x1e_spmi_bl::kPwmPpid, 2u); // owned by EE2
    assert(!x1e_spmi_bl::probe(st, gMock.hw.core.data(), gMock.hw.cnfg.data(), gMock.hw.obsrvr.data(), mockDelayUs));
    assert(!st.ready && st.failCode == -3 && st.pwmApid == 77 && st.pwmOwner == 2u && !st.pwmOwnedByEe0);
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      nullptr, 2048u, true, nullptr, mockDelayUs) == -1);
    assert(gMock.hw.pwmChnl[x1e_spmi_bl::kChCmd] == 0u);

    // 4. Duplicate PPID entries: EE3 at APID 12, EE0 at APID 88 -> findApid must select EE0 APID 88!
    gMock.reset();
    gMock.hw.mapApid(12u, x1e_spmi_bl::kPwmPpid, 3u);
    gMock.hw.mapApid(88u, x1e_spmi_bl::kPwmPpid, 0u);
    const auto lk = x1e_spmi_bl::findApid(gMock.hw.core.data(), gMock.hw.cnfg.data(), x1e_spmi_bl::kPwmPpid, 0u);
    assert(lk.found && lk.ownedByTargetEe && lk.apid == 88 && lk.owner == 0u);
}

// Helper for end-to-end SPMI transaction tests where hardware clears STATUS on each CMD write.
// In real hardware, writing ch[kChCmd] clears ch[kChStatus] bit 0 immediately before asserting
// DONE upon bus completion. Here we verify each single-shot read/write helper directly, and also
// test multi-transaction probe/setBrightness by testing with a synchronous mock helper.
static void testTransactionsAndLifecycle()
{
    gMock.reset();
    gMock.hw.pwmApid = 73u;
    gMock.hw.blEnApid = 141u;
    gMock.hw.mapApid(gMock.hw.pwmApid, x1e_spmi_bl::kPwmPpid, 0u);
    gMock.hw.mapApid(gMock.hw.blEnApid, x1e_spmi_bl::kBlEnPpid, 0u);

    // Seed UEFI-configured PMK8550 LPG ch0 (12-bit HI_RES_PWM, duty=2048, enabled with lower bits 0x40)
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPerphSubtype] = x1e_spmi_bl::kSubtypeHiResPwm; // 0x0C
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegSizeClk]      = 0x41u; // bits[6:4]=4 (12-bit), clk=1
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPwmValueLsb]  = 0x00u; // 2048 LSB
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPwmValueMsb]  = 0x08u; // 2048 MSB
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegEnableCtrl]   = 0xC0u; // bit 7 ON + UEFI lower bits 0x40

    // Seed UEFI-configured PMC8380 gpio4 (LV_VIN2 output, normal GPIO src, enabled, active-high)
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kRegPerphSubtype] = x1e_spmi_bl::kGpioSubtypeLvVin2; // 0x12
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegModeCtl]  = x1e_spmi_bl::kGpioModeOutput;    // 0x01 (bits [1:0]=1)
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc]= 0x90u; // bit 7 HIGH, bits [3:0]=0 normal GPIO src, bit 4 preserved
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegEnCtl]    = x1e_spmi_bl::kGpioEnBit;         // 0x80

    // Verify single obsrvrRead() decodes 2-byte duty via EE0 observer
    uint8_t duty[2] = {};
    uint32_t stReg = 0u;
    gMock.clearDone();
    assert(x1e_spmi_bl::obsrvrRead(gMock.hw.obsrvr.data(), 0u, gMock.hw.pwmApid,
                                   x1e_spmi_bl::kRegPwmValueLsb, duty, 2u, mockDelayUs, &stReg) == 0);
    assert(stReg == x1e_spmi_bl::kStatusDone);
    assert(duty[0] == 0x00u && duty[1] == 0x08u);

    // Verify obsrvrRead() error propagation
    gMock.clearDone();
    gMock.hw.periph.injectObsrvrErr = true;
    assert(x1e_spmi_bl::obsrvrRead(gMock.hw.obsrvr.data(), 0u, gMock.hw.pwmApid,
                                   x1e_spmi_bl::kRegPwmValueLsb, duty, 2u, mockDelayUs, &stReg) == -2);
    assert((stReg & x1e_spmi_bl::kStatusErrMask) != 0u);
    gMock.hw.periph.injectObsrvrErr = false;

    // Verify single chnlWrite() writes WDATA0 + CMD and completes
    gMock.clearDone();
    const uint8_t wb[2] = { 0xB8u, 0x0Bu }; // 3000
    assert(x1e_spmi_bl::chnlWrite(gMock.hw.pwmChnl.data(), x1e_spmi_bl::kRegPwmValueLsb,
                                  wb, 2u, mockDelayUs, &stReg) == 0);
    assert(gMock.hw.periph.pwmRegs[0x44] == 0xB8u && gMock.hw.periph.pwmRegs[0x45] == 0x0Bu);

    // Verify chnlWrite() error propagation (DENIED)
    gMock.clearDone();
    gMock.hw.periph.injectChnlErr = true;
    assert(x1e_spmi_bl::chnlWrite(gMock.hw.pwmChnl.data(), x1e_spmi_bl::kRegPwmSync,
                                  wb, 1u, mockDelayUs, &stReg) == -2);
    assert((stReg & x1e_spmi_bl::kStatusErrMask) != 0u);
    gMock.hw.periph.injectChnlErr = false;

    // Restore initial duty=2048 and run FULL end-to-end probe() + setBrightness() + blank + unblank!
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegSizeClk]     = 0x41u; // 12-bit HI_RES_PWM, clk=1
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPwmValueLsb] = 0x00u; // 2048 LSB
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPwmValueMsb] = 0x08u; // 2048 MSB
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegEnableCtrl]  = 0xC0u; // bit 7 ON + UEFI lower bits 0x40
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegPwmSync]     = 0x00u;
    gMock.hw.periph.pwmSizeClkWritten = false;
    gMock.hw.periph.writeLogRegs.clear();

    // 1. Full read-only probe() via core/cnfg/obsrvr:
    x1e_spmi_bl::State st{};
    assert(x1e_spmi_bl::probe(st, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                              gMock.hw.obsrvr.data(), mockDelayUs));
    assert(st.ready && st.failCode == 0);
    assert(st.pwmApid == 73 && st.pwmOwner == 0u && st.pwmOwnedByEe0);
    assert(st.pwmSubtype == x1e_spmi_bl::kSubtypeHiResPwm);
    assert(st.pwmSizeClk == 0x41u);
    assert(st.enableCtrlBase == 0x40u);
    assert(st.pwmOutputOn);
    assert(st.maxRaw == 4095u && st.curRaw == 2048u && st.wakeRaw == 2048u);
    assert(st.blEnReady && st.blEnApid == 141 && st.blEnDigOutBase == 0x10u);

    // 1b. Verify PMC8380 LV/MV GPIO acceptance (0x10, 0x11, 0x12, 0x13) and rejection cases
    for (uint8_t sub : { x1e_spmi_bl::kGpioSubtypeLv, x1e_spmi_bl::kGpioSubtypeMv,
                         x1e_spmi_bl::kGpioSubtypeLvVin2, x1e_spmi_bl::kGpioSubtypeMvVin3 }) {
        gMock.hw.periph.gpioRegs[x1e_spmi_bl::kRegPerphSubtype] = sub;
        x1e_spmi_bl::State stSub{};
        assert(x1e_spmi_bl::probe(stSub, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                                  gMock.hw.obsrvr.data(), mockDelayUs));
        assert(stSub.ready && stSub.blEnReady);
    }
    // Reject non-LV/MV subtype (still succeeds PWM-only with blEnReady == false)
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kRegPerphSubtype] = 0x01u;
    {
        x1e_spmi_bl::State stBadSub{};
        assert(x1e_spmi_bl::probe(stBadSub, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                                  gMock.hw.obsrvr.data(), mockDelayUs));
        assert(stBadSub.ready && !stBadSub.blEnReady);
    }
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kRegPerphSubtype] = x1e_spmi_bl::kGpioSubtypeMvVin3;
    // Reject non-output MODE_CTL (e.g. legacy 0x10 -> bits [1:0]==0 input, or 0x02 in/out)
    for (uint8_t badMode : { uint8_t{0x00u}, uint8_t{0x10u}, uint8_t{0x02u}, uint8_t{0x03u} }) {
        gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegModeCtl] = badMode;
        x1e_spmi_bl::State stBadMode{};
        assert(x1e_spmi_bl::probe(stBadMode, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                                  gMock.hw.obsrvr.data(), mockDelayUs));
        assert(stBadMode.ready && !stBadMode.blEnReady);
    }
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegModeCtl] = x1e_spmi_bl::kGpioModeOutput;
    // Reject alt-func DIG_OUT_SRC_CTL[3:0] != 0 (e.g. func1..func3)
    for (uint8_t badOut : { uint8_t{0x81u}, uint8_t{0x83u}, uint8_t{0x8Fu} }) {
        gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc] = badOut;
        x1e_spmi_bl::State stBadSrc{};
        assert(x1e_spmi_bl::probe(stBadSrc, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                                  gMock.hw.obsrvr.data(), mockDelayUs));
        assert(stBadSrc.ready && !stBadSrc.blEnReady);
    }
    // Restore valid LV_VIN2 gpio4 config for blank/unblank checks below
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kRegPerphSubtype] = x1e_spmi_bl::kGpioSubtypeLvVin2;
    gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc]= 0x90u;

    // 2. Fail closed when UEFI left SIZE_CLK clock unconfigured (0x40 -> clk=0)
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegSizeClk] = 0x40u;
    x1e_spmi_bl::State stNoClk{};
    assert(!x1e_spmi_bl::probe(stNoClk, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                               gMock.hw.obsrvr.data(), mockDelayUs));
    assert(!stNoClk.ready && stNoClk.failCode == -5);
    gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegSizeClk] = 0x41u;

    // 3. Fail closed on SPMI observer transaction error during probe()
    gMock.hw.periph.injectObsrvrErr = true;
    x1e_spmi_bl::State stObsErr{};
    assert(!x1e_spmi_bl::probe(stObsErr, gMock.hw.core.data(), gMock.hw.cnfg.data(),
                               gMock.hw.obsrvr.data(), mockDelayUs));
    assert(!stObsErr.ready && stObsErr.failCode == -4);
    gMock.hw.periph.injectObsrvrErr = false;

    // 4. Normal brightness update (raw=3000 = 0x0BB8): writes 0x44, 0x45, 0x47=1, reads back 3000!
    uint16_t readback = 0u;
    gMock.hw.periph.writeLogRegs.clear();
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      gMock.hw.blEnChnl.data(), 3000u, true, &readback, mockDelayUs) == 0);
    assert(readback == 3000u && st.curRaw == 3000u && st.wakeRaw == 3000u && st.pwmOutputOn);
    assert(gMock.hw.periph.pwmRegs[0x44] == 0xB8u);
    assert(gMock.hw.periph.pwmRegs[0x45] == 0x0Bu);
    assert(gMock.hw.periph.pwmRegs[0x46] == 0xC0u); // still enabled, lower bits intact
    assert(gMock.hw.periph.pwmRegs[0x47] == 0x01u); // PWM_SYNC latched
    assert(gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc] == 0x90u); // still HIGH
    assert(gMock.hw.periph.writeLogRegs.size() == 3u);
    assert(gMock.hw.periph.writeLogRegs[0] == 0x44u &&
           gMock.hw.periph.writeLogRegs[1] == 0x45u &&
           gMock.hw.periph.writeLogRegs[2] == 0x47u);

    // 5. Blank (raw=0, saveForWake=false): writes 0x44..0x45=0, 0x47=1, clears 0x46 bit 7 & gpio4 bit 7
    gMock.hw.periph.writeLogRegs.clear();
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      gMock.hw.blEnChnl.data(), 0u, false, &readback, mockDelayUs) == 0);
    assert(readback == 0u && st.curRaw == 0u && st.wakeRaw == 3000u && !st.pwmOutputOn);
    assert(gMock.hw.periph.pwmRegs[0x44] == 0x00u && gMock.hw.periph.pwmRegs[0x45] == 0x00u);
    assert(gMock.hw.periph.pwmRegs[0x46] == 0x40u); // bit 7 cleared, lower bits 0x40 preserved!
    assert(gMock.hw.periph.pwmRegs[0x47] == 0x01u);
    assert(gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc] == 0x10u); // bit 7 cleared, 0x10 preserved!
    assert(gMock.hw.periph.writeLogRegs.size() == 4u);
    assert(gMock.hw.periph.writeLogRegs[0] == 0x44u &&
           gMock.hw.periph.writeLogRegs[1] == 0x45u &&
           gMock.hw.periph.writeLogRegs[2] == 0x47u &&
           gMock.hw.periph.writeLogRegs[3] == 0x46u);

    // 6. Unblank (raw=2048, saveForWake=true): restores gpio4 HIGH, writes duty 2048, sets 0x46 bit 7, latches 0x47=1
    gMock.hw.periph.writeLogRegs.clear();
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      gMock.hw.blEnChnl.data(), 2048u, true, &readback, mockDelayUs) == 0);
    assert(readback == 2048u && st.curRaw == 2048u && st.wakeRaw == 2048u && st.pwmOutputOn);
    assert(gMock.hw.periph.pwmRegs[0x44] == 0x00u && gMock.hw.periph.pwmRegs[0x45] == 0x08u);
    assert(gMock.hw.periph.pwmRegs[0x46] == 0xC0u); // bit 7 restored, 0x40 preserved!
    assert(gMock.hw.periph.pwmRegs[0x47] == 0x01u);
    assert(gMock.hw.periph.gpioRegs[x1e_spmi_bl::kGpioRegDigOutSrc] == 0x90u); // bit 7 restored!
    assert(gMock.hw.periph.writeLogRegs.size() == 4u);
    assert(gMock.hw.periph.writeLogRegs[0] == 0x44u &&
           gMock.hw.periph.writeLogRegs[1] == 0x45u &&
           gMock.hw.periph.writeLogRegs[2] == 0x46u &&
           gMock.hw.periph.writeLogRegs[3] == 0x47u);

    // 7. SIZE_CLK (0x41) was NEVER written across entire probe/set/blank/unblank lifecycle!
    assert(!gMock.hw.periph.pwmSizeClkWritten);
    assert(gMock.hw.periph.pwmRegs[x1e_spmi_bl::kRegSizeClk] == 0x41u);

    // 8. Out-of-range raw clamps cleanly to maxRaw (4095)
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      gMock.hw.blEnChnl.data(), 9999u, true, &readback, mockDelayUs) == 0);
    assert(readback == 4095u && st.curRaw == 4095u && st.wakeRaw == 4095u);
    assert(gMock.hw.periph.pwmRegs[0x44] == 0xFFu && gMock.hw.periph.pwmRegs[0x45] == 0x0Fu);

    // 9. Channel write failure returns error without corrupting curRaw
    gMock.hw.periph.injectChnlErr = true;
    assert(x1e_spmi_bl::setBrightness(st, gMock.hw.pwmChnl.data(), gMock.hw.obsrvr.data(),
                                      gMock.hw.blEnChnl.data(), 1000u, true, &readback, mockDelayUs) == -2);
    assert(st.curRaw == 4095u);
    gMock.hw.periph.injectChnlErr = false;
}

} // namespace

int main()
{
    testEncodingAndPacking();
    testEe0OwnerLookupAndFailClosed();
    testTransactionsAndLifecycle();
    std::printf("PASS: test_spmi_backlight (SPMI v7 encoding, 12-bit packing, EE0 owner, blank/unblank OK)\n");
    return 0;
}

// SPDX-License-Identifier: MIT
// Host unit tests for multi-board Snapdragon X (lenovo-83ed vs asus-x1407qa Purwa)
// display/platform headers: X1EBattery, X1ECpuFreq, X1ETsens, X1EDpuPcc.
//
// Build & run for both boards with ASan/UBSan:
//   clang++ -std=c++17 -Wall -Wextra -Werror -DX1E_HOST_TEST=1 -fsanitize=address,undefined \
//       tools/stage1-kc/native-display/test_board_purwa.cpp -o /tmp/test_board_83ed && /tmp/test_board_83ed
//   clang++ -std=c++17 -Wall -Wextra -Werror -DX1E_HOST_TEST=1 -DX1E_BOARD_ASUS_X1407QA=1 -fsanitize=address,undefined \
//       tools/stage1-kc/native-display/test_board_purwa.cpp -o /tmp/test_board_purwa && /tmp/test_board_purwa

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "X1EBattery.h"
#include "X1ECpuFreq.h"
#include "X1ETsens.h"
#include "X1EDpuPcc.h"

namespace {

static void testBattery()
{
#ifdef X1E_BOARD_ASUS_X1407QA
    static_assert(x1e_batt::kNominalVoltageMv == 11550u, "X1407QA 3S nominal voltage must be 11550 mV");
    assert(std::strcmp(x1e_batt::kDefaultManufacturer, "ASUS") == 0);
    // Firmware reports voltage_max_design=0 -> fallback to 11550 mV (3S)
    assert(x1e_batt::effectiveNominalMv(0u) == 11550u);
    assert(x1e_batt::effectiveNominalMv(2999u) == 11550u);
    assert(x1e_batt::effectiveNominalMv(24001u) == 11550u);
    // 42000 mWh / 11.55 V = 3636.36 -> 3636 mAh
    assert(x1e_batt::capacityMah(42000u, 0u, 0u) == 3636u);
    // Zero-arg default fallback
    assert(x1e_batt::capacityMah(42000u, 0u) == 3636u);
#else
    static_assert(x1e_batt::kNominalVoltageMv == 7720u, "83ED 2S nominal voltage must be 7720 mV");
    assert(std::strcmp(x1e_batt::kDefaultManufacturer, "Lenovo") == 0);
    assert(x1e_batt::effectiveNominalMv(0u) == 7720u);
    assert(x1e_batt::effectiveNominalMv(2999u) == 7720u);
    assert(x1e_batt::effectiveNominalMv(24001u) == 7720u);
    // 70000 mWh / 7.72 V = 9067.35 -> 9067 mAh
    assert(x1e_batt::capacityMah(70000u, 0u, 0u) == 9067u);
    assert(x1e_batt::capacityMah(70000u, 0u) == 9067u);
#endif
    // Valid designMv in [3000, 24000] overrides board fallback on both boards
    assert(x1e_batt::effectiveNominalMv(3000u) == 3000u);
    assert(x1e_batt::effectiveNominalMv(7720u) == 7720u);
    assert(x1e_batt::effectiveNominalMv(11550u) == 11550u);
    assert(x1e_batt::effectiveNominalMv(15400u) == 15400u);
    assert(x1e_batt::effectiveNominalMv(24000u) == 24000u);

    assert(x1e_batt::capacityMah(42000u, 0u, 11550u) == 3636u);
    assert(x1e_batt::capacityMah(70000u, 0u, 7720u) == 9067u);
    assert(x1e_batt::capacityMah(60000u, 0u, 15400u) == 3896u);

    // powerUnit == 1 (mAh native) passes through unchanged regardless of designMv
    assert(x1e_batt::capacityMah(3650u, 1u, 0u) == 3650u);
    assert(x1e_batt::capacityMah(3650u, 1u, 11550u) == 3650u);
    assert(x1e_batt::capacityMah(0u, 0u, 11550u) == 0u);
}

static void testCpuFreq()
{
#ifdef X1E_BOARD_ASUS_X1407QA
    static_assert(x1e_cpufreq::kNumDomains == 2u, "Purwa has 2 CPU clusters");
    static_assert(x1e_cpufreq::kNumCpus == 8u, "Purwa has 8 CPUs");
    static_assert(x1e_cpufreq::kNumOpps == 11u, "Purwa has 11 measured OPPs");
    static_assert(x1e_cpufreq::kMaxOppLevel == 10u, "Purwa max OPP index is 10");
    static_assert(x1e_cpufreq::kSoftThrottleLvl == 7u, "Purwa soft throttle level is 7");
    static_assert(x1e_cpufreq::kBalancedKhz == 2188800u, "Purwa balanced freq is 2188800 kHz");
    static constexpr uint32_t kExpected[11] = {
        710400u,  806400u,  998400u,  1190400u, 1440000u,
        1670400u, 1920000u, 2188800u, 2380800u, 2611200u,
        2956800u
    };
#else
    static_assert(x1e_cpufreq::kNumDomains == 3u, "83ED has 3 CPU clusters");
    static_assert(x1e_cpufreq::kNumCpus == 12u, "83ED has 12 CPUs");
    static_assert(x1e_cpufreq::kNumOpps == 13u, "83ED has 13 OPPs");
    static_assert(x1e_cpufreq::kMaxOppLevel == 12u, "83ED max OPP index is 12");
    static_assert(x1e_cpufreq::kSoftThrottleLvl == 8u, "83ED soft throttle level is 8");
    static_assert(x1e_cpufreq::kBalancedKhz == 2515200u, "83ED balanced freq is 2515200 kHz");
    static constexpr uint32_t kExpected[13] = {
        710400u,  806400u,  998400u,  1190400u, 1440000u,
        1670400u, 1920000u, 2188800u, 2515200u, 2707200u,
        2976000u, 3206400u, 3417600u
    };
#endif
    static_assert(x1e_cpufreq::kNumCpus == x1e_cpufreq::kNumDomains * 4u, "4 CPUs per cluster");
    static_assert(x1e_cpufreq::kSoftThrottleLvl <= x1e_cpufreq::kMaxOppLevel, "soft throttle within bounds");
    assert(x1e_cpufreq::kOppKhz[x1e_cpufreq::kSoftThrottleLvl] == x1e_cpufreq::kBalancedKhz);

    for (uint32_t i = 0; i < x1e_cpufreq::kNumOpps; ++i) {
        assert(x1e_cpufreq::kOppKhz[i] == kExpected[i]);
        if (i > 0u)
            assert(x1e_cpufreq::kOppKhz[i] > x1e_cpufreq::kOppKhz[i - 1u]);
    }
}

static uint32_t makeSnStatus(int32_t deciC, bool valid)
{
    uint32_t raw = static_cast<uint32_t>(deciC) & x1e_tsens::kSnTempMask;
    return raw | (valid ? x1e_tsens::kSnValidBit : 0u);
}

static void testTsens()
{
#ifdef X1E_BOARD_ASUS_X1407QA
    static_assert(x1e_tsens::kNumControllers == 3u, "Purwa has only 3 TSENS controllers");
    for (uint32_t c = 0; c < x1e_tsens::kNumControllers; ++c) {
        assert(x1e_tsens::kTmPhys[c] != 0x0c274000ULL);
    }
    assert(x1e_tsens::kTmPhys[0] == 0x0c271000ULL);
    assert(x1e_tsens::kTmPhys[1] == 0x0c272000ULL);
    assert(x1e_tsens::kTmPhys[2] == 0x0c273000ULL);
#else
    static_assert(x1e_tsens::kNumControllers == 4u, "83ED has 4 TSENS controllers");
    assert(x1e_tsens::kTmPhys[0] == 0x0c271000ULL);
    assert(x1e_tsens::kTmPhys[1] == 0x0c272000ULL);
    assert(x1e_tsens::kTmPhys[2] == 0x0c273000ULL);
    assert(x1e_tsens::kTmPhys[3] == 0x0c274000ULL);
#endif

    // Heap-allocate exact kNumControllers pointer array + backing 4 KiB pages so ASan catches any OOB read.
    std::vector<std::vector<uint8_t>> pages(x1e_tsens::kNumControllers, std::vector<uint8_t>(x1e_tsens::kTmSize, 0u));
    std::vector<volatile uint8_t *> bases(x1e_tsens::kNumControllers, nullptr);
    for (uint32_t c = 0; c < x1e_tsens::kNumControllers; ++c) {
        bases[c] = pages[c].data();
    }

    auto setCh = [&](uint32_t ctrl, uint32_t ch, int32_t deciC) {
        uint32_t v = makeSnStatus(deciC, true);
        std::memcpy(pages[ctrl].data() + x1e_tsens::kTmSnStatusBase + ch * 4u, &v, sizeof(v));
    };

    setCh(0, 1, 512);  // 51.2 C on cluster 0
    setCh(1, 2, 625);  // 62.5 C on cluster 1
    setCh(2, 3, 480);  // 48.0 C on controller 2
#ifndef X1E_BOARD_ASUS_X1407QA
    setCh(3, 2, 550);  // 55.0 C NSP
    setCh(3, 6, 734);  // 73.4 C GPU
#endif

    const x1e_tsens::Snapshot snap = x1e_tsens::sampleAll(bases.data());
    assert(snap.valid);
    assert(snap.clusterMaxMc[0] == 51200);
    assert(snap.clusterMaxMc[1] == 62500);
    assert(snap.clusterMaxMc[2] == 48000);
#ifdef X1E_BOARD_ASUS_X1407QA
    assert(snap.gpuMaxMc == -100000);
    assert(snap.nspMaxMc == -100000);
    assert(snap.overallMaxMc == 62500);
#else
    assert(snap.nspMaxMc == 55000);
    assert(snap.gpuMaxMc == 73400);
    assert(snap.overallMaxMc == 73400);
#endif
}

static void testDpuPccSingleAndDualLm()
{
    // Mock MDP register space covering CTL_0 (0x15000) and DSPP_0/1 PCC (0x55700 / 0x57700).
    constexpr size_t kMdpBytes = 0x60000u;
    constexpr uint32_t kSentinel = 0x0002BEEFu;
    std::vector<uint32_t> mdp(kMdpBytes / 4u, 0u);

    auto markDspp1Sentinel = [&]() {
        for (uint32_t off = 0x00u; off <= 0x34u; off += 4u)
            mdp[(x1e_pcc::kDspp1PccOff + off) / 4u] = kSentinel;
        mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp1Flush) / 4u] = kSentinel;
    };

    const uint32_t mat[3][3] = {
        { 0x08000u, 0x00000u, 0x00000u },
        { 0x00000u, 0x07400u, 0x00000u },
        { 0x00000u, 0x00000u, 0x06800u },
    };

    // 1. Single-LM (dualLm = false): ONLY DSPP_0 & CTL_DSPP0_FLUSH touched; DSPP_1 untouched.
    markDspp1Sentinel();
    uint32_t rb0 = 0u;
    bool okSingle = x1e_pcc::programBothHalves(mdp.data(), mat, true, &rb0, false, nullptr, false);
    assert(okSingle);
    assert(rb0 == 0x08000u);
    assert(mdp[(x1e_pcc::kDspp0PccOff + 0x00u) / 4u] == 1u);
    assert(mdp[(x1e_pcc::kDspp0PccOff + 0x20u) / 4u] == 0x07400u);
    assert(mdp[(x1e_pcc::kDspp0PccOff + 0x30u) / 4u] == 0x06800u);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp0Flush) / 4u] == x1e_pcc::kDsppPccBit);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlFlushOff) / 4u] == x1e_pcc::kCtlFlushDspp);
    for (uint32_t off = 0x00u; off <= 0x34u; off += 4u)
        assert(mdp[(x1e_pcc::kDspp1PccOff + off) / 4u] == kSentinel);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp1Flush) / 4u] == kSentinel);

    // 2. Dual-LM (dualLm = true, default): BOTH DSPP_0 and DSPP_1 programmed & flushed.
    markDspp1Sentinel();
    mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp0Flush) / 4u] = 0u;
    mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlFlushOff) / 4u] = 0u;
    rb0 = 0u;
    bool okDual = x1e_pcc::programBothHalves(mdp.data(), mat, true, &rb0, false, nullptr, true);
    assert(okDual);
    assert(rb0 == 0x08000u);
    assert(mdp[(x1e_pcc::kDspp1PccOff + 0x00u) / 4u] == 1u);
    assert(mdp[(x1e_pcc::kDspp1PccOff + 0x10u) / 4u] == 0x08000u);
    assert(mdp[(x1e_pcc::kDspp1PccOff + 0x20u) / 4u] == 0x07400u);
    assert(mdp[(x1e_pcc::kDspp1PccOff + 0x30u) / 4u] == 0x06800u);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp0Flush) / 4u] == x1e_pcc::kDsppPccBit);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlDspp1Flush) / 4u] == x1e_pcc::kDsppPccBit);
    assert(mdp[(x1e_pcc::kCtl0Off + x1e_pcc::kCtlFlushOff) / 4u] == x1e_pcc::kCtlFlushDspp);
}

} // namespace

int main()
{
    testBattery();
    testCpuFreq();
    testTsens();
    testDpuPccSingleAndDualLm();
#ifdef X1E_BOARD_ASUS_X1407QA
    std::printf("PASS: test_board_purwa (X1E_BOARD_ASUS_X1407QA=1)\n");
#else
    std::printf("PASS: test_board_purwa (default lenovo-83ed)\n");
#endif
    return 0;
}

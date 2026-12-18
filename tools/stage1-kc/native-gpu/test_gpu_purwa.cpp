// SPDX-License-Identifier: MIT
// Host unit tests for multi-board Adreno GPU headers (lenovo-83ed X1-85 vs
// asus-x1407qa Purwa X1-45): QFPROM 9-bit speed-bin decoding, DCVS OPP bounds,
// TLB batch queue, and preemption timeout recovery invariants.
//
// Build & run for both boards with ASan/UBSan:
//   clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
//       tools/stage1-kc/native-gpu/test_gpu_purwa.cpp -o /tmp/test_gpu_83ed && /tmp/test_gpu_83ed
//   clang++ -std=c++17 -Wall -Wextra -Werror -DX1E_BOARD_ASUS_X1407QA=1 -fsanitize=address,undefined \
//       tools/stage1-kc/native-gpu/test_gpu_purwa.cpp -o /tmp/test_gpu_purwa && /tmp/test_gpu_purwa

#include "X1EAdrenoPreempt.h"
#include "X1EGpuDcvsPolicy.h"
#include "X1EGpuTlbBatch.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

#ifdef X1E_BOARD_ASUS_X1407QA
static uint32_t packSpeedBinWord(uint32_t bin, uint32_t loNoise = 0x5A3Du, uint32_t hiNoise = 0xA7u)
{
    return (loNoise & 0x7FFFu) | ((bin & 0x1FFu) << 15u) | ((hiNoise & 0xFFu) << 24u);
}
#endif

static void testSpeedBinDecode()
{
    uint32_t bin = 0u;
    uint32_t opp = 0u;

#ifdef X1E_BOARD_ASUS_X1407QA
    // Purwa 9-bit fuse: (wordAt0x118 >> 15) & 0x1FF
    // bin 0 -> OPP 11 (1400 MHz)
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(0u), &bin, &opp));
    assert(bin == 0u && opp == 11u);

    // bin 294 (0x126, bit 8 set) -> OPP 11 (1400 MHz); verifies 9-bit mask does not truncate to 38
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(294u), &bin, &opp));
    assert(bin == 294u && opp == 11u);

    // bin 263 (0x107, bit 8 set) -> OPP 10 (1250 MHz); verifies 9-bit mask does not truncate to 7
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(263u), &bin, &opp));
    assert(bin == 263u && opp == 10u);

    // bin 233 (0x0E9, measured on ASUS X1407QA X1-26-100) -> OPP 9 (1107 MHz)
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(233u), &bin, &opp));
    assert(bin == 233u && opp == 9u);

    // bin 141 (0x08D) -> OPP 4 (666 MHz)
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(141u), &bin, &opp));
    assert(bin == 141u && opp == 4u);

    // Unreadable / 0x1FF / unknown bins -> false with conservative fallback OPP 9 (kMaxSafeOpp)
    assert(!x1e_gpu::decodeX1eGpuSpeedBin(0xFFFFFFFFu, &bin, &opp));
    assert(bin == 0x1FFu && opp == 9u);

    assert(!x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(0x1FFu, 0u, 0u), &bin, &opp));
    assert(bin == 0x1FFu && opp == 9u);

    for (uint32_t badBin : {1u, 2u, 3u, 7u, 38u, 140u, 234u, 264u, 295u, 510u}) {
        assert(!x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(badBin), &bin, &opp));
        assert(bin == badBin && opp == 9u);
    }

    // Null output pointers are tolerated
    assert(x1e_gpu::decodeX1eGpuSpeedBin(packSpeedBinWord(233u), nullptr, nullptr));
    assert(!x1e_gpu::decodeX1eGpuSpeedBin(0xFFFFFFFFu, nullptr, nullptr));
#else
    // Lenovo 83ED 8-bit fuse: (wordAt0x118 >> 15) & 0xFF (bit 23 ignored)
    assert(x1e_gpu::decodeX1eGpuSpeedBin(0u << 15u, &bin, &opp));
    assert(bin == 0u && opp == 13u);

    assert(x1e_gpu::decodeX1eGpuSpeedBin((1u << 15u) | (1u << 23u) | 0x5Au, &bin, &opp));
    assert(bin == 1u && opp == 13u);

    assert(x1e_gpu::decodeX1eGpuSpeedBin((2u << 15u) | (1u << 23u), &bin, &opp));
    assert(bin == 2u && opp == 11u);

    assert(x1e_gpu::decodeX1eGpuSpeedBin(3u << 15u, &bin, &opp));
    assert(bin == 3u && opp == 9u);

    assert(!x1e_gpu::decodeX1eGpuSpeedBin(0xFFFFFFFFu, &bin, &opp));
    assert(bin == 0xFFu && opp == 11u);

    assert(!x1e_gpu::decodeX1eGpuSpeedBin(233u << 15u, &bin, &opp));
    assert(bin == 233u && opp == 11u);
#endif
}

static void testDcvsPolicyBounds()
{
#ifdef X1E_BOARD_ASUS_X1407QA
    static_assert(x1e_dcvs::kMinSafeOpp == 1u, "Purwa kMinSafeOpp must be 1");
    static_assert(x1e_dcvs::kMaxSafeOpp == 9u, "Purwa kMaxSafeOpp must be 9 (1107 MHz)");
    static_assert(x1e_dcvs::kMaxTableOpp == 11u, "Purwa kMaxTableOpp must be 11 (1400 MHz)");
    static_assert(x1e_dcvs::kNumOpps == 12u, "Purwa kNumOpps must be 12");

    // Heap-allocate exact 12-entry table so ASan catches any out-of-bounds access at indices 12..13.
    std::vector<uint32_t> mhz = {
        0u, 280u, 380u, 550u, 666u, 720u, 825u, 940u, 1014u, 1107u, 1250u, 1400u
    };
    assert(mhz.size() == x1e_dcvs::kNumOpps);
    assert(x1e_dcvs::tableMaxOpp(static_cast<uint32_t>(mhz.size())) == 11u);

    // 1. X1-26-100 stock ceiling (bin 233 -> maxOpp 9 = 1107 MHz)
    x1e_dcvs::X1EDcvsParams pStock{2u, 9u, 6u, 50u, 6u, 0u, 120000000ULL, 80000000ULL, 50000000ULL};
    x1e_dcvs::X1EDcvsState st{};
    st.curOpp = 6u;
    x1e_dcvs::X1EDcvsSample fullLoad{1000000000ULL, 10000000ULL, 10000000ULL, 0ULL, true};
    auto dStock = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pStock, st, fullLoad);
    assert(dStock.wantOpp == 9u);

    // 2. Top bin / OC ceiling (bin 294 -> maxOpp 11 = 1400 MHz), plus over-limit clamp (maxOpp=13 -> 11)
    x1e_dcvs::X1EDcvsParams pTop = pStock;
    pTop.maxOpp = 13u; // deliberately exceed Purwa table top; must clamp cleanly to 11
    st = {};
    st.curOpp = 9u;
    auto dTop = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pTop, st, fullLoad);
    assert(dTop.wantOpp == 11u);

    // 3. Bin 141 ceiling (maxOpp 4 = 666 MHz): clamps wakeOpp/swapFloorOpp cleanly to 4
    x1e_dcvs::X1EDcvsParams pBin141 = pStock;
    pBin141.maxOpp = 4u;
    st = {};
    st.curOpp = 2u;
    x1e_dcvs::X1EDcvsSample swapLight{2000000000ULL, 10000000ULL, 1000000ULL, 1ULL, false};
    auto d141 = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pBin141, st, swapLight);
    assert(d141.wantOpp == 4u && d141.swapFloorActive);

    // 4. Passive swap floor holds OPP 6 (825 MHz) under light load
    st = {};
    st.curOpp = 2u;
    auto dSwap = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pStock, st, swapLight);
    assert(dSwap.wantOpp == 6u && dSwap.swapFloorActive);

    // 5. Idle floor drops to minOpp=2 (380 MHz) after quiet window
    st = {};
    st.curOpp = 6u;
    st.idleSinceNs = 1000000000ULL;
    x1e_dcvs::X1EDcvsSample idleSample{1200000000ULL, 10000000ULL, 0ULL, 0ULL, false};
    auto dIdle = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pStock, st, idleSample);
    assert(dIdle.wantOpp == 2u && st.idle);

    // 6. Wake boost jumps to wakeOpp=6 (825 MHz) when activity resumes from idle
    x1e_dcvs::X1EDcvsSample wakeSample{1210000000ULL, 10000000ULL, 500000ULL, 0ULL, true};
    auto dWake = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pStock, st, wakeSample);
    assert(dWake.wantOpp == 6u && dWake.wakeBoosted);

    // 7. Lock at OPP 8 (1014 MHz) honored
    x1e_dcvs::X1EDcvsParams pLock = pStock;
    pLock.oppLock = 8u;
    auto dLock = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), pLock, st, idleSample);
    assert(dLock.wantOpp == 8u && dLock.locked);
#else
    static_assert(x1e_dcvs::kMinSafeOpp == 1u, "83ED kMinSafeOpp must be 1");
    static_assert(x1e_dcvs::kMaxSafeOpp == 11u, "83ED kMaxSafeOpp must be 11 (1250 MHz)");
    static_assert(x1e_dcvs::kMaxTableOpp == 13u, "83ED kMaxTableOpp must be 13 (1500 MHz)");
    static_assert(x1e_dcvs::kNumOpps == 14u, "83ED kNumOpps must be 14");

    std::vector<uint32_t> mhz = {
        0u, 300u, 390u, 550u, 687u, 744u, 800u, 925u, 1000u, 1100u, 1175u, 1250u, 1375u, 1500u
    };
    assert(mhz.size() == x1e_dcvs::kNumOpps);
    assert(x1e_dcvs::tableMaxOpp(static_cast<uint32_t>(mhz.size())) == 13u);

    x1e_dcvs::X1EDcvsParams p11{2u, 11u, 6u, 50u, 9u, 0u, 120000000ULL, 80000000ULL, 50000000ULL};
    x1e_dcvs::X1EDcvsState st{};
    st.curOpp = 6u;
    x1e_dcvs::X1EDcvsSample fullLoad{1000000000ULL, 10000000ULL, 10000000ULL, 0ULL, true};
    auto d11 = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), p11, st, fullLoad);
    assert(d11.wantOpp == 11u);

    x1e_dcvs::X1EDcvsParams p20 = p11;
    p20.maxOpp = 20u;
    auto d13 = x1e_dcvs::x1eDcvsStep(mhz.data(), static_cast<uint32_t>(mhz.size()), p20, st, fullLoad);
    assert(d13.wantOpp == 13u);
#endif
}

static void testPreemptTimeoutRecoveryInvariant()
{
    // Issue #15 Fix A invariant: if preemption times out while loadedRing==1 (switching back
    // to Ring 0), recoverHungGpuLocked() resets scheduler to Ring 0 while preserving dead=true.
    x1e_gpu::PreemptScheduler sched{};
    sched.reset(0u, false);

    // Switch Ring 0 -> Ring 1 succeeds
    uint32_t target = 0u;
    assert(sched.chooseTargetRing(false, true, 1000ULL, &target));
    assert(target == 1u);
    sched.beginSwitch(target, 1000ULL);
    assert(sched.checkInFlight(1100ULL, true, false) == x1e_gpu::PreemptAction::Completed);
    assert(sched.loadedRing == 1u && !sched.armed && !sched.dead);

    // Switch Ring 1 -> Ring 0 times out after 1s
    assert(sched.chooseTargetRing(true, false, 3000ULL, &target));
    assert(target == 0u);
    sched.beginSwitch(target, 3000ULL);
    const auto act = sched.checkInFlight(3000ULL + x1e_gpu::kPreemptSwitchTimeoutUs, false, false);
    assert(act == x1e_gpu::PreemptAction::TimeoutDead);
    assert(sched.dead && !sched.armed && sched.loadedRing == 1u);

    // Recovery resets loadedRing back to 0 while keeping preemption dead
    sched.reset(0u, true);
    assert(sched.loadedRing == 0u && !sched.armed && sched.dead);
    assert(!sched.chooseTargetRing(false, true, 9000000ULL, &target));
}

static void testCb0FsrFaultMask()
{
    static_assert(x1e_gpu::kSmmuCbFsrFaultMask == 0xC00001FEu, "ARM SMMUv2 CBn_FSR fault mask");
    // Benign values (zero, AArch64 Stage-1 FORMAT[10:9]=0b10 -> 0x400, reserved bit 0) are NOT faults
    assert(!x1e_gpu::isSmmuCbFault(0x00000000u));
    assert(!x1e_gpu::isSmmuCbFault(0x00000400u));
    assert(!x1e_gpu::isSmmuCbFault(0x00000600u));
    assert(!x1e_gpu::isSmmuCbFault(0x00000001u));
    assert(!x1e_gpu::isSmmuCbFault(0x3FFFFE01u));

    // Real SMMU fault bits (with or without FORMAT=0x400) MUST be detected
    assert(x1e_gpu::isSmmuCbFault(0x00000402u)); // TLBMCF/TLBLKF
    assert(x1e_gpu::isSmmuCbFault(0x00000404u)); // TF (Translation fault)
    assert(x1e_gpu::isSmmuCbFault(0x00000410u)); // AFF (Access flag fault)
    assert(x1e_gpu::isSmmuCbFault(0x00000420u)); // PF (Permission fault)
    assert(x1e_gpu::isSmmuCbFault(0x00000440u)); // EF (External fault)
    assert(x1e_gpu::isSmmuCbFault(0x00000500u)); // UUT
    assert(x1e_gpu::isSmmuCbFault(0x40000400u)); // SS (Stalled)
    assert(x1e_gpu::isSmmuCbFault(0x80000400u)); // MULTI
}

static void testPreemptBoundedReprime()
{
    static_assert(x1e_gpu::kPreemptMaxReprimes == 2u, "Bounded preemption re-prime cap");
    x1e_gpu::PreemptScheduler sched{};
    sched.reset(0u, false);
    assert(sched.canReprime() && sched.reprimeCount == 0u);

    // Timeout #1 -> re-prime allowed (1/2)
    sched.beginSwitch(1u, 1000ULL);
    assert(sched.checkInFlight(1000ULL + x1e_gpu::kPreemptSwitchTimeoutUs, false, false) ==
           x1e_gpu::PreemptAction::TimeoutDead);
    assert(sched.dead && sched.canReprime());
    assert(sched.tryReprime(0u));
    assert(!sched.dead && !sched.armed && sched.loadedRing == 0u && sched.reprimeCount == 1u);

    // Timeout #2 -> re-prime allowed (2/2)
    sched.beginSwitch(1u, 2000000ULL);
    assert(sched.checkInFlight(2000000ULL + x1e_gpu::kPreemptSwitchTimeoutUs, false, false) ==
           x1e_gpu::PreemptAction::TimeoutDead);
    assert(sched.dead && sched.canReprime());
    assert(sched.tryReprime(0u));
    assert(!sched.dead && !sched.armed && sched.loadedRing == 0u && sched.reprimeCount == 2u);

    // Timeout #3 -> cap exhausted, stays permanently dead
    sched.beginSwitch(1u, 4000000ULL);
    assert(sched.checkInFlight(4000000ULL + x1e_gpu::kPreemptSwitchTimeoutUs, false, false) ==
           x1e_gpu::PreemptAction::TimeoutDead);
    assert(sched.dead && !sched.canReprime());
    assert(!sched.tryReprime(0u));
    assert(sched.dead && !sched.armed && sched.loadedRing == 0u && sched.reprimeCount == 2u);
}

static void testTlbBatchSanity()
{
    struct StubMd { int tag; };
    StubMd m{42};
    x1e_gpu::TlbBatchQueue<StubMd> q{};
    assert(q.push(0x40000000ULL, 8192ULL, &m, false));
    assert(q.overlaps(0x40001000ULL, 4096ULL));
    assert(!q.overlaps(0x40002000ULL, 4096ULL));
    x1e_gpu::TlbBatchQueue<StubMd>::Entry out[4];
    uint64_t pages = 0ULL;
    assert(q.drain(out, 4u, &pages) == 1u && pages == 2ULL && out[0].md == &m);
}

} // namespace

int main()
{
    testSpeedBinDecode();
    testDcvsPolicyBounds();
    testPreemptTimeoutRecoveryInvariant();
    testCb0FsrFaultMask();
    testPreemptBoundedReprime();
    testTlbBatchSanity();
#ifdef X1E_BOARD_ASUS_X1407QA
    std::printf("PASS: test_gpu_purwa (X1E_BOARD_ASUS_X1407QA=1)\n");
#else
    std::printf("PASS: test_gpu_purwa (default lenovo-83ed)\n");
#endif
    return 0;
}

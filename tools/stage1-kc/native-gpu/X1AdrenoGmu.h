// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1AdrenoGmu: Stage 4.3a GMU SMMU bring-up, gen70500 GMU cold start,
// HFI startup tables (from aop-cmd-db), and OOB GPU_SET -> GX power-on.

#ifndef X1_ADRENO_GMU_H
#define X1_ADRENO_GMU_H

#include <stdint.h>

// Runs Stage 4.3a after Stage 4.2 has powered GPU_CX_GDSC and started
// GPU SMMU + GMU clocks (PLL1=440MHz, HUB=200MHz, GMU=220MHz).
// Returns true if GMU HFI started and GX powered on cleanly.
bool x1AdrenoGmuBringup(volatile uint32_t *gpuccVa);

// G2: Start DCVS governor thread (controlled by boot-arg x1-gpu-dcvs=1, default 0).
void x1GmuStartDcvs();

// G2: Lock-free activity hints from CP submit / display swap.
void x1GmuNotifyActivity();
void x1GmuNotifySwap();
void x1GmuNotifyCompute();

struct X1GpuDcvsStats {
    bool     enabled;
    uint32_t curOpp;
    uint32_t curMHz;
    uint32_t curBwIdx;
    uint32_t minOpp;
    uint32_t maxOpp;
    uint32_t busyPct;
    uint64_t changes;
    uint64_t failedVotes;
    uint64_t wakeBoosts;
};
void x1GmuGetDcvsStats(X1GpuDcvsStats *out);
bool x1GmuReadBusyNs(uint64_t *total);
uint32_t x1GmuGetCurMHz();

// G2-a: GMU Slumber power collapse / fast resume primitives (caller holds gCp.lock)
bool     x1GmuPowerDownToSlumber();
bool     x1GmuPowerUpFromSlumber(uint32_t wakeOpp, bool *outColdFallback = nullptr);
bool     x1GmuIsGxPowered();
void     x1GmuPreSystemSleep();
void     x1GmuPostSystemWake();

struct X1GpuFuseInfo {
    bool     fuseReadOk;
    uint32_t rawWord;
    uint32_t speedBin;
    uint32_t fuseMaxOpp;
    uint32_t cmdDbMaxOpp;
    uint32_t ocMaxOpp;
    uint32_t effMaxOpp;
    uint32_t maxGfxLevel;
    uint32_t oppVotes[3]; // OPP 11 (1250), 12 (1375), 13 (1500)
};

uint32_t x1GmuGetMaxAllowedOpp();
uint32_t x1GmuGetCmdDbMaxOpp();
void     x1GmuGetFuseInfo(X1GpuFuseInfo *out);

// P-2 & G-2: Runtime DCVS & Slumber tuning knobs (bound to debug.x1_gpu_* sysctls)
extern volatile int32_t gX1GpuOppLock;
extern volatile int32_t gX1GpuDcvsTarget;
extern volatile int32_t gX1GpuDcvsSwapOpp;
extern volatile int32_t gX1GpuAnimOpp;
extern volatile int32_t gX1GpuComputeBoost;
extern volatile int32_t gX1DdrBwFloor;
extern volatile int32_t gX1GpuSlumberMode;
extern volatile int32_t gX1GpuSlumberMs;
extern volatile int32_t gX1GpuOcMaxOpp;
extern "C" volatile int32_t x1_gpu_thermal_max_opp;

#endif // X1_ADRENO_GMU_H

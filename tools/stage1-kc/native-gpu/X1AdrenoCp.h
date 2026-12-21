// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1AdrenoCp.h: Stage 4.3b / 4.4A / 4.52 GPU SMMU CB0 (TTBR1 kernel + TTBR0 client),
// A740/X1-85 hw_init, SQE, dual-ring preemption, and SCM PAS 13 ZAP shader load.

#ifndef X1_ADRENO_CP_H
#define X1_ADRENO_CP_H

#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOReturn.h>
#include <stddef.h>
#include <stdint.h>

// Runs Stage 4.3b after Stage 4.3a has powered GX and verified RBBM_STATUS.
bool x1AdrenoCpBringup(volatile uint32_t *smmuVa,
                        volatile uint32_t *gpuVa,
                        volatile uint32_t *gmuCoreVa);

// Client VM & Ring submission APIs used by X1AdrenoService (Stage 4.4A / 4.52).
bool     x1GpuIsReady();
IOReturn x1GpuMapClientPages(uint64_t iova, IOMemoryDescriptor *md, uint64_t bytes,
                              bool writeback, uint32_t shareability, bool readOnly = false);
IOReturn x1GpuRemapClientPagesNonCoherent(uint64_t iova, IOMemoryDescriptor *md, uint64_t bytes);
void     x1GpuUnmapClientPages(uint64_t iova, uint64_t bytes);
void     x1GpuUnmapClientPagesDeferred(uint64_t iova, uint64_t bytes,
                                        IOMemoryDescriptor *md, bool readOnly);
void     x1GpuFlushPendingTlb();
namespace x1_raw { struct Batch; }
bool x1GpuTracksRingDeps();
void x1GpuCountIncompleteManifest();
struct X1R1Pace {
    uint32_t oldest, epoch, limit, ms;
};
struct X1R1Stats {
    uint64_t depth, peak, samples, depthSum, waits, us, peakUs, pending, changed;
};
uint32_t x1GpuGetR1PaceMs();
void x1GpuSetR1PaceMs(uint32_t ms);
uint32_t x1GpuGetR1DepthLimit();
void x1GpuSetR1DepthLimit(uint32_t limit);
void x1GpuGetR1Stats(X1R1Stats *out);
void x1GpuPaceR1(const X1R1Pace &pace);

struct X1RawDiag {
    uint64_t ledgerFull;
    uint64_t compareLimit;
    uint64_t compareFallback;
    uint64_t compareFallbackTimeout;
    uint64_t waitTimeout;
    uint64_t waitOther;
    uint64_t stateChanged;
    uint64_t chase;
    uint64_t chaseBudget;
    uint64_t spinLimit;
    uint64_t timeoutChased;
    uint64_t timeoutProgress;
    uint64_t timeoutLoaded;
    uint64_t timeoutArmed;
    uint64_t kicks;
    uint64_t slices;
    uint64_t extensions;
    uint64_t extendedSuccess;
    uint64_t waitPeakUs;
};
struct X1RawStats {
    uint64_t batches, fromR0, fromR1, us, errors, incomplete;
    X1RawDiag diag;
};
void x1GpuGetRawStats(X1RawStats *out);
IOReturn x1GpuSubmitIbs(const uint64_t *iovas, const uint32_t *dwords,
                         uint32_t count, uint64_t *outFence,
                         uint64_t queueId = 0ULL, int32_t effPriority = -1,
                         uint32_t *outRing = nullptr, const uint64_t *writePages = nullptr,
                         uint32_t writeCount = 0, bool writesComplete = false,
                         const x1_raw::Batch *batch = nullptr,
                         X1R1Pace *pace = nullptr);
IOReturn x1GpuWaitFence(uint64_t fence, uint64_t timeoutNs);
uint64_t x1GpuLastSubmittedFence();
uint64_t x1GpuReadTimestamp();
uint64_t x1GpuFaultCount();
uint64_t x1GpuSuspendCount();
bool     x1GpuRingBusy();
IOMemoryDescriptor *x1GpuGetStatusPageMd();

struct X1GpuIrqStats {
    bool     enabled;
    bool     attached;
    bool     stormMasked;
    uint32_t seenMask;
    uint64_t irqTotal;
    uint64_t irqFence;
    uint64_t waitSleeps;
    uint64_t waitWakes;
    uint64_t waitTimeouts;
};
void     x1GpuGetIrqStats(X1GpuIrqStats *out);

struct X1GpuRecoveryStats {
    bool     enabled;
    bool     statusPageReady;
    bool     poisoned;
    uint32_t recoveryEpoch;
    uint64_t resets;
    uint64_t failures;
};
void     x1GpuGetRecoveryStats(X1GpuRecoveryStats *out);

struct X1GpuPreemptStats {
    uint32_t bootMode;
    uint32_t mode;
    bool     allocated;
    bool     active;
    bool     dead;
    uint32_t loadedRing;
    bool     armed;
    uint32_t agingUs;
    uint32_t lastSwitchUs;
    uint32_t apertureAvail;
    uint32_t apertureRet;
    uint64_t ringSubmits[2];
    uint64_t triggers;
    uint64_t completions;
    uint64_t nudges;
    uint64_t timeouts;
    uint64_t irqCpSw;
};
void     x1GpuGetPreemptStats(X1GpuPreemptStats *out);
void     x1GpuSetPreemptMode(uint32_t mode);
uint32_t x1GpuGetPreemptMode();
void     x1GpuSetPreemptAgingUs(uint32_t us);
uint32_t x1GpuGetPreemptAgingUs();
void     x1GpuSetScanoutUbwcEnabled(bool enabled);
bool     x1GpuGetScanoutUbwcEnabled();
void     x1GpuGetPtStats(uint32_t *outUsed, uint32_t *outMax, uint64_t *outL2Blocks);
bool     x1GpuGet2mPages();
void     x1GpuSet2mPages(bool enable);
struct X1GpuTlbStats {
    bool     tlbVaEnabled;
    bool     tlbBatchEnabled;
    uint64_t tlbAllCount;
    uint64_t tlbVaCalls;
    uint64_t tlbVaPages;
    uint64_t tlbSyncPolls;
    uint64_t tlbSyncMaxPolls;
    uint64_t batchFlushes;
    uint64_t batchDrained;
    uint64_t batchOverlapFlushes;
    uint32_t pendingCount;
    uint64_t pendingBytes;
};
void     x1GpuGetTlbStats(X1GpuTlbStats *out);
bool     x1GpuGetTlbVa();
void     x1GpuSetTlbVa(bool enable);
bool     x1GpuGetTlbBatch();
void     x1GpuSetTlbBatch(bool enable);
bool     x1GpuGetLlcc();
void     x1GpuSetLlcc(bool enable);
void     x1GpuReadScacheRegs(uint32_t *outCntl0, uint32_t *outCntl1);
int      x1GpuProbeLlcc(char *buf, size_t len);

// G-2a / G-2b: GMU Slumber runtime power collapse & system sleep hooks
struct X1GpuSlumberStats {
    bool     enabled;
    bool     slumbering;
    bool     gxPowered;
    uint64_t entries;
    uint64_t wakes;
    uint64_t warmWakes;
    uint64_t coldFallbackWakes;
    uint64_t failures;
    uint64_t lastSleepMs;
    uint64_t totalSleepMs;
    uint64_t lastWakeUs;
    uint64_t maxWakeUs;
};
void     x1GpuGetSlumberStats(X1GpuSlumberStats *out);
bool     x1GpuIsSlumbering();
bool     x1GpuTryEnterSlumber(bool forceWaitIdle);
bool     x1GpuWakeFromSlumber();
void     x1GpuPrepareForSystemSleep();
void     x1GpuResumeFromSystemSleep();

#endif // X1_ADRENO_CP_H

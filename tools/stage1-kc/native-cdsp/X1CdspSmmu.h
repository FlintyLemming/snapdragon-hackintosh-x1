/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1CdspSmmu.h: Clean-room APPS SMMU (0x15000000) Stage-1 Context Bank
 * manager for Qualcomm X1E80100 CDSP FastRPC compute-cb@1..8, 10..13.
 */
#pragma once

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/libkern.h>
#include <stdint.h>
#include <string.h>

#include "../native-display/X1AppsSmmuAlloc.h"
#include "../native-display/X1PlatformShared.h"

extern "C" {
#include "X1CdspCore.h"
}

namespace x1_cdsp_smmu {

static constexpr uint64_t kAppsSmmuPhys  = 0x15000000ULL;
static constexpr uint64_t kAppsSmmuBytes = 0x00100000ULL;
static constexpr uint32_t kIovaBase32    = 0x10000000u; // [256 MiB .. 3.5 GiB) per CB
static constexpr uint32_t kIovaSize32    = 0xC0000000u; // 3.0 GiB

struct ComputeCbSpec {
    uint32_t cbReg; // DT compute-cb@<reg>
    uint16_t sid;   // DT iommus = <0x3e sid 0x20>
    uint16_t mask;  // 0x20
};

static constexpr ComputeCbSpec kComputeCbs[12] = {
    {  1u, 0x0C01u, 0x0020u },
    {  2u, 0x0C02u, 0x0020u },
    {  3u, 0x0C03u, 0x0020u },
    {  4u, 0x0C04u, 0x0020u },
    {  5u, 0x0C05u, 0x0020u },
    {  6u, 0x0C06u, 0x0020u },
    {  7u, 0x0C07u, 0x0020u },
    {  8u, 0x0C08u, 0x0020u },
    { 10u, 0x0C0Cu, 0x0020u },
    { 11u, 0x0C0Du, 0x0020u },
    { 12u, 0x0C0Eu, 0x0020u },
    { 13u, 0x0C0Fu, 0x0020u },
};

static constexpr uint32_t kMaxPtPages = 1024u;

static inline void cleanDcache(const void *start, size_t len)
{
    if (!start || !len) return;
    const uintptr_t line = 64u;
    uintptr_t a = reinterpret_cast<uintptr_t>(start) & ~(line - 1u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + len;
    for (; a < end; a += line) {
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline uint32_t mmioRd32(volatile uint32_t *base, uint32_t off)
{
    return base[off / 4u];
}

static inline void mmioWr32(volatile uint32_t *base, uint32_t off, uint32_t val)
{
    base[off / 4u] = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

struct GlobalSmmuState {
    IOLock *lock = nullptr;
    uint32_t cbUsedMask = 0u; // bit i = kComputeCbs[i] in use
};

static GlobalSmmuState gSmmuGlobal{};

static inline void initGlobal()
{
    if (!gSmmuGlobal.lock)
        gSmmuGlobal.lock = IOLockAlloc();
}

class CdspSmmuContext {
public:
    bool active = false;
    uint32_t specIdx = 0xFFFFFFFFu;
    uint32_t cbReg = 0u;
    uint16_t sid = 0u;
    uint16_t sidMask = 0x20u;
    uint32_t bank = x1_smmu::kInvalidIdx;
    uint32_t smrSlot = x1_smmu::kInvalidIdx;
    uint32_t oldSmr = 0u;
    uint32_t oldS2cr = 0u;
    uint32_t cbOff = 0u;

    struct MmioOps {
        volatile uint32_t *base;
        uint32_t rd32(uint32_t off) const { return mmioRd32(base, off); }
        void wr32(uint32_t off, uint32_t val) const { mmioWr32(base, off, val); }
        void udelay(uint32_t us) const { IODelay(us); }
    };

    IOMemoryMap *smmuMap = nullptr;
    volatile uint32_t *smmu = nullptr;

    X1CdspIovaAlloc iovaAlloc{};
    X1CdspPt pt{};
    IOBufferMemoryDescriptor *ptPages[kMaxPtPages]{};
    uint32_t ptPageCount = 0u;

    static int ptAllocPageCb(void *ctx, uint64_t **outVa, uint64_t *outPa)
    {
        return static_cast<CdspSmmuContext *>(ctx)->allocPtPage(outVa, outPa);
    }

    static void ptCleanCacheCb(void *, const void *va, size_t len)
    {
        cleanDcache(va, len);
    }

    int allocPtPage(uint64_t **outVa, uint64_t *outPa)
    {
        if (ptPageCount >= kMaxPtPages) return -12;
        IOBufferMemoryDescriptor *d = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task,
            static_cast<IOOptionBits>(kIODirectionInOut) | kIOMemoryPhysicallyContiguous,
            4096u, 0x0000000FFFFFF000ULL);
        if (!d) return -12;
        if (d->prepare(kIODirectionInOut) != kIOReturnSuccess) {
            d->release();
            return -12;
        }
        uint64_t *va = reinterpret_cast<uint64_t *>(d->getBytesNoCopy());
        uint64_t pa = static_cast<uint64_t>(d->getPhysicalAddress());
        if (!va || !pa) {
            d->complete(kIODirectionInOut);
            d->release();
            return -12;
        }
        bzero(va, 4096u);
        cleanDcache(va, 4096u);
        ptPages[ptPageCount++] = d;
        *outVa = va;
        *outPa = pa;
        return 0;
    }

    bool setup(int preferredSpecIdx = -1)
    {
        initGlobal();
        if (active) return true;
        if (!gSmmuGlobal.lock) return false;

        IOLockLock(gSmmuGlobal.lock);
        uint32_t chosen = 0xFFFFFFFFu;
        if (preferredSpecIdx >= 0 && preferredSpecIdx < 12) {
            if (!(gSmmuGlobal.cbUsedMask & (1u << preferredSpecIdx)))
                chosen = static_cast<uint32_t>(preferredSpecIdx);
        }
        if (chosen == 0xFFFFFFFFu) {
            for (uint32_t i = 0; i < 12u; ++i) {
                if (!(gSmmuGlobal.cbUsedMask & (1u << i))) {
                    chosen = i;
                    break;
                }
            }
        }
        if (chosen == 0xFFFFFFFFu) {
            IOLockUnlock(gSmmuGlobal.lock);
            return false;
        }
        gSmmuGlobal.cbUsedMask |= (1u << chosen);
        IOLockUnlock(gSmmuGlobal.lock);

        specIdx = chosen;
        cbReg   = kComputeCbs[chosen].cbReg;
        sid     = kComputeCbs[chosen].sid;
        sidMask = kComputeCbs[chosen].mask;

        x1_cdsp_iova_init(&iovaAlloc, kIovaBase32, kIovaSize32);
        memset(&pt, 0, sizeof(pt));
        pt.ops.ctx = this;
        pt.ops.alloc_pt_page = ptAllocPageCb;
        pt.ops.clean_cache = ptCleanCacheCb;
        for (int i = 0; i < 4; ++i) {
            pt.l3_va[i] = static_cast<uint64_t **>(IOMallocZero(512u * sizeof(uint64_t *)));
            pt.l3_pa[i] = static_cast<uint64_t *>(IOMallocZero(512u * sizeof(uint64_t)));
            if (!pt.l3_va[i] || !pt.l3_pa[i]) {
                teardown();
                return false;
            }
        }
        if (allocPtPage(&pt.l1_va, &pt.l1_pa) != 0) {
            teardown();
            return false;
        }

        IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(kAppsSmmuPhys, kAppsSmmuBytes, kIODirectionInOut);
        if (!md) {
            teardown();
            return false;
        }
        smmuMap = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
        md->release();
        if (!smmuMap) {
            teardown();
            return false;
        }
        smmu = reinterpret_cast<volatile uint32_t *>(smmuMap->getVirtualAddress());

        uint32_t oas = 0u;
        bool mmioOk = false;
        {
            X1SmmuLockGuard smmuLock;
            if (!smmuLock.held()) {
                IOLog("[x1-cdsp-smmu] APPS SMMU lock unavailable, not touching the SMMU\n");
                teardown(); // nothing claimed yet: frees tables and the spec slot only
                return false;
            }
            MmioOps ops{ smmu };
            x1_smmu::Geometry geo{};
            if (x1_smmu::readGeometry(ops, kAppsSmmuBytes, geo)) {
                oas = geo.oas;
                const uint32_t pasize = (oas >= 2u) ? 2u : 1u;
                const uint32_t freeBank = x1_smmu::findFreeBank(ops, geo);
                if (freeBank != x1_smmu::kInvalidIdx) {
                    bank = freeBank;
                    cbOff = geo.cbOffset(bank);
                    const uint32_t asid = bank & 0xFFu;
                    mmioWr32(smmu, x1_smmu::kRegCba2rBase + 4u * bank, 1u);                // CBA2R: VA64=1
                    mmioWr32(smmu, x1_smmu::kRegCbarBase + 4u * bank, 0x0001F300u);        // CBAR: Stage-1 + S2 bypass
                    mmioWr32(smmu, cbOff + 0x00u, 0u);                                     // SCTLR = 0
                    mmioWr32(smmu, cbOff + 0x38u, 0x000000FFu);                            // MAIR0[0] = 0xFF (WB-RWA)
                    mmioWr32(smmu, cbOff + 0x3Cu, 0u);
                    mmioWr32(smmu, cbOff + 0x10u, 0x00038000u | pasize);                   // TCR2: PASIZE (36/40-bit), SEP=7
                    mmioWr32(smmu, cbOff + 0x30u, 0x0080351Cu);                            // TCR: T0SZ=28 (64 GiB), WB-RWA, IS, 4K, EPD1=1
                    mmioWr32(smmu, cbOff + 0x20u, static_cast<uint32_t>(pt.l1_pa & 0xFFFFFFFFu));
                    mmioWr32(smmu, cbOff + 0x24u, static_cast<uint32_t>(pt.l1_pa >> 32) | (asid << 16));
                    mmioWr32(smmu, cbOff + 0x28u, 0u);
                    mmioWr32(smmu, cbOff + 0x2Cu, asid << 16);
                    mmioWr32(smmu, cbOff + 0x34u, 0u);
                    mmioWr32(smmu, cbOff + 0x58u, 0xFFFFFFFFu);                            // FSR = clear
                    x1_smmu::tlbSyncCb(ops, cbOff);
                    mmioWr32(smmu, cbOff + 0x00u, 0x00001027u);                            // SCTLR: M=1, TRE=1, AFE=1, CFRE=1

                    const x1_smmu::StreamSpec spec{ sid, sidMask };
                    x1_smmu::SavedSlot saved{};
                    uint32_t claimed = 0u;
                    if (x1_smmu::claimStreams(ops, geo, bank, &spec, 1u, &saved, claimed)) {
                        smrSlot = saved.idx;
                        oldSmr  = saved.oldSmr;
                        oldS2cr = saved.oldS2cr;
                        active  = true;
                        mmioOk  = true;
                    } else {
                        (void)x1_smmu::releaseStreamsAndBank(ops, cbOff, true, nullptr, 0u);
                        bank = x1_smmu::kInvalidIdx;
                        cbOff = 0u;
                    }
                }
            }
        }
        if (!mmioOk) {
            teardown();
            return false;
        }
        IOLog("[x1-cdsp-smmu] CB[%u] ready for compute-cb@%u SID=0x%x/0x%x slot=%u (oas=%u)\n",
              bank, cbReg, sid, sidMask, smrSlot, oas);
        return true;
    }

    void tlbSyncCb()
    {
        if (!smmu || bank == 0xFFFFFFFFu) return;
        mmioWr32(smmu, cbOff + 0x618u, 0xFFFFFFFFu); // TLBIALL
        mmioWr32(smmu, cbOff + 0x7F0u, 0xFFFFFFFFu); // TLBSYNC
        for (int i = 0; i < 1000 && (mmioRd32(smmu, cbOff + 0x7F4u) & 1u); ++i) IODelay(1);
    }

    void tlbSyncGlobalLocked()
    {
        if (!smmu) return;
        mmioWr32(smmu, 0x68u, 0xFFFFFFFFu); // TLBIALLNSNH
        mmioWr32(smmu, 0x70u, 0xFFFFFFFFu); // TLBGSYNC
        for (int i = 0; i < 1000 && (mmioRd32(smmu, 0x74u) & 1u); ++i) IODelay(1);
    }

    int mapDescriptor(IOMemoryDescriptor *desc, uint64_t totalBytes, uint32_t align, uint64_t *outDspIova, uint64_t *outAlignedBytes)
    {
        if (!active || !desc || !totalBytes || !outDspIova || !outAlignedBytes) return -22;
        const uint64_t alignedBytes = (totalBytes + 4095ULL) & ~4095ULL;
        if (alignedBytes > 0x80000000ULL) return -22;
        const uint32_t effAlign = (align >= 0x200000u || alignedBytes >= 0x200000ULL) ? 0x200000u : 4096u;
        uint32_t iova32 = x1_cdsp_iova_alloc(&iovaAlloc, static_cast<uint32_t>(alignedBytes), effAlign);
        if (!iova32 && effAlign > 4096u)
            iova32 = x1_cdsp_iova_alloc(&iovaAlloc, static_cast<uint32_t>(alignedBytes), 4096u);
        if (!iova32) return -12;

        uint64_t off = 0ULL;
        while (off < alignedBytes) {
            IOByteCount segLen = 0;
            const addr64_t segPa = desc->getPhysicalSegment(static_cast<IOByteCount>(off), &segLen, kIOMemoryMapperNone);
            if (!segPa || !segLen) {
                (void)x1_cdsp_pt_unmap_range(&pt, iova32, off);
                x1_cdsp_iova_free(&iovaAlloc, iova32);
                return -14;
            }
            const uint64_t segAligned = ((static_cast<uint64_t>(segLen) + 4095ULL) & ~4095ULL);
            const uint64_t run = (off + segAligned <= alignedBytes) ? segAligned : (alignedBytes - off);
            const int rc = x1_cdsp_pt_map_contig_run(&pt, iova32 + static_cast<uint32_t>(off),
                                                      static_cast<uint64_t>(segPa) & ~4095ULL, run);
            if (rc != 0) {
                (void)x1_cdsp_pt_unmap_range(&pt, iova32, off);
                x1_cdsp_iova_free(&iovaAlloc, iova32);
                return rc;
            }
            off += run;
        }
        tlbSyncCb();
        *outDspIova = (static_cast<uint64_t>(cbReg) << 32) | static_cast<uint64_t>(iova32);
        *outAlignedBytes = alignedBytes;
        return 0;
    }

    void unmapIova(uint64_t dspIova, uint64_t alignedBytes)
    {
        if (!active || !dspIova || !alignedBytes) return;
        const uint32_t iova32 = static_cast<uint32_t>(dspIova & 0xFFFFFFFFULL);
        (void)x1_cdsp_pt_unmap_range(&pt, iova32, alignedBytes);
        tlbSyncCb();
        x1_cdsp_iova_free(&iovaAlloc, iova32);
    }

    uint32_t readFsr()
    {
        return (smmu && bank != 0xFFFFFFFFu) ? mmioRd32(smmu, cbOff + 0x58u) : 0u;
    }

    void teardown()
    {
        if (smmu && (smrSlot != x1_smmu::kInvalidIdx || bank != x1_smmu::kInvalidIdx)) {
            X1SmmuLockGuard smmuLock;
            MmioOps ops{ smmu };
            const x1_smmu::SavedSlot saved{ smrSlot, oldSmr, oldS2cr };
            const uint32_t nSlots = (smrSlot != x1_smmu::kInvalidIdx) ? 1u : 0u;
            (void)x1_smmu::releaseStreamsAndBank(ops, cbOff, bank != x1_smmu::kInvalidIdx, &saved, nSlots);
            smrSlot = x1_smmu::kInvalidIdx;
            bank = x1_smmu::kInvalidIdx;
            cbOff = 0u;
        }
        if (gSmmuGlobal.lock) IOLockLock(gSmmuGlobal.lock);
        if (specIdx < 12u) {
            gSmmuGlobal.cbUsedMask &= ~(1u << specIdx);
            specIdx = 0xFFFFFFFFu;
        }
        if (gSmmuGlobal.lock) IOLockUnlock(gSmmuGlobal.lock);
        if (smmuMap) {
            smmuMap->release();
            smmuMap = nullptr;
            smmu = nullptr;
        }
        for (uint32_t i = 0; i < ptPageCount; ++i) {
            if (ptPages[i]) {
                ptPages[i]->complete(kIODirectionInOut);
                ptPages[i]->release();
                ptPages[i] = nullptr;
            }
        }
        ptPageCount = 0u;
        for (int i = 0; i < 4; ++i) {
            if (pt.l3_va[i]) { IOFree(pt.l3_va[i], 512u * sizeof(uint64_t *)); pt.l3_va[i] = nullptr; }
            if (pt.l3_pa[i]) { IOFree(pt.l3_pa[i], 512u * sizeof(uint64_t));   pt.l3_pa[i] = nullptr; }
        }
        active = false;
        bank = x1_smmu::kInvalidIdx;
    }
};

} // namespace x1_cdsp_smmu

// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1PlatformShared.h: Clean-room cross-kext shared platform bridge published on
// IOService::getPlatform() ("X1PlatformSharedPtr") so independent MH_FILESET kexts
// (X1GopDisplay, X1I2CHID, X1AdrenoProbe, future Audio/Iris/CDSP) share:
//   - G-1: Global TrustZone SCM / PAS transaction mutex (X1ScmLockGuard)
//   - S1/M3: Lockless HID/cursor interaction timestamp, CPU gov wake callback,
//            and max CPU cluster utilization for DDR bandwidth floor voting.

#pragma once

#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <libkern/c++/OSNumber.h>
#include <stdint.h>

static constexpr uint64_t kX1PlatformSharedMagic = 0x5831455348524431ULL; // 'X1SHRD1'

struct X1PlatformShared {
    uint64_t magic;
    IOLock *scmLock;
    volatile uint32_t scmOwnerTag;
    volatile uint64_t scmCallCount;
    volatile uint64_t scmContendCount;
    volatile uint64_t lastUserInputAbs;
    volatile uint64_t lastGovWakeAbs;
    volatile uint32_t cpuMaxClusterUtil;
    volatile uint32_t inputBoostDisabled;
    void (*volatile wakeCpuGovFn)(void);

    // G-2b: System S2Idle coordination & clamshell telemetry across kexts
    volatile uint32_t systemSleeping;
    volatile uint32_t displayOff;
    volatile uint32_t lidOpen;
    volatile uint32_t vpuActiveCount; // Active VPU33 decode/encode sessions requesting DDR BW floor
    void (*volatile hidPreSleepFn)(void);
    void (*volatile hidPostWakeFn)(void);
    void (*volatile gpuPreSleepFn)(void);
    void (*volatile gpuPostWakeFn)(void);

    // Stage 5 AirDrop A3: 2.4 GHz Wi-Fi/AWDL <-> BLE scan duty-cycle coexistence
    volatile uint32_t wifiBtCoex2gActive;
    volatile uint32_t reservedCoex;
    void (*volatile wifiBtCoexNotifyFn)(uint32_t active);
    volatile int displayTouchMode;
    volatile uint32_t displayHubSeen;

    // Stage N (CDSP NPU): DDR bandwidth floor & shared RSC/RPMh + APPS SMMU serialization
    volatile uint32_t cdspActiveCount;
    IOLock *rpmhLock;
    IOLock *smmuLock;
};

static inline X1PlatformShared *x1PlatformShared()
{
    static X1PlatformShared *sCached = nullptr;
    X1PlatformShared *p = __atomic_load_n(&sCached, __ATOMIC_ACQUIRE);
    if (p && p->magic == kX1PlatformSharedMagic)
        return p;

    IOService *plat = reinterpret_cast<IOService *>(IOService::getPlatform());
    if (!plat)
        return nullptr;

    OSObject *obj = plat->copyProperty("X1PlatformSharedPtr");
    OSNumber *num = OSDynamicCast(OSNumber, obj);
    if (num) {
        const uint64_t addr = num->unsigned64BitValue();
        if (addr) {
            X1PlatformShared *cand = reinterpret_cast<X1PlatformShared *>(static_cast<uintptr_t>(addr));
            if (cand->magic == kX1PlatformSharedMagic) {
                __atomic_store_n(&sCached, cand, __ATOMIC_RELEASE);
                p = cand;
            }
        }
    }
    if (obj)
        obj->release();
    return p;
}

static inline X1PlatformShared *x1PlatformSharedInit()
{
    if (X1PlatformShared *existing = x1PlatformShared())
        return existing;

    IOService *plat = reinterpret_cast<IOService *>(IOService::getPlatform());
    if (!plat)
        return nullptr;

    auto *p = static_cast<X1PlatformShared *>(IOMallocZero(sizeof(X1PlatformShared)));
    if (!p)
        return nullptr;
    p->scmLock = IOLockAlloc();
    if (!p->scmLock) {
        IOFree(p, sizeof(X1PlatformShared));
        return nullptr;
    }
    p->rpmhLock = IOLockAlloc();
    if (!p->rpmhLock) {
        IOLockFree(p->scmLock);
        IOFree(p, sizeof(X1PlatformShared));
        return nullptr;
    }
    p->smmuLock = IOLockAlloc();
    if (!p->smmuLock) {
        IOLockFree(p->rpmhLock);
        IOLockFree(p->scmLock);
        IOFree(p, sizeof(X1PlatformShared));
        return nullptr;
    }
    p->magic = kX1PlatformSharedMagic;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    OSNumber *num = OSNumber::withNumber(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p)), 64u);
    if (!num) {
        IOLockFree(p->smmuLock);
        IOLockFree(p->rpmhLock);
        IOLockFree(p->scmLock);
        IOFree(p, sizeof(X1PlatformShared));
        return nullptr;
    }

    // Kexts start on different matching threads. Re-check and publish under the platform's (recursive) property lock,
    // so exactly one block is ever visible; x1PlatformShared() caches per kext and would never notice a replacement.
    const IOReturn published = plat->runPropertyAction(
        [](OSObject *target, void *value, void *, void *, void *) -> IOReturn {
            if (x1PlatformShared())
                return kIOReturnExclusiveAccess;
            auto *owner = reinterpret_cast<IOService *>(target);
            return owner->setProperty("X1PlatformSharedPtr", static_cast<OSNumber *>(value)) ? kIOReturnSuccess
                                                                                             : kIOReturnNoMemory;
        },
        plat, num);
    num->release();
    if (published != kIOReturnSuccess) {
        // Never visible to anyone else: drop our block and adopt the winner's (if any).
        p->magic = 0;
        IOLockFree(p->smmuLock);
        IOLockFree(p->rpmhLock);
        IOLockFree(p->scmLock);
        IOFree(p, sizeof(X1PlatformShared));
    }
    return x1PlatformShared();
}

static inline X1PlatformShared *x1PlatformSharedWait(uint32_t maxWaitMs)
{
    for (uint32_t waited = 0; waited <= maxWaitMs; waited += 10u) {
        if (X1PlatformShared *p = x1PlatformShared())
            return p;
        if (waited < maxWaitMs)
            IOSleep(10);
    }
    return x1PlatformShared();
}

static inline void x1NoteUserInteraction()
{
    X1PlatformShared *s = x1PlatformShared();
    if (!s || __atomic_load_n(&s->inputBoostDisabled, __ATOMIC_RELAXED) != 0u)
        return;
    const uint64_t now = mach_absolute_time();
    __atomic_store_n(&s->lastUserInputAbs, now, __ATOMIC_RELEASE);
    void (*wakeFn)(void) = __atomic_load_n(&s->wakeCpuGovFn, __ATOMIC_ACQUIRE);
    if (wakeFn) {
        uint64_t prevWake = __atomic_load_n(&s->lastGovWakeAbs, __ATOMIC_RELAXED);
        uint64_t dtNs = 0;
        if (now > prevWake)
            absolutetime_to_nanoseconds(now - prevWake, &dtNs);
        if (prevWake == 0 || dtNs >= 4000000ULL) {
            if (__atomic_compare_exchange_n(&s->lastGovWakeAbs, &prevWake, now, true,
                                            __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
                wakeFn();
            }
        }
    }
}

struct X1ScmLockGuard {
    X1PlatformShared *shared = nullptr;
    IOLock *locked = nullptr;

    explicit X1ScmLockGuard(uint32_t ownerTag, uint32_t waitMs = 300u)
    {
        shared = x1PlatformSharedWait(waitMs);
        if (shared && shared->scmLock) {
            if (!IOLockTryLock(shared->scmLock)) {
                __atomic_add_fetch(&shared->scmContendCount, 1ULL, __ATOMIC_RELAXED);
                IOLockLock(shared->scmLock);
            }
            locked = shared->scmLock;
            __atomic_store_n(&shared->scmOwnerTag, ownerTag, __ATOMIC_RELEASE);
            __atomic_add_fetch(&shared->scmCallCount, 1ULL, __ATOMIC_RELAXED);
        }
    }

    ~X1ScmLockGuard()
    {
        if (locked) {
            if (shared)
                __atomic_store_n(&shared->scmOwnerTag, 0u, __ATOMIC_RELEASE);
            IOLockUnlock(locked);
        }
    }

    X1ScmLockGuard(const X1ScmLockGuard &) = delete;
    X1ScmLockGuard &operator=(const X1ScmLockGuard &) = delete;
};

struct X1RpmhLockGuard {
    X1PlatformShared *shared = nullptr;
    IOLock *locked = nullptr;

    explicit X1RpmhLockGuard(uint32_t waitMs = 300u)
    {
        shared = x1PlatformSharedWait(waitMs);
        if (shared && shared->rpmhLock) {
            IOLockLock(shared->rpmhLock);
            locked = shared->rpmhLock;
        }
    }

    ~X1RpmhLockGuard()
    {
        if (locked)
            IOLockUnlock(locked);
    }

    X1RpmhLockGuard(const X1RpmhLockGuard &) = delete;
    X1RpmhLockGuard &operator=(const X1RpmhLockGuard &) = delete;
};

// Allocators MUST check held() and give up without touching the SMMU when it is false. A release path only runs after a
// successful claim, i.e. after this kext has cached the shared block, so its guard always holds the lock.
struct X1SmmuLockGuard {
    X1PlatformShared *shared = nullptr;
    IOLock *locked = nullptr;

    explicit X1SmmuLockGuard(uint32_t waitMs = 300u)
    {
        shared = x1PlatformSharedWait(waitMs);
        if (shared && shared->smmuLock) {
            IOLockLock(shared->smmuLock);
            locked = shared->smmuLock;
        }
    }

    ~X1SmmuLockGuard()
    {
        if (locked)
            IOLockUnlock(locked);
    }

    bool held() const { return locked != nullptr; }

    X1SmmuLockGuard(const X1SmmuLockGuard &) = delete;
    X1SmmuLockGuard &operator=(const X1SmmuLockGuard &) = delete;
};

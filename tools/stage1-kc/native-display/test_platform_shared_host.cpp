/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Host test for X1PlatformShared.h under a mock IOKit. The header caches the shared block per kext, so this file is built
 * once per mock kext (-DKEXT=0, -DKEXT=1) and once as the test itself; tools/cdsp-npu/tests/run-host.sh does that.
 * The mock holds both kexts at their first property lookup until each has seen "not published yet", which is the
 * interleaving that used to leave them with different locks.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

typedef int IOReturn;
static constexpr IOReturn kIOReturnSuccess = 0, kIOReturnExclusiveAccess = 1, kIOReturnNoMemory = 2;

struct OSObject {
    std::atomic<int> refs{1};
    virtual ~OSObject() {}
    void retain() { ++refs; }
    void release() { if (--refs == 0) delete this; }
};
struct OSNumber : OSObject {
    uint64_t v = 0;
    static OSNumber *withNumber(unsigned long long n, unsigned) { auto *o = new OSNumber; o->v = n; return o; }
    uint64_t unsigned64BitValue() const { return v; }
};
#define OSDynamicCast(T, o) dynamic_cast<T *>(o)

struct IOLock { std::mutex m; };
extern std::atomic<int> gLocks, gBlocks;
inline IOLock *IOLockAlloc() { ++gLocks; return new IOLock; }
inline void IOLockFree(IOLock *l) { --gLocks; delete l; }
inline void IOLockLock(IOLock *l) { l->m.lock(); }
inline bool IOLockTryLock(IOLock *l) { return l->m.try_lock(); }
inline void IOLockUnlock(IOLock *l) { l->m.unlock(); }
inline void *IOMallocZero(size_t n) { ++gBlocks; return calloc(1, n); }
inline void IOFree(void *p, size_t) { --gBlocks; free(p); }
inline void IOSleep(unsigned) {}
inline uint64_t mach_absolute_time() { return 0; }
inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }

struct IOService : OSObject {
    typedef IOReturn (*Action)(OSObject *, void *, void *, void *, void *);
    std::recursive_mutex propLock; /* as in XNU: setProperty/copyProperty may be called from inside the action */
    OSNumber *prop = nullptr;
    bool failSet = false;
    static IOService *getPlatform();
    OSObject *copyProperty(const char *);
    bool setProperty(const char *, OSNumber *n)
    {
        std::lock_guard<std::recursive_mutex> g(propLock);
        if (failSet) return false;
        n->retain();
        if (prop) prop->release();
        prop = n;
        return true;
    }
    IOReturn runPropertyAction(Action a, OSObject *t, void *a0 = nullptr, void *a1 = nullptr, void *a2 = nullptr,
                               void *a3 = nullptr)
    {
        std::lock_guard<std::recursive_mutex> g(propLock);
        return a(t, a0, a1, a2, a3);
    }
};

struct Result { void *block, *smmuLock; bool held; };

#ifdef KEXT
#include "X1PlatformShared.h"
#define NAME2(k) kextStart##k
#define NAME(k) NAME2(k)
Result NAME(KEXT)(bool init)
{
    X1PlatformShared *s = init ? x1PlatformSharedInit() : x1PlatformShared();
    X1SmmuLockGuard guard(20u);
    return Result{ s, s ? s->smmuLock : nullptr, guard.held() };
}
#else
Result kextStart0(bool init);
Result kextStart1(bool init);
std::atomic<int> gLocks{0}, gBlocks{0};
static IOService *gPlatform = nullptr;
static std::mutex gGateLock;
static std::condition_variable gGateCv;
static int gGateWaiting = 0, gGateNeed = 0;

IOService *IOService::getPlatform() { return gPlatform; }

OSObject *IOService::copyProperty(const char *)
{
    OSNumber *seen;
    {
        std::lock_guard<std::recursive_mutex> g(propLock);
        seen = prop;
        if (seen) seen->retain();
    }
    std::unique_lock<std::mutex> l(gGateLock);
    if (gGateWaiting < gGateNeed) { /* only the first lookup of each kext waits */
        ++gGateWaiting;
        gGateCv.notify_all();
        gGateCv.wait(l, [] { return gGateWaiting >= gGateNeed; });
    }
    return seen;
}

int main()
{
    /* no platform / nothing published: the guard must say so instead of pretending to hold the lock */
    Result r = kextStart0(true);
    assert(!r.block && !r.held);
    static IOService platform;
    gPlatform = &platform;
    r = kextStart0(false);
    assert(!r.block && !r.held);

    /* a failed publication frees everything and reports failure */
    platform.failSet = true;
    r = kextStart0(true);
    assert(!r.block && !r.held && gLocks == 0 && gBlocks == 0);
    platform.failSet = false;

    /* both kexts see "not published", then both try to publish */
    gGateNeed = 2;
    Result a{}, b{};
    std::thread ta([&] { a = kextStart0(true); });
    std::thread tb([&] { b = kextStart1(true); });
    ta.join();
    tb.join();
    assert(a.block && a.block == b.block);
    assert(a.smmuLock == b.smmuLock);
    assert(a.held && b.held);
    assert(gBlocks == 1 && gLocks == 3); /* the loser's block and locks are gone */
    puts("[OK] test_platform_shared_publish");
    return 0;
}
#endif

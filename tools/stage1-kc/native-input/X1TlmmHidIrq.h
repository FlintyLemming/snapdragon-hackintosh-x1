/* SPDX-License-Identifier: MIT */
/*
 * Clean-room X1E80100 TLMM GPIO Summary Interrupt dispatcher & storm/miss guards
 * for SnapI2CHID (G6-1).
 *
 * Hardware register layout verified from Yoga Slim 7x Linux DT & pinctrl_x1e80100 BTF:
 *   - TLMM base: 0x0F100000, stride 0x1000 per GPIO, 238 GPIOs (0..237)
 *   - Reserved GPIOs (never read/write): 34..35, 44..47, 65, >= 238
 *   - Pin registers: +0x00 CTL, +0x04 IN_OUT, +0x08 INTR_CFG, +0x0C INTR_STATUS
 *   - INTR_CFG (matches SM8550):
 *       bit 0     INTR_ENABLE
 *       bit 1     INTR_POL_CTL (0 = low/falling, 1 = high/rising)
 *       bits 3:2  INTR_DECT_CTL (0 = Level, 1 = PosEdge, 2 = NegEdge, 3 = DualEdge)
 *       bit 4     INTR_RAW_STATUS_EN
 *       bits 7:5  TARGET_PROC (3 = APPS/KPSS -> TLMM Summary SPI 208 / INTID 240)
 *       bits 31:8 preserved untouched
 *   - INTR_STATUS: bit 0, cleared by writing 0 (intr_ack_high = 0)
 *   - GICv3 GICD base: 0x17000000, GICD_ICENABLER(n) at 0x180 + (n / 32) * 4
 *
 * PDC wakeirq_map reference (not used in G6-1, recorded for future sleep/wake):
 *   GPIO 3 -> PDC 71 (SPI 546), GPIO 51 -> PDC 79 (SPI 554), GPIO 67 -> PDC 88 (SPI 563).
 */
#ifndef X1_TLMM_HID_IRQ_H
#define X1_TLMM_HID_IRQ_H

#include <stdint.h>
#include <stdbool.h>

static constexpr uint64_t kX1TlmmPhysBase      = 0x0F100000ULL;
static constexpr uint32_t kX1TlmmPinStride     = 0x1000u;
static constexpr uint32_t kX1TlmmNumPins       = 238u;

static constexpr uint32_t kX1TlmmRegCtl        = 0x00u;
static constexpr uint32_t kX1TlmmRegInOut      = 0x04u;
static constexpr uint32_t kX1TlmmRegIntrCfg    = 0x08u;
static constexpr uint32_t kX1TlmmRegIntrStatus = 0x0Cu;

static constexpr uint32_t kX1TlmmSummaryIntid  = 240u; /* GIC SPI 208 + 32 */
static constexpr uint64_t kX1GicdPhysBase      = 0x17000000ULL;
static constexpr uint32_t kX1GicdSize          = 0x10000u;
static constexpr uint32_t kX1GicdIcenablerOff  = 0x180u;

static constexpr uint32_t kX1IntrEnable        = (1u << 0);
static constexpr uint32_t kX1IntrPolHigh       = (1u << 1);
static constexpr uint32_t kX1IntrDectMask      = (3u << 2);
static constexpr uint32_t kX1IntrRawStatusEn   = (1u << 4);
static constexpr uint32_t kX1IntrTargetShift   = 5u;
static constexpr uint32_t kX1IntrTargetMask    = (7u << kX1IntrTargetShift);
static constexpr uint32_t kX1IntrTargetApps    = (3u << kX1IntrTargetShift);
static constexpr uint32_t kX1IntrLowByteMask   = 0xFFu;

static constexpr uint32_t kX1HidIrqWatchdogUs  = 250000u;

static inline void x1_tlmm_barrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline bool x1_tlmm_is_reserved_pin(uint32_t pin)
{
    if (pin >= kX1TlmmNumPins)
        return true;
    if (pin >= 34u && pin <= 35u)
        return true;
    if (pin >= 44u && pin <= 47u)
        return true;
    if (pin == 65u)
        return true;
    return false;
}

static inline uint32_t x1_tlmm_build_intr_cfg(uint32_t orig_cfg, bool active_low, bool enable)
{
    uint32_t cfg = orig_cfg & ~kX1IntrLowByteMask;
    cfg |= kX1IntrTargetApps | kX1IntrRawStatusEn; /* Level detection (DECT=0) */
    if (!active_low)
        cfg |= kX1IntrPolHigh;
    if (enable)
        cfg |= kX1IntrEnable;
    return cfg;
}

static inline uint32_t x1_tlmm_decide_timer_us(bool irq_active, bool needs_fast_tick,
                                                uint32_t poll_us,
                                                uint32_t watchdog_us = kX1HidIrqWatchdogUs)
{
    if (!irq_active)
        return poll_us;
    return needs_fast_tick ? poll_us : watchdog_us;
}

class X1TlmmIrqCore {
public:
    static constexpr int kMaxSlots = 4;
    static constexpr uint32_t kConsecSpuriousLimit = 256u;
    static constexpr uint32_t kWindowSpuriousLimit = 2000u;
    static constexpr uint64_t kWindowUs            = 100000u;
    static constexpr uint64_t kMissThresholdUs     = 20000u;
    static constexpr uint32_t kMissFallbackLimit   = 3u;

    struct Slot {
        uint32_t pin = 0;
        volatile uint32_t *regs = nullptr;
        bool activeLow = true;
        uint32_t origCfg = 0;
        uint32_t maskedCfg = 0;
        uint32_t armedCfg = 0;
        volatile bool registered = false;
        volatile bool armed = false;
        volatile bool fallenBack = false;
        uint64_t irqCount = 0;
        uint64_t missCount = 0;
        uint32_t consecMisses = 0;
        uint64_t lastIrqUs = 0;
        uint64_t armedAtUs = 0;
        void (*wakeFn)(void *) = nullptr;
        void *wakeCtx = nullptr;
    };

    volatile uint32_t *gicdBase = nullptr;
    uint32_t summaryIntid = kX1TlmmSummaryIntid;
    volatile bool stormTripped = false;
    uint64_t spuriousCount = 0;
    uint32_t consecSpurious = 0;
    uint32_t windowSpurious = 0;
    uint64_t windowStartUs = 0;
    Slot slots[kMaxSlots];

    void reset()
    {
        gicdBase = nullptr;
        summaryIntid = kX1TlmmSummaryIntid;
        stormTripped = false;
        spuriousCount = 0;
        consecSpurious = 0;
        windowSpurious = 0;
        windowStartUs = 0;
        for (int i = 0; i < kMaxSlots; i++)
            slots[i] = Slot{};
    }

    int registerSlot(uint32_t pin, volatile uint32_t *regs, bool activeLow,
                     void (*wakeFn)(void *), void *wakeCtx)
    {
        if (!regs || !wakeFn || x1_tlmm_is_reserved_pin(pin))
            return -1;
        for (int i = 0; i < kMaxSlots; i++) {
            if (slots[i].registered && slots[i].pin == pin)
                return i;
        }
        int freeIdx = -1;
        for (int i = 0; i < kMaxSlots; i++) {
            if (!slots[i].registered) {
                freeIdx = i;
                break;
            }
        }
        if (freeIdx < 0)
            return -1;

        Slot &s = slots[freeIdx];
        s = Slot{};
        s.pin = pin;
        s.regs = regs;
        s.activeLow = activeLow;
        s.origCfg = regs[kX1TlmmRegIntrCfg / 4u];
        s.maskedCfg = x1_tlmm_build_intr_cfg(s.origCfg, activeLow, false);
        s.armedCfg = x1_tlmm_build_intr_cfg(s.origCfg, activeLow, true);
        s.wakeFn = wakeFn;
        s.wakeCtx = wakeCtx;

        regs[kX1TlmmRegIntrCfg / 4u] = s.maskedCfg;
        regs[kX1TlmmRegIntrStatus / 4u] = 0u;
        x1_tlmm_barrier();

        __atomic_store_n(&s.registered, true, __ATOMIC_RELEASE);
        return freeIdx;
    }

    bool armSlot(int idx, uint64_t nowUs)
    {
        if (idx < 0 || idx >= kMaxSlots)
            return false;
        Slot &s = slots[idx];
        if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE) || !s.regs)
            return false;
        if (__atomic_load_n(&stormTripped, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&s.fallenBack, __ATOMIC_ACQUIRE))
            return false;

        s.regs[kX1TlmmRegIntrStatus / 4u] = 0u;
        x1_tlmm_barrier();
        __atomic_store_n(&s.armedAtUs, nowUs, __ATOMIC_RELAXED);
        __atomic_store_n(&s.armed, true, __ATOMIC_RELEASE);
        s.regs[kX1TlmmRegIntrCfg / 4u] = s.armedCfg;
        x1_tlmm_barrier();
        return true;
    }

    void disarmSlot(int idx)
    {
        if (idx < 0 || idx >= kMaxSlots)
            return;
        Slot &s = slots[idx];
        if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE) || !s.regs)
            return;
        __atomic_store_n(&s.armed, false, __ATOMIC_RELEASE);
        s.regs[kX1TlmmRegIntrCfg / 4u] = s.maskedCfg;
        s.regs[kX1TlmmRegIntrStatus / 4u] = 0u;
        x1_tlmm_barrier();
    }

    void unregisterSlot(int idx)
    {
        if (idx < 0 || idx >= kMaxSlots)
            return;
        Slot &s = slots[idx];
        if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE))
            return;
        disarmSlot(idx);
        if (s.regs) {
            s.regs[kX1TlmmRegIntrCfg / 4u] = s.origCfg;
            s.regs[kX1TlmmRegIntrStatus / 4u] = 0u;
            x1_tlmm_barrier();
        }
        __atomic_store_n(&s.registered, false, __ATOMIC_RELEASE);
    }

    uint32_t handleSummaryIrq(uint64_t nowUs)
    {
        uint32_t handled = 0;
        for (int i = 0; i < kMaxSlots; i++) {
            Slot &s = slots[i];
            if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE) || !s.regs)
                continue;
            if (!__atomic_load_n(&s.armed, __ATOMIC_ACQUIRE))
                continue;
            if (s.regs[kX1TlmmRegIntrStatus / 4u] & 1u) {
                /* One-shot mask & clear before waking work loop (Level-Low safety). */
                s.regs[kX1TlmmRegIntrCfg / 4u] = s.maskedCfg;
                s.regs[kX1TlmmRegIntrStatus / 4u] = 0u;
                x1_tlmm_barrier();
                __atomic_store_n(&s.armed, false, __ATOMIC_RELEASE);
                __atomic_store_n(&s.lastIrqUs, nowUs, __ATOMIC_RELEASE);
                __atomic_add_fetch(&s.irqCount, 1ULL, __ATOMIC_RELAXED);
                __atomic_store_n(&s.consecMisses, 0u, __ATOMIC_RELAXED);
                handled++;
                if (s.wakeFn)
                    s.wakeFn(s.wakeCtx);
            }
        }

        if (handled > 0u) {
            consecSpurious = 0u;
            return handled;
        }

        spuriousCount++;
        consecSpurious++;
        if (!windowStartUs || nowUs < windowStartUs || (nowUs - windowStartUs) >= kWindowUs) {
            windowStartUs = nowUs;
            windowSpurious = 1u;
        } else {
            windowSpurious++;
        }

        if ((consecSpurious >= kConsecSpuriousLimit || windowSpurious >= kWindowSpuriousLimit) &&
            !__atomic_load_n(&stormTripped, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&stormTripped, true, __ATOMIC_RELEASE);
            for (int i = 0; i < kMaxSlots; i++) {
                Slot &s = slots[i];
                if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE))
                    continue;
                __atomic_store_n(&s.armed, false, __ATOMIC_RELEASE);
                if (s.regs) {
                    s.regs[kX1TlmmRegIntrCfg / 4u] = s.maskedCfg;
                    s.regs[kX1TlmmRegIntrStatus / 4u] = 0u;
                }
            }
            if (gicdBase) {
                const uint32_t off = (kX1GicdIcenablerOff + (summaryIntid / 32u) * 4u) / 4u;
                gicdBase[off] = (1u << (summaryIntid % 32u));
            }
            x1_tlmm_barrier();
            for (int i = 0; i < kMaxSlots; i++) {
                Slot &s = slots[i];
                if (__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE) && s.wakeFn)
                    s.wakeFn(s.wakeCtx);
            }
        }
        return 0u;
    }

    bool noteWatchdogCheck(int idx, bool attentionAsserted, uint64_t nowUs)
    {
        if (idx < 0 || idx >= kMaxSlots)
            return false;
        Slot &s = slots[idx];
        if (!__atomic_load_n(&s.registered, __ATOMIC_ACQUIRE) ||
            !__atomic_load_n(&s.armed, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&s.fallenBack, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&stormTripped, __ATOMIC_ACQUIRE))
            return false;

        if (!attentionAsserted) {
            __atomic_store_n(&s.consecMisses, 0u, __ATOMIC_RELAXED);
            return false;
        }
        const uint64_t armedAt = __atomic_load_n(&s.armedAtUs, __ATOMIC_RELAXED);
        if (nowUs >= armedAt && (nowUs - armedAt) >= kMissThresholdUs) {
            __atomic_add_fetch(&s.missCount, 1ULL, __ATOMIC_RELAXED);
            const uint32_t cm = __atomic_add_fetch(&s.consecMisses, 1u, __ATOMIC_RELAXED);
            if (cm >= kMissFallbackLimit) {
                __atomic_store_n(&s.fallenBack, true, __ATOMIC_RELEASE);
                disarmSlot(idx);
                return true;
            }
        }
        return false;
    }
};

#endif /* X1_TLMM_HID_IRQ_H */

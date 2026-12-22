/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1AppsSmmuAlloc.h: Clean-room ARM SMMUv2 (APPS SMMU @ 0x15000000) Context Bank
 * and Stream Match Register (SMR/S2CR) allocator and Gunyah-safe reclaimer.
 *
 * Pure <stdint.h> header (no IOKit dependency) shared by kernel kexts (X1Camera,
 * X1CdspNpu) and host ASan/UBSan unit tests. Callers MUST hold X1SmmuLockGuard
 * (X1PlatformShared.h) across all scan/program/release MMIO sequences so
 * concurrent kexts never double-claim a Context Bank or SMR slot or race on
 * global TLB invalidation.
 */
#pragma once

#include <stdint.h>

namespace x1_smmu {

static constexpr uint32_t kRegIdr0        = 0x20u;
static constexpr uint32_t kRegIdr1        = 0x24u;
static constexpr uint32_t kRegIdr2        = 0x28u;
static constexpr uint32_t kRegTlbiAllNsnh = 0x68u;
static constexpr uint32_t kRegTlbGsync    = 0x70u;
static constexpr uint32_t kRegTlbGstatus  = 0x74u;
static constexpr uint32_t kRegSmrBase     = 0x800u;
static constexpr uint32_t kRegS2crBase    = 0xC00u;
static constexpr uint32_t kRegCbarBase    = 0x1000u;
static constexpr uint32_t kRegCba2rBase   = 0x1800u;

static constexpr uint32_t kCbSctlr        = 0x00u;
static constexpr uint32_t kCbFsr          = 0x58u;
static constexpr uint32_t kCbTlbiAll      = 0x618u;
static constexpr uint32_t kCbTlbSync      = 0x7F0u;
static constexpr uint32_t kCbTlbStatus    = 0x7F4u;

static constexpr uint32_t kSmrValid       = 0x80000000u;
static constexpr uint32_t kS2crTypeMask   = 0x30000u; /* 0 = Translation */
static constexpr uint32_t kInvalidIdx     = 0xFFFFFFFFu;

struct Geometry {
    uint32_t idr0   = 0u;
    uint32_t idr1   = 0u;
    uint32_t idr2   = 0u;
    uint32_t groups = 0u;
    uint32_t banks  = 0u;
    uint32_t pages  = 0u;
    uint32_t pgSz   = 0u;
    uint32_t oas    = 0u;

    uint32_t cbOffset(uint32_t bank) const { return (pages + bank) * pgSz; }
};

struct StreamSpec {
    uint16_t sid;
    uint16_t mask;
};

struct SavedSlot {
    uint32_t idx     = kInvalidIdx;
    uint32_t oldSmr  = 0u;
    uint32_t oldS2cr = 0u;
};

/* What a released slot read back as; *Kept = the as-found word did not stick. */
struct SlotReadback {
    uint32_t smr      = 0u;
    uint32_t s2cr     = 0u;
    bool     smrKept  = false;
    bool     s2crKept = false;
};

static inline bool streamsOverlap(uint16_t sidA, uint16_t maskA, uint16_t sidB, uint16_t maskB)
{
    return (((sidA ^ sidB) & static_cast<uint16_t>(~(maskA | maskB))) == 0u);
}

static inline bool smrMatchesStream(uint32_t smr, uint16_t sid, uint16_t mask)
{
    if (!(smr & kSmrValid)) return false;
    const uint16_t id = static_cast<uint16_t>(smr & 0x7FFFu);
    const uint16_t mk = static_cast<uint16_t>((smr >> 16) & 0x7FFFu);
    return streamsOverlap(id, mk, sid, mask);
}

static inline uint32_t makeSmr(uint16_t sid, uint16_t mask)
{
    return kSmrValid | (static_cast<uint32_t>(mask & 0x7FFFu) << 16) | static_cast<uint32_t>(sid & 0x7FFFu);
}

template <class Ops>
static inline bool readGeometry(Ops &ops, uint64_t mmioBytes, Geometry &geo)
{
    geo = Geometry{};
    geo.idr0   = ops.rd32(kRegIdr0);
    geo.idr1   = ops.rd32(kRegIdr1);
    geo.idr2   = ops.rd32(kRegIdr2);
    geo.groups = geo.idr0 & 0xFFu;
    geo.banks  = geo.idr1 & 0xFFu;
    geo.pages  = 1u << (((geo.idr1 >> 28) & 7u) + 1u);
    geo.pgSz   = (geo.idr1 & (1u << 31)) ? 65536u : 4096u;
    geo.oas    = (geo.idr2 >> 4) & 0x7u;
    if (!(geo.idr0 & (1u << 30)) || !(geo.idr2 & (1u << 12)) ||
        geo.groups == 0u || geo.groups > 128u ||
        geo.banks < 2u || geo.banks > 128u ||
        static_cast<uint64_t>(geo.pages + geo.banks) * geo.pgSz > mmioBytes) {
        return false;
    }
    return true;
}

template <class Ops>
static inline void tlbSyncGlobal(Ops &ops)
{
    ops.wr32(kRegTlbiAllNsnh, 0xFFFFFFFFu);
    ops.wr32(kRegTlbGsync, 0xFFFFFFFFu);
    for (int i = 0; i < 1000 && (ops.rd32(kRegTlbGstatus) & 1u); ++i)
        ops.udelay(1u);
}

template <class Ops>
static inline void tlbSyncCb(Ops &ops, uint32_t cbOff)
{
    ops.wr32(cbOff + kCbTlbiAll, 0xFFFFFFFFu);
    ops.wr32(cbOff + kCbTlbSync, 0xFFFFFFFFu);
    for (int i = 0; i < 1000 && (ops.rd32(cbOff + kCbTlbStatus) & 1u); ++i)
        ops.udelay(1u);
}

template <class Ops>
static inline uint32_t findFreeBank(Ops &ops, const Geometry &geo)
{
    uint64_t used[2] = { 0ULL, 0ULL };
    for (uint32_t i = 0; i < geo.groups; ++i) {
        const uint32_t smr  = ops.rd32(kRegSmrBase + 4u * i);
        const uint32_t s2cr = ops.rd32(kRegS2crBase + 4u * i);
        if (!(smr & kSmrValid)) continue;
        if ((s2cr & kS2crTypeMask) == 0u) {
            const uint32_t b = s2cr & 0xFFu;
            if (b < geo.banks)
                used[b / 64u] |= (1ULL << (b % 64u));
        }
    }
    for (int b = static_cast<int>(geo.banks) - 1; b >= 1; --b) {
        if ((used[b / 64] >> (b % 64)) & 1ULL) continue;
        if (ops.rd32(geo.cbOffset(static_cast<uint32_t>(b)) + kCbSctlr) & 1u) continue;
        return static_cast<uint32_t>(b);
    }
    return kInvalidIdx;
}

template <class Ops>
static inline uint32_t findStreamSlot(Ops &ops, const Geometry &geo, uint16_t sid, uint16_t mask)
{
    uint32_t freeSlot = kInvalidIdx;
    for (uint32_t i = 0; i < geo.groups; ++i) {
        const uint32_t smr = ops.rd32(kRegSmrBase + 4u * i);
        if (!(smr & kSmrValid)) {
            if (freeSlot == kInvalidIdx) freeSlot = i;
            continue;
        }
        if (smrMatchesStream(smr, sid, mask))
            return i;
    }
    return freeSlot;
}

/*
 * Restore a previously claimed SMR slot:
 *  - If oldSmr was valid, restore S2CR first then SMR (symmetric with claim).
 *  - If oldSmr was invalid (a free slot), restore SMR only and NEVER write S2CR
 *    (unreachable free slot; writing as-found words to unreachable/hypervisor
 *    registers can trigger SError under Gunyah).
 */
template <class Ops>
static inline bool restoreSlot(Ops &ops, const SavedSlot &sl,
                               uint32_t *outSmr = nullptr, uint32_t *outS2cr = nullptr,
                               bool *outSmrKept = nullptr, bool *outS2crKept = nullptr)
{
    bool ok = true;
    const uint32_t smrOff  = kRegSmrBase + 4u * sl.idx;
    const uint32_t s2crOff = kRegS2crBase + 4u * sl.idx;
    if (outSmrKept)  *outSmrKept  = false;
    if (outS2crKept) *outS2crKept = false;

    if (sl.oldSmr & kSmrValid) {
        ops.wr32(s2crOff, sl.oldS2cr);
        const uint32_t nowS2cr = ops.rd32(s2crOff);
        if (nowS2cr != sl.oldS2cr) { ok = false; if (outS2crKept) *outS2crKept = true; }
        ops.wr32(smrOff, sl.oldSmr);
        const uint32_t nowSmr = ops.rd32(smrOff);
        if (nowSmr != sl.oldSmr) { ok = false; if (outSmrKept) *outSmrKept = true; }
        if (outSmr)  *outSmr  = nowSmr;
        if (outS2cr) *outS2cr = nowS2cr;
    } else {
        ops.wr32(smrOff, sl.oldSmr);
        const uint32_t nowSmr = ops.rd32(smrOff);
        if (nowSmr != sl.oldSmr) { ok = false; if (outSmrKept) *outSmrKept = true; }
        if (outSmr)  *outSmr  = nowSmr;
        if (outS2cr) *outS2cr = ops.rd32(s2crOff);
    }
    return ok;
}

/*
 * Claim all `count` streams into `bank` (caller must hold X1SmmuLockGuard).
 * On any slot exhaustion, rolls back all partially claimed slots so zero slots leak.
 */
template <class Ops>
static inline bool claimStreams(Ops &ops, const Geometry &geo, uint32_t bank,
                                const StreamSpec *streams, uint32_t count,
                                SavedSlot *saved, uint32_t &claimedOut)
{
    claimedOut = 0u;
    if (!streams || count == 0u || !saved) return false;
    for (uint32_t s = 0; s < count; ++s) {
        const uint32_t slot = findStreamSlot(ops, geo, streams[s].sid, streams[s].mask);
        if (slot == kInvalidIdx) {
            for (uint32_t r = claimedOut; r-- > 0u;)
                (void)restoreSlot(ops, saved[r]);
            if (claimedOut > 0u)
                tlbSyncGlobal(ops);
            claimedOut = 0u;
            return false;
        }
        saved[claimedOut++] = SavedSlot{
            slot,
            ops.rd32(kRegSmrBase + 4u * slot),
            ops.rd32(kRegS2crBase + 4u * slot),
        };
        ops.wr32(kRegS2crBase + 4u * slot, bank & 0xFFu);
        ops.wr32(kRegSmrBase + 4u * slot, makeSmr(streams[s].sid, streams[s].mask));
    }
    tlbSyncGlobal(ops);
    return true;
}

/*
 * Safe Gunyah-compatible release order (caller must hold X1SmmuLockGuard):
 *   1. Restore SMRs (and S2CR only if oldSmr was valid) in reverse order.
 *   2. Global TLB invalidate + sync BEFORE disabling the Context Bank.
 *   3. Disable Context Bank (SCTLR = 0; keep Stage-1 CBAR/CBA2R) + CB TLB sync.
 * `readback`, if given, receives one entry per slot.
 */
template <class Ops>
static inline bool releaseStreamsAndBank(Ops &ops, uint32_t cbOff, bool hasBank,
                                         const SavedSlot *saved, uint32_t count,
                                         SlotReadback *readback = nullptr)
{
    bool ok = true;
    for (uint32_t i = count; i-- > 0u;) {
        SlotReadback rb{};
        ok = restoreSlot(ops, saved[i], &rb.smr, &rb.s2cr, &rb.smrKept, &rb.s2crKept) && ok;
        if (readback) readback[i] = rb;
    }
    if (count > 0u)
        tlbSyncGlobal(ops);
    if (hasBank) {
        ops.wr32(cbOff + kCbSctlr, 0u);
        tlbSyncCb(ops, cbOff);
    }
    return ok;
}

} // namespace x1_smmu

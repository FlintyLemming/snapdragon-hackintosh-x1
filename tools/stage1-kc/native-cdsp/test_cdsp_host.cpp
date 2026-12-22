/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "X1AppsSmmuAlloc.h"

extern "C" {
#include "X1CdspCore.h"
#include "X1FastRpcCore.h"
}

struct MockPtAlloc {
    std::vector<uint64_t *> pages;
    uint64_t next_pa = 0x100000000ULL;
};

static int mock_alloc_page(void *ctx, uint64_t **out_va, uint64_t *out_pa) {
    auto *m = static_cast<MockPtAlloc *>(ctx);
    uint64_t *p = static_cast<uint64_t *>(aligned_alloc(4096, 4096));
    if (!p) return -12;
    memset(p, 0, 4096);
    m->pages.push_back(p);
    *out_va = p;
    *out_pa = m->next_pa;
    m->next_pa += 4096ULL;
    return 0;
}

static void mock_clean_cache(void *, const void *, size_t) {}

static void test_iova_and_pt() {
    X1CdspIovaAlloc alloc{};
    x1_cdsp_iova_init(&alloc, 0x10000000u, 0x40000000u); // 1 GiB window [256MiB .. 1.25GiB)

    uint32_t a1 = x1_cdsp_iova_alloc(&alloc, 0x4000u, 4096u);
    assert(a1 == 0x10000000u);
    uint32_t a2 = x1_cdsp_iova_alloc(&alloc, 0x200000u, 0x200000u);
    assert(a2 == 0x10200000u);
    uint32_t a3 = x1_cdsp_iova_alloc(&alloc, 0x1000u, 4096u);
    assert(a3 == 0x10004000u); // fits in gap!
    x1_cdsp_iova_free(&alloc, a2);
    uint32_t a4 = x1_cdsp_iova_alloc(&alloc, 0x400000u, 0x200000u);
    assert(a4 == 0x10200000u); // reuses freed 2M-aligned region

    MockPtAlloc m{};
    X1CdspPt pt{};
    pt.ops.ctx = &m;
    pt.ops.alloc_pt_page = mock_alloc_page;
    pt.ops.clean_cache = mock_clean_cache;
    assert(mock_alloc_page(&m, &pt.l1_va, &pt.l1_pa) == 0);
    for (int i = 0; i < 4; ++i) {
        pt.l3_va[i] = static_cast<uint64_t **>(calloc(512, sizeof(uint64_t *)));
        pt.l3_pa[i] = static_cast<uint64_t *>(calloc(512, sizeof(uint64_t)));
    }

    // Map 4K + 2M block + 4K mixed contiguous run across 2M boundary:
    // Start at 0x101FE000 (8 KiB before 0x10200000), length = 8K + 2M + 8K, PA = 0x901FE000 (aligned at 0x90200000)
    assert(x1_cdsp_pt_map_contig_run(&pt, 0x101FE000u, 0x901FE000ULL, 0x204000ULL) == 0);
    // Check L2[0x10000000>>21 = 128] has L3 table for 0x101FE000..0x101FFFFF
    uint32_t l2_pre = 0x101FE000u >> 21;
    assert((pt.l2_va[0][l2_pre] & 3ULL) == X1_CDSP_PT_PTE_VALID);
    assert(pt.l3_va[0][l2_pre][510] == (0x901FE000ULL | X1_CDSP_PT_PAGE_WB_IS));
    assert(pt.l3_va[0][l2_pre][511] == (0x901FF000ULL | X1_CDSP_PT_PAGE_WB_IS));

    // Check L2[0x10200000>>21 = 129] is a 2 MiB Block!
    uint32_t l2_blk = 0x10200000u >> 21;
    assert((pt.l2_va[0][l2_blk] & 3ULL) == X1_CDSP_PT_BLK_VALID);
    assert(pt.l2_va[0][l2_blk] == (0x90200000ULL | X1_CDSP_PT_BLOCK_WB_IS));

    // Check L2[0x10400000>>21 = 130] has L3 entries [0..1]
    uint32_t l2_post = 0x10400000u >> 21;
    assert((pt.l2_va[0][l2_post] & 3ULL) == X1_CDSP_PT_PTE_VALID);
    assert(pt.l3_va[0][l2_post][0] == (0x90400000ULL | X1_CDSP_PT_PAGE_WB_IS));
    assert(pt.l3_va[0][l2_post][1] == (0x90401000ULL | X1_CDSP_PT_PAGE_WB_IS));

    // Partial unmap of 2M block must fail safely
    assert(x1_cdsp_pt_unmap_range(&pt, 0x10200000u, 0x1000u) != 0);
    // Full unmap across 4K + 2M + 4K must succeed cleanly
    assert(x1_cdsp_pt_unmap_range(&pt, 0x101FE000u, 0x204000ULL) == 0);
    assert(pt.l2_va[0][l2_blk] == 0ULL);
    assert(pt.l3_va[0][l2_pre][510] == 0ULL);
    assert(pt.l3_va[0][l2_post][1] == 0ULL);

    for (int i = 0; i < 4; ++i) {
        free(pt.l3_va[i]);
        free(pt.l3_pa[i]);
    }
    for (uint64_t *p : m.pages) free(p);
    printf("[OK] test_iova_and_pt\n");
}

static void test_pack_invoke() {
    alignas(4096) uint8_t ctrl[65536];
    const uint64_t ctrl_iova = (1ULL << 32) | 0x10000000ULL;

    uint32_t in_scalar[2] = { 0x11223344u, 0x55667788u };
    uint32_t out_scalar[1] = { 0u };
    X1CdspPackArg args[3] = {};
    // arg[0]: inline in
    args[0].ptr = in_scalar;
    args[0].len = sizeof(in_scalar);
    // arg[1]: zero-copy mapped DMA buffer in
    args[1].len = 1048576u;
    args[1].is_mapped = 1u;
    args[1].mapped_iova = (1ULL << 32) | 0x20000000ULL;
    args[1].mapped_page_size = 1048576u;
    args[1].offset = 4096u;
    // arg[2]: inline out
    args[2].ptr = out_scalar;
    args[2].len = sizeof(out_scalar);

    X1CdspPackLayout layout{};
    X1CdspMsg msg{};
    const uint32_t sc = x1_cdsp_scalars(0u, 4u, 2u, 1u, 0u, 0u);
    assert(x1_cdsp_pack_invoke(ctrl, ctrl_iova, sizeof(ctrl), 3, 101, 0xCAFEULL, 0x1234u, sc,
                                args, &layout, &msg) == 0);
    assert(msg.client_id == 3);
    assert(msg.handle == 0x1234u);
    assert(msg.sc == sc);
    assert(msg.addr == ctrl_iova);
    assert(layout.aligned_size == 4096u); // Big mapped arg[1] did NOT copy 1 MiB into ctrl!

    // Check rpra[1].pv = mapped_iova + offset
    uint64_t rpra1_pv = 0;
    memcpy(&rpra1_pv, ctrl + 16, 8);
    assert(rpra1_pv == ((1ULL << 32) | 0x20001000ULL));

    // Simulate DSP writing inline output
    uint32_t fake_res = 0xDEADBEEFu;
    memcpy(ctrl + layout.arg_off[2], &fake_res, 4);
    x1_cdsp_unpack_outputs(ctrl, &layout, args);
    assert(out_scalar[0] == 0xDEADBEEFu);

    // Check INIT_CREATE_ATTR scalar = (7<<24)|(4<<16)
    const uint32_t sc_create = x1_cdsp_scalars(0u, X1_CDSP_RMID_INIT_CREATE_ATTR, 4u, 0u, 0u, 0u);
    assert(sc_create == 0x07040000u);
    printf("[OK] test_pack_invoke\n");
}

static void test_smmu_alloc_and_concurrency() {
    struct MockAppsSmmu {
        uint32_t groups = 117u;
        uint32_t banks  = 74u;
        uint32_t pages  = 128u;
        uint32_t pgSz   = 4096u;
        std::map<uint32_t, uint32_t> reg;
        uint32_t s2crOnFreeWrites = 0u;
        int opSeq = 0;
        int lastGlobalSyncSeq = -1;
        int lastCbDisableSeq  = -1;

        MockAppsSmmu() {
            reg[x1_smmu::kRegIdr0] = (1u << 30) | groups;
            reg[x1_smmu::kRegIdr1] = (6u << 28) | banks;
            reg[x1_smmu::kRegIdr2] = (1u << 12) | (2u << 4);
        }
        uint32_t rd32(uint32_t off) const {
            auto it = reg.find(off);
            return it == reg.end() ? 0u : it->second;
        }
        void wr32(uint32_t off, uint32_t v) {
            ++opSeq;
            if (off == x1_smmu::kRegTlbGsync) lastGlobalSyncSeq = opSeq;
            if (off >= pages * pgSz && ((off - pages * pgSz) % pgSz) == x1_smmu::kCbSctlr && v == 0u)
                lastCbDisableSeq = opSeq;
            if (off >= x1_smmu::kRegS2crBase && off < x1_smmu::kRegS2crBase + 4u * groups) {
                const uint32_t slot = (off - x1_smmu::kRegS2crBase) / 4u;
                if (!(rd32(x1_smmu::kRegSmrBase + 4u * slot) & x1_smmu::kSmrValid) && v == 0u)
                    ++s2crOnFreeWrites;
            }
            reg[off] = v;
        }
        void udelay(uint32_t) {}
    };

    MockAppsSmmu m;
    x1_smmu::Geometry geo{};
    assert(x1_smmu::readGeometry(m, 0x00100000ULL, geo));
    assert(geo.groups == 117u && geo.banks == 74u && geo.oas == 2u);

    /* Seed fixed UEFI/USB/Audio slots 0..10 using CB[4], CB[73], CB[72] */
    auto seed = [&](uint32_t slot, uint16_t sid, uint16_t mask, uint32_t cb) {
        m.wr32(x1_smmu::kRegS2crBase + 4u * slot, cb);
        m.wr32(x1_smmu::kRegSmrBase + 4u * slot, x1_smmu::makeSmr(sid, mask));
        m.wr32(geo.cbOffset(cb) + x1_smmu::kCbSctlr, 0x00001027u);
    };
    for (uint32_t i = 0; i < 5u; ++i) seed(i, (uint16_t)(0x1C00u + i), 0u, 4u);
    seed(5u, 0x14E0u, 0u, 73u); seed(6u, 0x1400u, 0u, 73u);
    seed(7u, 0x1420u, 0u, 73u); seed(8u, 0x1460u, 0u, 73u);
    seed(9u, 0x1001u, 0x0080u, 72u); seed(10u, 0x1061u, 0u, 72u);

    /* Claim persistent CDSP Root PD compute-cb@1 (0x0C01/0x20) -> CB[71], slot 11 */
    const uint32_t rootCb = x1_smmu::findFreeBank(m, geo);
    assert(rootCb == 71u);
    m.wr32(geo.cbOffset(rootCb) + x1_smmu::kCbSctlr, 0x00001027u);
    const x1_smmu::StreamSpec rootSpec{ 0x0C01u, 0x0020u };
    x1_smmu::SavedSlot rootSlot{};
    uint32_t rootClaimed = 0u;
    assert(x1_smmu::claimStreams(m, geo, rootCb, &rootSpec, 1u, &rootSlot, rootClaimed));
    assert(rootSlot.idx == 11u);

    /* Concurrent stress: 4 CDSP UserClient threads + 1 Camera stream thread under shared smmuLock */
    std::mutex smmuLock;
    std::atomic<uint64_t> activeBankMask{ 0ULL }; /* bits for CB[0..63] not used; track CB[1..73] in bool array */
    bool bankOwned[74] = {};
    bool slotOwned[117] = {};
    for (uint32_t i = 0; i <= 11u; ++i) slotOwned[i] = true;
    bankOwned[4] = bankOwned[71] = bankOwned[72] = bankOwned[73] = true;
    (void)activeBankMask;

    const x1_smmu::StreamSpec userSpecs[4] = {
        { 0x0C02u, 0x0020u }, { 0x0C03u, 0x0020u }, { 0x0C04u, 0x0020u }, { 0x0C05u, 0x0020u }
    };
    const x1_smmu::StreamSpec camSpecs[2] = { { 0x0800u, 0x0060u }, { 0x18A0u, 0x0000u } };

    auto worker = [&](const x1_smmu::StreamSpec *specs, uint32_t nSpecs, int iters) {
        for (int it = 0; it < iters; ++it) {
            uint32_t myCb = x1_smmu::kInvalidIdx;
            x1_smmu::SavedSlot mySlots[2] = {};
            uint32_t myClaimed = 0u;
            {
                std::lock_guard<std::mutex> lk(smmuLock);
                myCb = x1_smmu::findFreeBank(m, geo);
                assert(myCb != x1_smmu::kInvalidIdx && myCb < 74u && !bankOwned[myCb]);
                bankOwned[myCb] = true;
                m.wr32(geo.cbOffset(myCb) + x1_smmu::kCbSctlr, 0x00001027u);
                assert(x1_smmu::claimStreams(m, geo, myCb, specs, nSpecs, mySlots, myClaimed));
                assert(myClaimed == nSpecs);
                for (uint32_t s = 0; s < myClaimed; ++s) {
                    assert(mySlots[s].idx < 117u && !slotOwned[mySlots[s].idx]);
                    slotOwned[mySlots[s].idx] = true;
                }
            }
            /* Yield while holding CB + SMR slots (simulating active NPU / Camera DMA) */
            std::this_thread::yield();
            {
                std::lock_guard<std::mutex> lk(smmuLock);
                /* Verify nobody clobbered our CB or SMR/S2CR while active */
                assert((m.rd32(geo.cbOffset(myCb) + x1_smmu::kCbSctlr) & 1u) == 1u);
                for (uint32_t s = 0; s < myClaimed; ++s) {
                    assert(m.rd32(x1_smmu::kRegSmrBase + 4u * mySlots[s].idx) == x1_smmu::makeSmr(specs[s].sid, specs[s].mask));
                    assert(m.rd32(x1_smmu::kRegS2crBase + 4u * mySlots[s].idx) == myCb);
                }
                m.lastGlobalSyncSeq = -1;
                m.lastCbDisableSeq = -1;
                assert(x1_smmu::releaseStreamsAndBank(m, geo.cbOffset(myCb), true, mySlots, myClaimed));
                assert(m.lastGlobalSyncSeq > 0 && m.lastCbDisableSeq > m.lastGlobalSyncSeq);
                for (uint32_t s = 0; s < myClaimed; ++s) slotOwned[mySlots[s].idx] = false;
                bankOwned[myCb] = false;
            }
        }
    };

    m.s2crOnFreeWrites = 0u;
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back(worker, &userSpecs[i], 1u, 300);
    threads.emplace_back(worker, camSpecs, 2u, 300);
    for (auto &t : threads) t.join();

    /* Zero free-slot S2CR writes, Root PD still intact, CB[70] & slot 12 completely free again */
    assert(m.s2crOnFreeWrites == 0u);
    assert(m.rd32(x1_smmu::kRegSmrBase + 4u * 11u) == x1_smmu::makeSmr(0x0C01u, 0x0020u));
    assert(m.rd32(x1_smmu::kRegS2crBase + 4u * 11u) == 71u);
    assert(x1_smmu::findFreeBank(m, geo) == 70u);
    assert(x1_smmu::findStreamSlot(m, geo, 0x0800u, 0x0060u) == 12u);

    /* Release Root PD and verify clean teardown back to CB[71]/slot 11 */
    assert(x1_smmu::releaseStreamsAndBank(m, geo.cbOffset(rootCb), true, &rootSlot, rootClaimed));
    assert(x1_smmu::findFreeBank(m, geo) == 71u);
    assert(x1_smmu::findStreamSlot(m, geo, 0x0C01u, 0x0020u) == 11u);
    printf("[OK] test_smmu_alloc_and_concurrency\n");
}

/* A camera stream holds mxc.lvl while the CDSP boots and hands over: its vote must survive, cx and nsp must be released. */
static void test_rail_votes_keep_shared_mxc() {
    const X1CdspRail cx{ 0x30000u, 8u }, mxc{ 0x300a0u, 9u }, nsp{ 0x30090u, 8u };
    std::map<uint32_t, uint32_t> drv; /* the APPS DRV: the last value written to an address wins */
    auto vote = [&](int on) {
        uint32_t a[3]{}, v[3]{};
        const unsigned n = x1_cdsp_rail_votes(on, cx, mxc, nsp, a, v);
        assert(n >= 1u && n <= 3u);
        for (unsigned i = 0; i < n; ++i) drv[a[i]] = v[i];
    };
    drv[mxc.addr] = mxc.max;
    vote(1);
    assert(drv[cx.addr] == 8u && drv[mxc.addr] == 9u && drv[nsp.addr] == 8u);
    vote(0);
    assert(drv[cx.addr] == 0u && drv[nsp.addr] == 0u);
    assert(drv[mxc.addr] == 9u);
    puts("[OK] test_rail_votes_keep_shared_mxc");
}

int main() {
    test_rail_votes_keep_shared_mxc();
    test_iova_and_pt();
    test_pack_invoke();
    test_smmu_alloc_and_concurrency();
    printf("ALL CDSP HOST TESTS PASSED!\n");
    return 0;
}

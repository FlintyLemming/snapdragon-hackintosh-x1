// SPDX-License-Identifier: MIT
// Host ASan/UBSan unit test for clean-room X1EMemlat SCMI 0x80 wire protocol.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#include "X1EMemlat.h"

namespace {

struct CapturedMsg {
    uint8_t proto;
    uint8_t msgId;
    uint32_t length;
    std::vector<uint32_t> payload;
};

struct MockCpucp {
    alignas(64) uint8_t txRegs[0x200];
    alignas(64) uint8_t shmem[0x400];
    std::vector<CapturedMsg> log;
    bool injectFail = false;
    bool rejectProto80 = false;
    uint32_t failOnParam = 0;

    void reset() {
        memset(txRegs, 0, sizeof(txRegs));
        memset(shmem, 0, sizeof(shmem));
        log.clear();
        injectFail = false;
        rejectProto80 = false;
        failOnParam = 0;
        auto *shm = reinterpret_cast<x1e_cpufreq::ScmiShmem *>(shmem);
        shm->channel_status = x1e_cpufreq::kChanFree;
    }

    void processPending() {
        auto *shm = reinterpret_cast<x1e_cpufreq::ScmiShmem *>(shmem);
        if (shm->channel_status & x1e_cpufreq::kChanFree)
            return;

        uint32_t hdr = shm->msg_header;
        uint8_t msgId = hdr & 0xffu;
        uint8_t proto = (hdr >> 10) & 0xffu;
        uint32_t len = shm->length;
        assert(len >= 4u && len <= 0x200u);
        uint32_t nWords = (len - 4u) / 4u;

        CapturedMsg cm;
        cm.proto = proto;
        cm.msgId = msgId;
        cm.length = len;
        cm.payload.resize(nWords);
        for (uint32_t i = 0; i < nWords; ++i)
            cm.payload[i] = shm->msg_payload[i];
        log.push_back(cm);

        if (proto == x1e_memlat::kProtoQcomGeneric && msgId == x1e_memlat::kMsgVersion) {
            if (rejectProto80) {
                shm->msg_payload[0] = static_cast<uint32_t>(-1); // SCMI_NOT_SUPPORTED
                shm->length = 8u;
            } else {
                shm->msg_payload[0] = 0u; // SCMI_SUCCESS
                shm->msg_payload[1] = 0x00010000u;
                shm->length = 12u;
            }
        } else if (proto == x1e_memlat::kProtoQcomGeneric && msgId == x1e_memlat::kMsgGetParam) {
            assert(nWords == 7u);
            assert(cm.payload[0] == 0u);
            assert(cm.payload[1] == x1e_memlat::kAlgoMemlatLow);
            assert(cm.payload[2] == x1e_memlat::kAlgoMemlatHigh);
            assert(cm.payload[3] == x1e_memlat::kParamGetCurFreq);
            uint32_t hw = cm.payload[4];
            uint32_t mon = cm.payload[5];
            shm->msg_payload[0] = 0u;
            if (hw == x1e_memlat::kHwDdr) shm->msg_payload[1] = 4224000u - mon * 1000u;
            else if (hw == x1e_memlat::kHwLlcc) shm->msg_payload[1] = 1066000u;
            else shm->msg_payload[1] = 1u;
            shm->length = 12u;
        } else {
            assert(proto == x1e_memlat::kProtoQcomGeneric);
            assert(nWords >= 4u);
            assert(cm.payload[0] == 0u);
            assert(cm.payload[1] == x1e_memlat::kAlgoMemlatLow);
            assert(cm.payload[2] == x1e_memlat::kAlgoMemlatHigh);
            uint32_t pid = cm.payload[3];
            if (injectFail && pid == failOnParam) {
                shm->msg_payload[0] = static_cast<uint32_t>(-2); // SCMI_INVALID_PARAMETERS
            } else {
                shm->msg_payload[0] = 0u;
            }
            shm->length = 8u;
        }
        shm->channel_status = x1e_cpufreq::kChanFree;
    }
};

static MockCpucp gMock;

static void mockDelayUs(uint32_t)
{
    gMock.processPending();
}

} // namespace

int main()
{
    // 1. Verify full Hamoa start sequence wire encoding
    gMock.reset();
    x1e_memlat::State st = {};
    uint16_t tok = 1u;
    int rc = x1e_memlat::startHamoa(gMock.txRegs, gMock.shmem, tok, mockDelayUs, st);
    assert(rc == 0);
    assert(st.protoVer == 0x10000u);
    assert(st.configured);
    assert(st.running);
    assert(st.failedStep == 0u);

    // Expected total SCMI transactions:
#ifdef X1E_BOARD_ASUS_X1407QA
    // Purwa (8-CPU / 2-cluster):
    // 1 (version) + 1 (common_ev)
    // + group 0 (DDR): 1 (mem_grp) + 1 (grp_ev) + 3 monitors * 6 msgs = 20
    // + group 1 (LLCC): 1 + 1 + 2 * 6 = 14
    // + group 2 (DDR_QOS): 1 + 1 + 2 * 6 = 14
    // + 1 (sample_ms) + 1 (legacy_method) + 1 (start_timer) = 3
    // Total = 2 + 20 + 14 + 14 + 3 = 53 (txCount excludes version -> 52)
    static_assert(x1e_memlat::kAllCpuMask == 0x0ffu, "Purwa 8-CPU mask");
    static_assert(x1e_memlat::kDdrMonCount == 3u, "Purwa DDR monitor count");
    static_assert(x1e_memlat::kLlccMonCount == 2u, "Purwa LLCC monitor count");
    static_assert(x1e_memlat::kDdrQosMonCount == 2u, "Purwa DDR_QOS monitor count");
    assert(gMock.log.size() == 53u);
    assert(st.txCount == 52u);
#else
    // Hamoa (12-CPU / 3-cluster):
    // 1 (version) + 1 (common_ev)
    // + group 0 (DDR): 1 (mem_grp) + 1 (grp_ev) + 4 monitors * 6 msgs = 26
    // + group 1 (LLCC): 1 + 1 + 3 * 6 = 20
    // + group 2 (DDR_QOS): 1 + 1 + 3 * 6 = 20
    // + 1 (sample_ms) + 1 (legacy_method) + 1 (start_timer) = 3
    // Total = 2 + 26 + 20 + 20 + 3 = 71 (txCount excludes version -> 70)
    static_assert(x1e_memlat::kAllCpuMask == 0xfffu, "Hamoa 12-CPU mask");
    static_assert(x1e_memlat::kDdrMonCount == 4u, "Hamoa DDR monitor count");
    static_assert(x1e_memlat::kLlccMonCount == 3u, "Hamoa LLCC monitor count");
    static_assert(x1e_memlat::kDdrQosMonCount == 3u, "Hamoa DDR_QOS monitor count");
    assert(gMock.log.size() == 71u);
    assert(st.txCount == 70u);
#endif

    // Verify msg[0]: VERSION
    assert(gMock.log[0].proto == 0x80u && gMock.log[0].msgId == 0x00u && gMock.log[0].length == 4u);

    // Verify msg[1]: COMMON_EV_MAP (param 18, 16B hdr + 28B payload = 44B -> length 48)
    assert(gMock.log[1].msgId == 0x10u);
    assert(gMock.log[1].length == 4u + 16u + 28u);
    assert(gMock.log[1].payload[3] == 18u);
    assert(gMock.log[1].payload[4] == 5u);
    assert(gMock.log[1].payload[5] == 0xffu);
    assert(gMock.log[1].payload[6] == 0x2u && gMock.log[1].payload[10] == 0x3u);

    // Verify msg[2]: DDR SET_MEM_GROUP (param 16, 16B hdr + 36B payload = 52B -> length 56)
    assert(gMock.log[2].length == 4u + 16u + 36u);
    assert(gMock.log[2].payload[3] == 16u);
    assert(gMock.log[2].payload[4] == x1e_memlat::kAllCpuMask);
    assert(gMock.log[2].payload[5] == 0u); // DDR hwType

    // Verify msg[4]: DDR mon_0 SET_MONITOR (param 17, 36B payload)
    assert(gMock.log[4].length == 4u + 16u + 36u);
    assert(gMock.log[4].payload[3] == 17u);
    assert(gMock.log[4].payload[4] == 0x00fu); // cluster 0 cpumask
    assert(gMock.log[4].payload[5] == 0u);     // hwType DDR
    assert(gMock.log[4].payload[6] == 0u);     // monType 0 (ipmCeil != 0)
    assert(gMock.log[4].payload[7] == 0u);     // monIdx 0
    char monName[21] = {};
    memcpy(monName, &gMock.log[4].payload[8], 20);
    assert(strcmp(monName, "mon_0") == 0);

    // Verify msg[7]: DDR mon_0 SET_FREQ_MAP (param 32, 16B hdr + 52B payload = 68B -> length 72)
    assert(gMock.log[7].length == 4u + 16u + 52u);
    assert(gMock.log[7].payload[3] == 32u);
    assert(gMock.log[7].payload[4] == 0u); // hwType DDR
    assert(gMock.log[7].payload[5] == 0u); // monIdx 0
    assert(gMock.log[7].payload[6] == 6u); // 6 rows
    assert(gMock.log[7].payload[7] == ((547u << 16) | 999u));
#ifdef X1E_BOARD_ASUS_X1407QA
    assert(gMock.log[7].payload[12] == ((4224u << 16) | 2957u));
#else
    assert(gMock.log[7].payload[12] == ((4224u << 16) | 3860u));
#endif
    assert(gMock.log[7].payload[13] == 0u);

    // Verify DDR passive all-CPU monitor (ipmCeil=0 -> monType=1)
    const size_t passiveIdx = 4u + (x1e_memlat::kDdrMonCount - 1u) * 6u;
    assert(gMock.log[passiveIdx].payload[3] == 17u);
    assert(gMock.log[passiveIdx].payload[4] == x1e_memlat::kAllCpuMask);
    assert(gMock.log[passiveIdx].payload[6] == 1u); // monType == 1!
    assert(gMock.log[passiveIdx].payload[7] == x1e_memlat::kDdrMonCount - 1u);

    // Verify last 3 messages: sample_ms (31), legacy (39), start_timer (0x12 / param 36)
    const size_t n = gMock.log.size();
    assert(gMock.log[n - 3u].msgId == 0x10u && gMock.log[n - 3u].payload[3] == 31u && gMock.log[n - 3u].payload[4] == 4u);
    assert(gMock.log[n - 2u].msgId == 0x10u && gMock.log[n - 2u].payload[3] == 39u && gMock.log[n - 2u].payload[4] == 1u);
    assert(gMock.log[n - 1u].msgId == 0x12u && gMock.log[n - 1u].payload[3] == 36u && gMock.log[n - 1u].length == 20u);

    // 2. Verify GET_PARAM cur freq queries
    int qrc = x1e_memlat::queryAllCurFreqs(gMock.txRegs, gMock.shmem, tok, mockDelayUs, st);
    assert(qrc == 0);
    assert(st.ddrKhz[0] == 4224000u && st.ddrKhz[x1e_memlat::kDdrMonCount - 1u] == 4224000u - (x1e_memlat::kDdrMonCount - 1u) * 1000u);
#ifdef X1E_BOARD_ASUS_X1407QA
    assert(st.ddrKhz[3] == 0u && st.llccKhz[2] == 0u && st.qosVal[2] == 0u);
#endif
    assert(st.llccKhz[0] == 1066000u && st.qosVal[0] == 1u);

    // 3. Verify STOP_ACTIVITY and idempotent re-START (only START_TIMER, no duplicate SET_MEM_GROUP)
    int src = x1e_memlat::stopHamoa(gMock.txRegs, gMock.shmem, tok, mockDelayUs, st);
    assert(src == 0);
    assert(!st.running);
    assert(st.configured);
    assert(gMock.log.back().msgId == 0x13u && gMock.log.back().payload[3] == 37u && gMock.log.back().length == 20u);

    size_t beforeRestart = gMock.log.size();
    int rrc = x1e_memlat::startHamoa(gMock.txRegs, gMock.shmem, tok, mockDelayUs, st);
    assert(rrc == 0);
    assert(st.running);
    assert(gMock.log.size() == beforeRestart + 1u);
    assert(gMock.log.back().msgId == 0x12u && gMock.log.back().payload[3] == 36u && gMock.log.back().length == 20u);

    // 4. Verify error handling stops cleanly and records failedParam
    gMock.reset();
    gMock.injectFail = true;
    gMock.failOnParam = x1e_memlat::kParamSetFreqMap;
    x1e_memlat::State stErr = {};
    int erc = x1e_memlat::startHamoa(gMock.txRegs, gMock.shmem, tok, mockDelayUs, stErr);
    assert(erc == -6);
    assert(stErr.lastScmiStatus == -2);
    assert(stErr.failedParam == x1e_memlat::kParamSetFreqMap);
    assert(!stErr.running);

    // 5. Verify fail-safe early exit when CPUCP rejects SCMI proto 0x80 (e.g. Purwa without 0x80)
    gMock.reset();
    gMock.rejectProto80 = true;
    x1e_memlat::State stRej = {};
    int prc = x1e_memlat::startHamoa(gMock.txRegs, gMock.shmem, tok, mockDelayUs, stRej);
    assert(prc != 0);
    assert(stRej.failedStep == 1u);
    assert(stRej.verScmiStatus == -1);
    assert(stRej.protoVer == 0u);
    assert(!stRej.configured && !stRej.running);
    assert(gMock.log.size() == 1u); // sent ONLY VERSION, aborted immediately!

#ifdef X1E_BOARD_ASUS_X1407QA
    printf("test_memlat (X1E_BOARD_ASUS_X1407QA=1): PASS (53 wire msgs verified, query/stop/error/proto80-reject OK)\n");
#else
    printf("test_memlat (lenovo-83ed): PASS (71 wire msgs verified, query/stop/error/proto80-reject OK)\n");
#endif
    return 0;
}

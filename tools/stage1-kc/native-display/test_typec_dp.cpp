/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "X1ETypecDp.h"

namespace {

void fillEdidChecksum(uint8_t edid[128])
{
    uint32_t sum = 0u;
    for (uint32_t i = 0; i < 127u; ++i) sum += edid[i];
    edid[127] = static_cast<uint8_t>((256u - (sum & 0xFFu)) & 0xFFu);
}

void writeDtd(uint8_t *d, uint32_t pclk10k, uint16_t ha, uint16_t hb, uint16_t va, uint16_t vb)
{
    d[0] = static_cast<uint8_t>(pclk10k & 0xFFu);
    d[1] = static_cast<uint8_t>((pclk10k >> 8) & 0xFFu);
    d[2] = static_cast<uint8_t>(ha & 0xFFu);
    d[3] = static_cast<uint8_t>(hb & 0xFFu);
    d[4] = static_cast<uint8_t>((((ha >> 8) & 0x0Fu) << 4) | ((hb >> 8) & 0x0Fu));
    d[5] = static_cast<uint8_t>(va & 0xFFu);
    d[6] = static_cast<uint8_t>(vb & 0xFFu);
    d[7] = static_cast<uint8_t>((((va >> 8) & 0x0Fu) << 4) | ((vb >> 8) & 0x0Fu));
}

void writeNameDesc(uint8_t *d, const char *name)
{
    memset(d, 0, 18u);
    d[3] = 0xFCu;
    const size_t n = strlen(name);
    for (size_t i = 0; i < 13u; ++i) {
        if (i < n) d[5u + i] = static_cast<uint8_t>(name[i]);
        else if (i == n) d[5u + i] = '\n';
        else d[5u + i] = ' ';
    }
}

void testPs8830Encode()
{
    uint8_t regs[3] = {};

    /* Live Yoga Slim 7x Port 0 CYSBC5A observation: p0(v=1,o=0,m=2,pin=3,hpd=1,svid=0xff01) */
    x1e_typec_dp::ps8830Encode(0u, 2u, 3u, 0xFF01u, true, regs);
    assert(regs[0] == 0x01u && regs[1] == 0x87u && regs[2] == 0x00u);

    /* Flipped Pin E (4-lane DP) */
    x1e_typec_dp::ps8830Encode(1u, 2u, 5u, 0xFF01u, true, regs);
    assert(regs[0] == 0x03u && regs[1] == 0x87u && regs[2] == 0x00u);

    /* Pin D (2-lane DP + USB3), normal & flipped */
    x1e_typec_dp::ps8830Encode(0u, 2u, 4u, 0xFF01u, true, regs);
    assert(regs[0] == 0x21u && regs[1] == 0x87u && regs[2] == 0x00u);
    x1e_typec_dp::ps8830Encode(1u, 2u, 6u, 0xFF01u, true, regs);
    assert(regs[0] == 0x23u && regs[1] == 0x87u && regs[2] == 0x00u);

    /* Pure USB3 */
    x1e_typec_dp::ps8830Encode(0u, 1u, 0u, 0xFF00u, false, regs);
    assert(regs[0] == 0x21u && regs[1] == 0x00u && regs[2] == 0x00u);
    x1e_typec_dp::ps8830Encode(1u, 1u, 0u, 0xFF00u, false, regs);
    assert(regs[0] == 0x23u && regs[1] == 0x00u && regs[2] == 0x00u);

    /* USB4 */
    x1e_typec_dp::ps8830Encode(0u, 3u, 0u, 0x0000u, false, regs);
    assert(regs[0] == 0x05u && regs[1] == 0x00u && regs[2] == 0x80u);

    /* Disconnected */
    x1e_typec_dp::ps8830Encode(0u, 0u, 0u, 0x0000u, false, regs);
    assert(regs[0] == 0x00u && regs[1] == 0x00u && regs[2] == 0x00u);
}

void testEdidParser()
{
    uint8_t edid[128] = {};
    const uint8_t hdr[8] = {0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u};
    memcpy(edid, hdr, 8u);
    /* Mfg = "LEN" -> L=12(01100), E=5(00101), N=14(01110) => 0x30AE */
    edid[8] = 0x30u;
    edid[9] = 0xAEu;
    edid[10] = 0x34u;
    edid[11] = 0x12u;

    /* 3840x2160@60: pclk=533250kHz (53325), hActive=3840, hBlank=160, vActive=2160, vBlank=62 */
    writeDtd(edid + 54u, 53325u, 3840u, 160u, 2160u, 62u);
    writeNameDesc(edid + 72u, "CYSBC5A");
    fillEdidChecksum(edid);

    x1e_typec_dp::EdidSummary es{};
    assert(x1e_typec_dp::parseEdidBlock0(edid, es));
    assert(es.valid);
    assert(strcmp(es.mfg, "LEN") == 0);
    assert(es.product == 0x1234u);
    assert(es.pixelClkKhz == 533250u);
    assert(es.hActive == 3840u && es.vActive == 2160u);
    assert(es.refreshMilliHz >= 59900u && es.refreshMilliHz <= 60100u);
    assert(strcmp(es.monitorName, "CYSBC5A") == 0);

    /* Corrupt checksum must fail */
    edid[127] ^= 1u;
    assert(!x1e_typec_dp::parseEdidBlock0(edid, es));
    edid[127] ^= 1u;

    /* Corrupt header must fail */
    edid[0] = 0x01u;
    assert(!x1e_typec_dp::parseEdidBlock0(edid, es));
}

void testAuxHeaders()
{
    uint8_t h[4] = {};
    assert(x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxI2cWrMot, 0x50u, 1u, h));
    /* Qualcomm AUX header: byte0 = bit4 R/W | addr[19:16]; MOT/native come from TRANS_CTRL */
    assert(h[0] == 0x00u && h[1] == 0x00u && h[2] == 0x50u && h[3] == 0x00u);
    assert(x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxI2cRd, 0x50u, 16u, h));
    assert(h[0] == 0x10u && h[1] == 0x00u && h[2] == 0x50u && h[3] == 0x0Fu);
    assert(x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxNativeRd, 0x00720u, 8u, h));
    assert(h[0] == 0x10u && h[1] == 0x07u && h[2] == 0x20u && h[3] == 0x07u);
    assert(x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxNativeWr, 0x30102u, 2u, h));
    assert(h[0] == 0x03u && h[1] == 0x01u && h[2] == 0x02u && h[3] == 0x01u);
    assert(!x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxI2cWrMot, 0x50u, 0u, h));

    using namespace x1e_typec_dp;
    assert(auxTransCtrlFor(kAuxNativeRd) == 0x200u);
    assert(auxTransCtrlFor(kAuxNativeWr) == 0x200u);
    assert(auxTransCtrlFor(kAuxI2cWrMot) == 0xF00u); /* I2C|GO|NO_SEND_ADDR|NO_SEND_STOP */
    assert(auxTransCtrlFor(kAuxI2cRd) == 0x700u);    /* I2C|GO|NO_SEND_ADDR, STOP at end */
    assert(!x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxI2cRd, 0x80u, 1u, h));
    assert(!x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxNativeRd, 0u, 0u, h));
    assert(!x1e_typec_dp::buildAuxHeader(x1e_typec_dp::kAuxNativeRd, 0u, 17u, h));
}


/* Minimal model of the DP controller AUX block: records header/payload words
 * and TRANS_CTRL values, answers with AUX_DONE and serves EDID bytes from an
 * internal pointer that the WRITE+MOT offset sets. */
struct MockAux {
    uint32_t auxCtrl = 0u, timeout = 0u, limits = 0u, intr = 0u, trans = 0u;
    uint8_t  fifo[32] = {};
    uint32_t fifoLen = 0u, rdIdx = 0u;
    uint8_t  edid[256] = {};
    uint32_t edidPtr = 0u;
    uint32_t goLog[64] = {};
    uint32_t goCount = 0u;
    uint32_t phyClearWrites = 0u;
    bool     nackI2c = false;
    uint8_t  reply[17] = {};
};

uint32_t auxRd(void *c, uint32_t off)
{
    auto *m = static_cast<MockAux *>(c);
    using namespace x1e_typec_dp;
    if (off == kDpAuxCtrl) return m->auxCtrl;
    if (off == kDpAhbIntrStatus) return m->intr;
    if (off == kDpAuxTransCtrl) return m->trans;
    if (off == kDpAuxData) return uint32_t(m->reply[m->rdIdx < 17u ? m->rdIdx++ : 16u]) << 8;
    return 0u;
}

void auxWr(void *c, uint32_t off, uint32_t v)
{
    auto *m = static_cast<MockAux *>(c);
    using namespace x1e_typec_dp;
    if (off == kDpAuxCtrl) { m->auxCtrl = v; return; }
    if (off == kDpAuxTimeoutCount) { m->timeout = v; return; }
    if (off == kDpAuxLimits) { m->limits = v; return; }
    if (off == kDpPhyAuxIntrClear) { ++m->phyClearWrites; return; }
    if (off == kDpAhbIntrStatus) { m->intr &= ~((v >> 1) & kDpIntrAny); return; }
    if (off == kDpAuxData) {
        if (v & kDpAuxDataRead) { m->rdIdx = 0u; return; }
        if (v & kDpAuxDataIdxWr) m->fifoLen = 0u;
        if (m->fifoLen < sizeof(m->fifo)) m->fifo[m->fifoLen++] = uint8_t((v >> 8) & 0xFFu);
        return;
    }
    if (off == kDpAuxTransCtrl) {
        m->trans = v;
        if (!(v & kDpAuxTransGo)) return;
        assert(m->goCount < 64u);
        m->goLog[m->goCount++] = v;
        /* Contract checks: AUX was initialised, I2C goes with NO_SEND_ADDR */
        assert(m->timeout == 0xFFFFu && m->limits == 0xFFFFu && (m->auxCtrl & 1u));
        const bool rd = (m->fifo[0] & 0x10u) != 0u;
        const uint32_t len = uint32_t(m->fifo[3]) + 1u;
        if (v & kDpAuxTransI2c) {
            assert(v & kDpAuxTransNoSendAddr);
            assert(((v & kDpAuxTransNoSendStop) != 0u) == !rd);
            assert(m->fifo[2] == 0x50u && (m->fifo[0] & 0xEFu) == 0u);
            if (m->nackI2c) { m->intr |= kDpIntrAuxDone | kDpIntrI2cNack; return; }
            if (!rd) {
                assert(m->fifoLen == 5u && len == 1u);
                m->edidPtr = m->fifo[4];
            } else {
                m->reply[0] = 0x00u; /* reply cmd byte (discarded) */
                for (uint32_t i = 0; i < len; ++i) m->reply[1u + i] = m->edid[(m->edidPtr + i) & 0xFFu];
                m->edidPtr += len;
            }
        } else {
            assert(rd && m->fifo[0] == 0x10u && m->fifo[1] == 0u && m->fifo[2] == 0u);
            m->reply[0] = 0x00u;
            const uint8_t dpcd[4] = {0x12u, 0x14u, 0xC4u, 0x01u};
            for (uint32_t i = 0; i < len; ++i) m->reply[1u + i] = (i < 4u) ? dpcd[i] : 0u;
        }
        m->intr |= kDpIntrAuxDone;
    }
}

void auxDelay(void *, uint32_t) {}

void testAuxEdidMock()
{
    using namespace x1e_typec_dp;
    MockAux m{};
    /* Build a valid EDID block 0 */
    const uint8_t hdr[8] = {0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u};
    memcpy(m.edid, hdr, 8u);
    m.edid[8] = 0x30u; m.edid[9] = 0xAEu;
    writeDtd(m.edid + 54u, 14850u, 1920u, 280u, 1080u, 45u);
    writeNameDesc(m.edid + 72u, "CYSBC5A");
    fillEdidChecksum(m.edid);

    MmioOps io{&m, auxRd, auxWr, auxDelay};
    dpAuxInit(io);
    assert(m.timeout == 0xFFFFu && m.limits == 0xFFFFu && (m.auxCtrl & 3u) == 1u);
    assert(m.phyClearWrites == 3u);

    uint8_t dpcd[16] = {};
    assert(dpAuxTransfer(io, kAuxNativeRd, 0u, dpcd, 16u, false) == 0);
    assert(dpcd[0] == 0x12u && dpcd[1] == 0x14u && dpcd[2] == 0xC4u && dpcd[3] == 0x01u);
    assert(m.goLog[0] == 0x200u);

    uint8_t out[128] = {};
    m.goCount = 0u;
    assert(dpAuxReadEdidBlock(io, 0u, out, nullptr, nullptr) == 0);
    assert(memcmp(out, m.edid, 128u) == 0);
    assert(m.goCount == 16u);
    for (uint32_t i = 0; i < 16u; i += 2u) {
        assert(m.goLog[i] == 0xF00u);
        assert(m.goLog[i + 1u] == 0x700u);
    }
    EdidSummary es{};
    assert(parseEdidBlock0(out, es) && es.hActive == 1920u && strcmp(es.monitorName, "CYSBC5A") == 0);

    /* I2C NACK must fail fast (no 7x retry loop) */
    m.nackI2c = true;
    m.goCount = 0u;
    uint32_t pos = 99u;
    assert(dpAuxReadEdidBlock(io, 0u, out, nullptr, &pos) == -6);
    assert(m.goCount == 1u && pos == 0u);

    /* Mismatched isI2c flag is rejected */
    assert(dpAuxTransfer(io, kAuxI2cRd, 0x50u, out, 16u, false) == -22);
}

/* ---- 5.41: PHY bring-up + link training against a simulated PHY and sink ---- */
struct MockPhy {
    uint32_t regs[0x4000 / 4] = {};
    uint32_t writes = 0u;
    bool     lockFail = false;
};
uint32_t phyRd(void *c, uint32_t off)
{
    auto *m = static_cast<MockPhy *>(c);
    using namespace x1e_typec_dp;
    if (!m->lockFail) {
        if (off == kQmpDpSerdesOff + kQmpComCReadyStatus) return 1u;
        if (off == kQmpDpSerdesOff + kQmpComCmnStatus) return 3u;
        if (off == kQmpDpPhyOff + kQmpDpPhyStatus) return 3u;
    }
    return m->regs[off >> 2];
}
void phyWr(void *c, uint32_t off, uint32_t v) { auto *m = static_cast<MockPhy *>(c); m->regs[off >> 2] = v; ++m->writes; }

struct MockSink {
    uint8_t  dpcd[0x800] = {};
    uint32_t regs[0x800 / 4] = {};
    uint8_t  fifo[32] = {};
    uint32_t fifoLen = 0u, rdIdx = 0u;
    uint8_t  reply[17] = {};
    uint32_t intr = 0u;
    int      eqAdjustsNeeded = 1;
    bool     neverReady = false;
};
void sinkEval(MockSink &m)
{
    const uint8_t pat = m.dpcd[0x102] & 0x0Fu;
    const uint8_t v = m.dpcd[0x103] & 3u;
    uint8_t laneSt = 0u, adj = 0u;
    if (pat == 1u) {
        laneSt = (v >= 1u) ? 0x1u : 0x0u;
        adj = 0x1u; /* request swing level 1 */
    } else if (pat == 2u || pat == 3u) {
        if (m.eqAdjustsNeeded > 0) { laneSt = 0x1u; adj = 0x1u | (1u << 2); }
        else laneSt = 0x7u;
    }
    const uint8_t pair = static_cast<uint8_t>(laneSt | (laneSt << 4));
    m.dpcd[0x202] = pair; m.dpcd[0x203] = pair;
    m.dpcd[0x204] = (laneSt == 0x7u) ? 0x01u : 0x00u;
    m.dpcd[0x206] = static_cast<uint8_t>(adj | (adj << 4)); m.dpcd[0x207] = m.dpcd[0x206];
}
uint32_t sinkRd(void *c, uint32_t off)
{
    auto *m = static_cast<MockSink *>(c);
    using namespace x1e_typec_dp;
    if (off == kDpAhbIntrStatus) return m->intr;
    if (off == kDpAuxData) return uint32_t(m->reply[m->rdIdx < 17u ? m->rdIdx++ : 16u]) << 8;
    if (off == kDpMainlinkReady) return m->neverReady ? 0u : (m->regs[kDpStateCtrl >> 2] << 3);
    return (off < 0x800u) ? m->regs[off >> 2] : 0u;
}
void sinkWr(void *c, uint32_t off, uint32_t v)
{
    auto *m = static_cast<MockSink *>(c);
    using namespace x1e_typec_dp;
    if (off == kDpAhbIntrStatus) { m->intr &= ~((v >> 1) & kDpIntrAny); return; }
    if (off == kDpAuxData) {
        if (v & kDpAuxDataRead) { m->rdIdx = 0u; return; }
        if (v & kDpAuxDataIdxWr) m->fifoLen = 0u;
        if (m->fifoLen < sizeof(m->fifo)) m->fifo[m->fifoLen++] = uint8_t((v >> 8) & 0xFFu);
        return;
    }
    if (off < 0x800u) m->regs[off >> 2] = v;
    if (off == kDpAuxTransCtrl && (v & kDpAuxTransGo)) {
        assert(!(v & kDpAuxTransI2c));
        const uint32_t addr = (uint32_t(m->fifo[0] & 0xFu) << 16) | (uint32_t(m->fifo[1]) << 8) | m->fifo[2];
        const uint32_t len = uint32_t(m->fifo[3]) + 1u;
        assert(addr + len <= sizeof(m->dpcd));
        if (m->fifo[0] & 0x10u) {
            m->reply[0] = 0u;
            for (uint32_t i = 0; i < len; ++i) m->reply[1u + i] = m->dpcd[addr + i];
        } else {
            assert(m->fifoLen == 4u + len);
            for (uint32_t i = 0; i < len; ++i) m->dpcd[addr + i] = m->fifo[4u + i];
            if (addr <= 0x103u && addr + len > 0x103u && (m->dpcd[0x102] & 0xFu) >= 2u && m->eqAdjustsNeeded > 0 &&
                (m->dpcd[0x103] & 0x18u))
                --m->eqAdjustsNeeded; /* host applied the requested pre-emphasis */
            sinkEval(*m);
        }
        m->intr |= kDpIntrAuxDone;
    }
}

void testPhyAndLinkTrain()
{
    using namespace x1e_typec_dp;
    DpRate r{};
    assert(dpRateFor(5400u, r) && r.bwCode == 0x14u && r.vcoDiv == 2u && r.vcoDivKhz == 1350000u);
    assert(!dpRateFor(8100u, r));

    /* PHY power-on writes the x1e tables and the 4-lane/normal mode values */
    MockPhy ph{};
    MmioOps pio{&ph, phyRd, phyWr, auxDelay};
    assert(dpRateFor(5400u, r));
    PhyBringUp pb = qmpDpPhyPowerOn(pio, r, 4u, false);
    assert(pb.err == kPhyErrNone);
    assert(ph.regs[(kQmpDpSerdesOff + 0x03Cu) >> 2] == 0x01u);   /* HBR2 table applied */
    assert(ph.regs[(kQmpDpSerdesOff + 0x17Cu) >> 2] == 0x15u);   /* common table */
    assert(ph.regs[(kQmpTxaOff + 0x0B0u) >> 2] == 0x40u && ph.regs[(kQmpTxbOff + 0x0B0u) >> 2] == 0x40u);
    assert(ph.regs[(kQmpDpPhyOff + kQmpDpPhyPdCtl) >> 2] == 0x7Du);
    assert(ph.regs[(kQmpDpPhyOff + kQmpDpPhyMode) >> 2] == 0x5Cu);
    assert(ph.regs[(kQmpDpPhyOff + kQmpDpPhyVcoDiv) >> 2] == 0x02u);
    assert(ph.regs[(kQmpDpPhyOff + kQmpDpPhyCfg) >> 2] == 0x19u);
    assert(ph.regs[(kQmpTxaOff + kQmpTxTransceiverBiasEn) >> 2] == 0x3Fu);
    assert(ph.regs[(kQmpTxbOff + kQmpTxHighzDrvrEn) >> 2] == 0x10u);
    assert(ph.regs[(kQmpTxaOff + kQmpTxPolInv) >> 2] == 0x0Au);
    MockPhy bad{}; bad.lockFail = true;
    MmioOps bio{&bad, phyRd, phyWr, auxDelay};
    assert(qmpDpPhyPowerOn(bio, r, 4u, false).err == kPhyErrCReady);

    /* Swing tables: HBR2 uses the v5 table, HBR the v6 table, MUX_EN (0x20) always set */
    assert(qmpDpSetSwing(pio, 5400u, 1u, 1u));
    assert(ph.regs[(kQmpTxaOff + kQmpTxDrvLvl) >> 2] == (0x39u | 0x20u));
    assert(ph.regs[(kQmpTxbOff + kQmpTxEmpPost1Lvl) >> 2] == (0x2Eu | 0x20u));
    assert(qmpDpSetSwing(pio, 2700u, 0u, 0u) && ph.regs[(kQmpTxaOff + kQmpTxDrvLvl) >> 2] == 0x27u);
    assert(!qmpDpSetSwing(pio, 5400u, 2u, 2u));

    /* Pixel M/N: 267.8 MHz from 1350 MHz -> exact 1339/6750 */
    uint32_t m = 0, n = 0;
    assert(rcgComputeMn(1350000u, 267800u, m, n) && m == 1339u && n == 6750u);
    assert(rcgComputeMn(1350000u, 148500u, m, n) && m == 11u && n == 100u);
    assert(rcgComputeMn(810000u, 154000u, m, n) && uint64_t(810000u) * m / n == 154000u);
    assert(!rcgComputeMn(1350000u, 0u, m, n));

    /* Full training: CR needs swing 1, EQ needs one pre-emphasis adjustment */
    const uint8_t caps[16] = {0x12u, 0x14u, 0xC4u, 0x01u};
    MockSink sk{};
    MmioOps dio{&sk, sinkRd, sinkWr, auxDelay};
    dpAuxInit(dio);
    LinkTrainResult lt = dpLinkTrain(dio, pio, r, 4u, caps);
    assert(lt.rc == 0 && lt.stage == 3);
    assert(lt.crLoops == 2u && lt.eqLoops == 2u && lt.tps == 3u);
    assert(sk.dpcd[0x100] == 0x14u && sk.dpcd[0x101] == 0x84u && sk.dpcd[0x107] == 0x10u && sk.dpcd[0x108] == 0x01u);
    assert(sk.dpcd[0x102] == 0x00u);
    assert(sk.regs[kDpConfigurationCtrl >> 2] == 0x4077u);
    assert(sk.regs[kDpLaneMapping >> 2] == 0xE4u);
    assert((sk.regs[kDpMainlinkCtrl >> 2] & 3u) == 1u);
    assert(sk.regs[kDpStateCtrl >> 2] == 0u);
    assert(lt.status[0] == 0x77u && lt.status[1] == 0x77u && (lt.status[2] & 1u));

    /* Controller never reports pattern ready -> -110 at CR stage */
    MockSink nr{}; nr.neverReady = true;
    MmioOps nio{&nr, sinkRd, sinkWr, auxDelay};
    dpAuxInit(nio);
    lt = dpLinkTrain(nio, pio, r, 4u, caps);
    assert(lt.rc == -110 && lt.stage == 1);
}

struct MockGeniState {
    uint32_t fwRev = (3u << 8);
    uint32_t dmaEn = 0u;
    uint32_t status = 0u;
    uint32_t irqEn = 0x55u;
    uint32_t irqStatus = 1u; /* DONE */
    uint32_t rxFifoStatus = 1u;
    uint32_t rxWord = 0x008701u;
    uint32_t lastTxLen = 0u;
    uint32_t lastRxLen = 0u;
    uint32_t lastCmd = 0u;
};

uint32_t mockGeniRd(void *c, uint32_t off)
{
    auto *m = static_cast<MockGeniState *>(c);
    switch (off) {
    case x1e_typec_dp::kGeniFwRevisionRo: return m->fwRev;
    case x1e_typec_dp::kGeniDmaModeEn:    return m->dmaEn;
    case x1e_typec_dp::kGeniStatus:       return m->status;
    case x1e_typec_dp::kGeniMIrqEn:       return m->irqEn;
    case x1e_typec_dp::kGeniMIrqStatus:   return m->irqStatus;
    case x1e_typec_dp::kGeniRxFifoStatus: return m->rxFifoStatus;
    case x1e_typec_dp::kGeniRxFifo:       m->rxFifoStatus = 0u; return m->rxWord;
    default: return 0u;
    }
}

void mockGeniWr(void *c, uint32_t off, uint32_t val)
{
    auto *m = static_cast<MockGeniState *>(c);
    if (off == x1e_typec_dp::kGeniMIrqEn) m->irqEn = val;
    else if (off == x1e_typec_dp::kGeniTxTransLen) m->lastTxLen = val;
    else if (off == x1e_typec_dp::kGeniRxTransLen) m->lastRxLen = val;
    else if (off == x1e_typec_dp::kGeniMCmd0) m->lastCmd = val;
}

void mockDelayUs(void *, uint32_t) {}

void testGeniI2cMock()
{
    MockGeniState st{};
    x1e_typec_dp::MmioOps io{&st, mockGeniRd, mockGeniWr, mockDelayUs};
    uint8_t tx = 0x00u;
    uint8_t rx[3] = {};
    assert(x1e_typec_dp::geniI2cXfer(io, 0x08u, &tx, 1u, rx, 3u) == 0);
    assert(st.lastTxLen == 1u && st.lastRxLen == 3u);
    assert(rx[0] == 0x01u && rx[1] == 0x87u && rx[2] == 0x00u);
    assert(st.irqEn == 0x55u);
}

void testClockAndGdscOffsets()
{
    static_assert(x1e_typec_dp::kGccPhysSize == 0x200000ULL, "GCC size mismatch");
    static_assert(x1e_typec_dp::kDispCcPhysSize == 0x20000ULL, "DISP_CC size mismatch");
    static_assert(x1e_typec_dp::kGccQup1MAhbCbcr == 0x23150u, "QUP1 M AHB offset mismatch");
    static_assert(x1e_typec_dp::kGccQup1SAhbCbcr == 0x23154u, "QUP1 S AHB offset mismatch");
    static_assert(x1e_typec_dp::kGccQup1MAhbEnBit == (1u << 20), "QUP1 M AHB bit mismatch");
    static_assert(x1e_typec_dp::kGccQup1SAhbEnBit == (1u << 21), "QUP1 S AHB bit mismatch");
    static_assert(x1e_typec_dp::kGccDispAhbCbcr == 0x27004u, "GCC DISP AHB offset mismatch");
    static_assert(x1e_typec_dp::kGccUsb3PrimGdscr == 0x39004u, "USB30 PRIM GDSCR offset mismatch");
    static_assert(x1e_typec_dp::kGccUsb3PhyPrimBcr == 0x50000u, "USB3 PHY PRIM BCR mismatch");
    static_assert(x1e_typec_dp::kGccUsb4Dp0PhyPrimBcr == 0x50010u, "USB4 DP0 PHY PRIM BCR mismatch");
    static_assert(x1e_typec_dp::kDispCcMdssGdscr == 0x9000u, "MDSS GDSCR offset mismatch");
    static_assert(x1e_typec_dp::kDispCcNonGdscAhbCbcr == 0xC004u, "DISP_CC NON_GDSC AHB offset mismatch");

    assert(x1e_typec_dp::kGccQup1MAhbCbcr == 0x23150u);
    assert(x1e_typec_dp::kGccQup1SAhbCbcr == 0x23154u);
    assert(x1e_typec_dp::kGccDispAhbCbcr == 0x27004u);
    assert(x1e_typec_dp::kGccUsb3PrimGdscr == 0x39004u);
    assert(x1e_typec_dp::kGccUsb3PhyPrimBcr == 0x50000u);
    assert(x1e_typec_dp::kGccUsb4Dp0PhyPrimBcr == 0x50010u);
    assert(x1e_typec_dp::kDispCcMdssGdscr == 0x9000u);
    assert(x1e_typec_dp::kDispCcPhysSize == 0x20000ULL);
    static_assert(x1e_typec_dp::kQmpComPhyModeCtrl == 0x0000u, "COM PHY_MODE_CTRL mismatch");
    static_assert(x1e_typec_dp::kQmpComSwReset == 0x0004u, "COM SW_RESET mismatch");
    static_assert(x1e_typec_dp::kQmpComPowerDownCtrl == 0x0008u, "COM POWER_DOWN_CTRL mismatch");
    static_assert(x1e_typec_dp::kQmpComSwiCtrl == 0x000Cu, "COM SWI_CTRL mismatch");
    static_assert(x1e_typec_dp::kQmpComTypecCtrl == 0x0010u, "COM TYPEC_CTRL mismatch");
    static_assert(x1e_typec_dp::kQmpComResetOvrdCtrl == 0x001Cu, "COM RESET_OVRD_CTRL mismatch");
}

struct MockQmpComState {
    uint32_t regs[8] = {0x01u, 0x01u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u};
    uint32_t wrOff[16] = {};
    uint32_t wrVal[16] = {};
    uint32_t wrCnt = 0u;
};

uint32_t mockQmpRd(void *c, uint32_t off)
{
    auto *m = static_cast<MockQmpComState *>(c);
    assert(off < 0x20u && (off & 3u) == 0u);
    return m->regs[off >> 2];
}

void mockQmpWr(void *c, uint32_t off, uint32_t val)
{
    auto *m = static_cast<MockQmpComState *>(c);
    assert(off < 0x20u && (off & 3u) == 0u);
    assert(m->wrCnt < 16u);
    m->regs[off >> 2] = val;
    m->wrOff[m->wrCnt] = off;
    m->wrVal[m->wrCnt] = val;
    ++m->wrCnt;
}

void testQmpComInitDp()
{
    /* Case 1: Normal orientation, 4-lane DP only */
    {
        MockQmpComState s{};
        x1e_typec_dp::MmioOps io{&s, mockQmpRd, mockQmpWr, mockDelayUs};
        assert(x1e_typec_dp::qmpComInitDp(io, 0u, false));
        assert(s.wrCnt == 7u);
        assert(s.wrOff[0] == x1e_typec_dp::kQmpComPowerDownCtrl && s.wrVal[0] == 0x01u);
        assert(s.wrOff[1] == x1e_typec_dp::kQmpComResetOvrdCtrl && s.wrVal[1] == 0x3Fu);
        assert(s.wrOff[2] == x1e_typec_dp::kQmpComTypecCtrl && s.wrVal[2] == 0x02u);
        assert(s.wrOff[3] == x1e_typec_dp::kQmpComPhyModeCtrl && s.wrVal[3] == 0x02u);
        assert(s.wrOff[4] == x1e_typec_dp::kQmpComResetOvrdCtrl && s.wrVal[4] == 0x3Cu);
        assert(s.wrOff[5] == x1e_typec_dp::kQmpComSwiCtrl && s.wrVal[5] == 0x00u);
        assert(s.wrOff[6] == x1e_typec_dp::kQmpComSwReset && s.wrVal[6] == 0x00u);
    }

    /* Case 2: Flipped orientation, 2-lane DP + USB3 Combo */
    {
        MockQmpComState s{};
        x1e_typec_dp::MmioOps io{&s, mockQmpRd, mockQmpWr, mockDelayUs};
        assert(x1e_typec_dp::qmpComInitDp(io, 1u, true));
        assert(s.regs[x1e_typec_dp::kQmpComTypecCtrl >> 2] == 0x03u);
        assert(s.regs[x1e_typec_dp::kQmpComPhyModeCtrl >> 2] == 0x03u);
        assert(s.regs[x1e_typec_dp::kQmpComResetOvrdCtrl >> 2] == 0x30u);
        assert(s.regs[x1e_typec_dp::kQmpComSwiCtrl >> 2] == 0x00u);
        assert(s.regs[x1e_typec_dp::kQmpComSwReset >> 2] == 0x00u);
    }
}

void testVideoStreamMath()
{
    using namespace x1e_typec_dp;
    /* Real EDID block 0 of the lab monitor (research/2026-12-12-x1e-541) */
    static const uint8_t kEdid[128] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x0f, 0x33, 0x5a, 0xbc, 0x25, 0x01, 0x01, 0x01, 0x05, 0x21, 0x01, 0x04, 0xb5, 0x3d, 0x00, 0x78, 0x2f, 0x82, 0x37, 0xa5, 0x53, 0x4a, 0x9e, 0x26, 0x0f, 0x50, 0x57, 0x21, 0x08, 0x00, 0xd1, 0x00, 0xb3, 0x00, 0x95, 0x00, 0x81, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x9c, 0x68, 0x00, 0xa0, 0xa0, 0x40, 0x29, 0x60, 0x30, 0x20, 0x35, 0x00, 0x68, 0xbe, 0x10, 0x00, 0x00, 0x1a, 0x3a, 0xd1, 0x00, 0xa0, 0xa0, 0x40, 0x29, 0x60, 0x30, 0x20, 0x35, 0x00, 0x68, 0xbe, 0x10, 0x00, 0x00, 0x1a, 0x00, 0x00, 0x00, 0xfc, 0x00, 0x54, 0x59, 0x50, 0x45, 0x43, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xfd, 0x00, 0x30, 0xa5, 0xfe, 0xfe, 0x48, 0x01, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0x6a};
    EdidSummary e{};
    assert(parseEdidBlock0(kEdid, e) && e.valid);
    assert(e.pixelClkKhz == 267800u && e.hActive == 2560u && e.vActive == 1600u);
    assert(e.hFrontPorch == 48u && e.hSyncWidth == 32u && e.vFrontPorch == 3u && e.vSyncWidth == 5u);
    assert(!e.hSyncNeg && e.vSyncNeg);
    VideoMode m{};
    assert(videoModeFromEdid(e, m));
    assert(m.htotal == 2720u && m.vtotal == 1641u && m.hsyncStart == 2608u && m.vsyncStart == 1603u);
    const MsaRegs msa = dpMsaRegs(m);
    assert(msa.total == 0x06690AA0u);
    assert(msa.start == 0x00260070u);
    assert(msa.syncPol == 0x80050020u);
    assert(msa.active == 0x06400A00u);
    assert(msa.misc == 0x21u);
    uint32_t mvid = 0, nvid = 0;
    dpMvidNvid(5400u, 1339u, 6750u, mvid, nvid);
    assert(mvid == 26780u && nvid == 54000u);
    dpMvidNvid(2700u, 1339u, 6750u, mvid, nvid);
    assert(mvid == 26780u && nvid == 27000u);
    TuParams tu{};
    assert(dpComputeTu(267800u, 24u, 4u, 5400u, tu));
    assert(tu.validUpper == 24u && tu.validLower == 23u && tu.upperCnt == 13u && tu.lowerCnt == 3u);
    assert(tu.moderation && tu.delayStart == 51u);
    assert(tu.regTu == 63u && tu.regValid == 0x00330018u && tu.regValid2 == 0x003D002Fu);
    /* Same model reproduces the boundary pair seen live on the eDP (TU 39: 36/35, 5:8) */
    TuParams te{};
    assert(dpComputeTu(522540u, 30u, 4u, 5400u, te));
    assert(te.ratioPpm > 907000u && te.ratioPpm < 907400u);
    /* Over bandwidth -> reject (2560x1600@60 does not fit RBR x2) */
    assert(!dpComputeTu(267800u, 24u, 2u, 1620u, te));
    const TpgRegs tp = dpTpgRegs(m);
    assert(tp.hsyncCtl == 0x0AA00020u);
    assert(tp.vPeriod == 2720u * 1641u && tp.vPw == 2720u * 5u);
    assert(tp.dispVStart == 38u * 2720u + 112u);
    assert(tp.dispVEnd == 1638u * 2720u - 49u);
    assert(tp.displayHctl == 0x0A6F0070u);
}

void testDpuMirror()
{
    using namespace x1e_typec_dp;
    /* Formula reproduces the live Linux eDP INTF_5 state (2944x1840@90, wide bus) */
    VideoMode e{};
    e.pclkKhz = 522540; e.hdisplay = 2944; e.hsyncStart = 2952; e.hsyncEnd = 2984; e.htotal = 3024;
    e.vdisplay = 1840; e.vsyncStart = 1848; e.vsyncEnd = 1856; e.vtotal = 1920; e.vNeg = true;
    DpuIntfRegs le = dpuIntfRegsFor(e, true);
    assert(le.hsync == 0x05e80010u && le.vPeriod == 0x002c4c00u && le.vPw == 0x00002f40u);
    assert(le.dispVStart == 0x0001d8a8u && le.dispVEnd == 0x002c4bffu);
    assert(le.actVStart == 0x0001d8a8u && le.actVEnd == 0x002c4c27u);
    assert(le.dispHctl == 0x05e70028u && le.actHctl == 0x05e70028u && le.dataHctl == 0x05e70028u);
    assert(le.polarity == 2u && le.config2 == 0x11u);

    /* External 2560x1600@60, one pixel per clock */
    VideoMode m{};
    m.pclkKhz = 267800; m.hdisplay = 2560; m.hsyncStart = 2608; m.hsyncEnd = 2640; m.htotal = 2720;
    m.vdisplay = 1600; m.vsyncStart = 1603; m.vsyncEnd = 1608; m.vtotal = 1641; m.vNeg = true;
    DpuIntfRegs t = dpuIntfRegsFor(m, false);
    assert(t.hsync == 0x0AA00020u && t.vPeriod == 2720u * 1641u && t.vPw == 2720u * 5u);
    assert(t.dispVStart == 41u * 2720u + 160u && t.dispVEnd == 1641u * 2720u - 1u);
    assert(t.actVEnd == t.actVStart + 1600u * 2720u - 1u);
    assert(t.dispHctl == 0x0A9F00A0u && t.polarity == 2u && t.config2 == 0x10u);

    assert(ctlLayerVig3FromLm0(0x01000005u) == 0x15000000u);
    assert(ctlLayerVig3FromLm0(0x00000002u) == 0x08000000u);
    uint32_t sx, sy, w, h;
    assert(dpuMirrorCrop(2944u, 1840u, 2560u, 1600u, true, sx, sy, w, h) && sx == 192u && sy == 120u && w == 2560u);
    assert(dpuMirrorCrop(1920u, 1200u, 2560u, 1600u, true, sx, sy, w, h) && sx == 0u && w == 1920u && h == 1200u);

    /* Enable on a register mock */
    static uint32_t mdp[0x8F000 / 4];
    static uint32_t vbif[0x2008 / 4];
    memset(mdp, 0, sizeof(mdp));
    memset(vbif, 0, sizeof(vbif));
    mdp[(kMdpVig0 + kSsppImgSize) / 4] = (1840u << 16) | 2944u;
    mdp[(kMdpVig0 + 0x14) / 4] = 0x12340000u;
    mdp[(kMdpVig0 + 0x30) / 4] = 0x800237FFu;
    mdp[(kMdpVig0 + kSsppClkCtrl) / 4] = 0x5u;
    mdp[(kMdpLm0 + kLmOpMode) / 4] = 0x80000002u;
    mdp[(kMdpLm0 + 0x20) / 4] = 0x100u;
    mdp[(kMdpLm0 + 0x24) / 4] = 0x00ff0000u;
    mdp[(kMdpCtl0 + kCtlLayerLm0) / 4] = 0x01000005u;
    vbif[kVbifRdLimConf0 / 4] = 0x00000808u;
    vbif[kVbifHaltCtrl0 / 4] = 0x00001022u;
    MirrorReport rep{};
    dpuMirrorEnable(mdp, vbif, m, 0u, rep);
    assert(vbif[kVbifRdLimConf3 / 4] == 0x08u && vbif[kVbifHaltCtrl0 / 4] == 0x22u);
    assert(mdp[(kMdpVig3 + 0x14) / 4] == 0x12340000u && mdp[(kMdpVig3 + 0x30) / 4] == 0x800237FFu);
    assert(mdp[(kMdpVig3 + kSsppClkCtrl) / 4] == 0x5u);
    assert(mdp[(kMdpVig3 + kSsppSrcSize) / 4] == ((1600u << 16) | 2560u));
    assert(mdp[(kMdpVig3 + kSsppSrcXy) / 4] == ((120u << 16) | 192u));
    assert(mdp[(kMdpVig3 + 0x108) / 4] == ((1600u << 16) | 2560u));
    assert(mdp[(kMdpLm2 + kLmOpMode) / 4] == 0x2u && mdp[(kMdpLm2 + kLmOutSize) / 4] == ((1600u << 16) | 2560u));
    assert(mdp[(kMdpLm2 + 0x20) / 4] == 0x100u && mdp[(kMdpLm2 + 0x24) / 4] == 0x00ff0000u);
    assert(mdp[(kMdpIntf0 + kIntfHsync) / 4] == 0x0AA00020u && mdp[(kMdpIntf0 + kIntfMux) / 4] == 0x000F0002u);
    assert(mdp[(kMdpIntf0 + kIntfConfig) / 4] == 0x00800000u && mdp[(kMdpIntf0 + kIntfTimingEn) / 4] == 1u);
    assert(mdp[(kMdpCtl2 + kCtlTop) / 4] == 0xF0000000u && mdp[(kMdpCtl2 + kCtlLayerLm2) / 4] == 0x15000000u);
    assert(mdp[(kMdpCtl2 + kCtlFetchActive) / 4] == (1u << 19) && mdp[(kMdpCtl2 + kCtlIntfActive) / 4] == 1u);
    assert(mdp[(kMdpCtl2 + kCtlFlush) / 4] == ((1u << 18) | (1u << 8) | (1u << 31)));
    /* CTL_0 / VIG_0 / LM_0 untouched */
    assert(mdp[(kMdpCtl0 + kCtlFlush) / 4] == 0u && mdp[(kMdpLm0 + kLmOpMode) / 4] == 0x80000002u);

    /* A flip: VIG_0 moves, sync copies and flushes VIG_3 on CTL_2 only */
    mdp[(kMdpVig0 + 0x14) / 4] = 0x56780000u;
    mdp[(kMdpCtl2 + kCtlFlush) / 4] = 0u;
    dpuMirrorSyncFetch(mdp);
    assert(mdp[(kMdpVig3 + 0x14) / 4] == 0x56780000u && mdp[(kMdpCtl2 + kCtlFlush) / 4] == (1u << 18));
    assert(mdp[(kMdpVig3 + kSsppSrcXy) / 4] == ((120u << 16) | 192u));

    /* UEFI state: VIG_0 IMG_SIZE 0, SRC_SIZE 1472x1840 (left half of a source split) */
    mdp[(kMdpVig0 + kSsppImgSize) / 4] = 0u;
    mdp[(kMdpVig0 + kSsppSrcSize) / 4] = 0x073005C0u;
    dpuMirrorEnable(mdp, vbif, m, 0u, rep);
    assert(rep.imgSize == ((1840u << 16) | 2944u) && rep.sx == 192u && rep.sy == 120u && rep.w == 2560u);
    assert(mdp[(kMdpVig3 + kSsppImgSize) / 4] == ((1840u << 16) | 2944u));

    /* Border-only: no VIG_3, no VBIF */
    memset(vbif, 0, sizeof(vbif));
    dpuMirrorEnable(mdp, vbif, m, kMirOptBorderOnly, rep);
    assert(mdp[(kMdpCtl2 + kCtlLayerLm2) / 4] == (1u << 24) && mdp[(kMdpCtl2 + kCtlFetchActive) / 4] == 0u);
    assert(mdp[(kMdpCtl2 + kCtlFlush) / 4] == ((1u << 8) | (1u << 31)));

    /* Wide bus + periph flush + INTF_CONFIG 0 */
    dpuMirrorEnable(mdp, vbif, m, kMirOptWideBus | kMirOptPeriphFlush | kMirOptIntfCfg0, rep);
    assert(mdp[(kMdpIntf0 + kIntfHsync) / 4] == ((1360u << 16) | 16u));
    assert(mdp[(kMdpIntf0 + kIntfConfig2) / 4] == 0x11u && mdp[(kMdpIntf0 + kIntfConfig) / 4] == 0u);
    assert(mdp[(kMdpCtl2 + kCtlPeriphFlush) / 4] == 1u && (mdp[(kMdpCtl2 + kCtlFlush) / 4] & (1u << 30)));

    dpuMirrorDisable(mdp);
    dpuMirrorDetach(mdp);
    assert(mdp[(kMdpIntf0 + kIntfTimingEn) / 4] == 0u && mdp[(kMdpCtl2 + kCtlIntfActive) / 4] == 0u);

    char buf[6144];
    const size_t n = dpuPipelineDump(mdp, vbif, true, buf, sizeof(buf));
    assert(n > 200 && n < sizeof(buf) && strstr(buf, "intf0:") && strstr(buf, "vbif:"));
}

} // namespace

int main()
{
    testPs8830Encode();
    testEdidParser();
    testAuxHeaders();
    testAuxEdidMock();
    testPhyAndLinkTrain();
    testVideoStreamMath();
    testDpuMirror();
    testGeniI2cMock();
    testClockAndGdscOffsets();
    testQmpComInitDp();
    printf("test_typec_dp: ALL_PASSED\n");
    return 0;
}

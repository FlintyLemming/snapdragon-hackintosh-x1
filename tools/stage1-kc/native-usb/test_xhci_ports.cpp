// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Host ASan/UBSan unit tests for X1UsbXhciPorts.h:
//   1. xHCI Supported Protocol Extended Capability parsing for 2-port DWC3 and
//      4-port DWC3-MP (Purwa usb-host1 @ 0x0A400000), plus non-standard orders,
//      preceding non-Protocol caps, and malformed/cyclic cap list guards.
//   2. Safe fallback port mapping when xECP is absent or unreadable.
//   3. Multi-PHY DWC3 GUSB2PHYCFG(n) / GUSB3PIPECTL(n) SUSPHY/ENBLSLPM clearing
//      without touching out-of-range registers.
//   4. Multi-port U3-resume state machine (2-phase USB2 Resume vs direct USB3 U0),
//      specifically verifying 4-port dwc3-mp Full-Speed mouse on port[2] and
//      SuperSpeed SSD on port[3].
//
// Build & run:
//   clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
//       tools/stage1-kc/native-usb/test_xhci_ports.cpp -o /tmp/test_xhci_ports \
//       && /tmp/test_xhci_ports

#include "X1UsbXhciPorts.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include <vector>

namespace {

struct MockXhciRegs {
    std::vector<uint32_t> mmio;
    std::map<uint32_t, uint32_t> writes;

    explicit MockXhciRegs(uint32_t bytes = 0x10000u)
        : mmio(bytes / 4u, 0u)
    {}

    uint32_t read32(uint32_t off) const
    {
        assert((off & 3u) == 0u && off + 4u <= mmio.size() * 4u);
        return mmio[off / 4u];
    }

    void write32(uint32_t off, uint32_t val)
    {
        assert((off & 3u) == 0u && off + 4u <= mmio.size() * 4u);
        mmio[off / 4u] = val;
        writes[off] = val;
    }

    void putSupportedProto(uint32_t off, uint8_t nextDwords, uint8_t majorRev,
                           uint8_t minorRev, uint8_t portOff, uint8_t portCnt)
    {
        mmio[(off + 0x00u) / 4u] = x1_xhci::kCapIdSupportedProtocol |
                                   (static_cast<uint32_t>(nextDwords) << 8) |
                                   (static_cast<uint32_t>(minorRev) << 16) |
                                   (static_cast<uint32_t>(majorRev) << 24);
        mmio[(off + 0x04u) / 4u] = x1_xhci::kUsbNameString;
        mmio[(off + 0x08u) / 4u] = static_cast<uint32_t>(portOff) |
                                   (static_cast<uint32_t>(portCnt) << 8);
    }
};

static void testTwoPortDwc3ExtCaps()
{
    MockXhciRegs r(0x8000u);
    // HCCPARAMS1: xECP = 0x100 (byte offset 0x400)
    r.mmio[0x10u / 4u] = (0x0100u << 16);
    // Cap 0 @ 0x400: Legacy Support (ID=1), next=+4 dwords -> 0x410
    r.mmio[0x400u / 4u] = 1u | (4u << 8);
    // Cap 1 @ 0x410: USB 2.0 on port[1] (offset=1, count=1), next=+4 dwords -> 0x420
    r.putSupportedProto(0x410u, 4u, 2u, 0x00u, 1u, 1u);
    // Cap 2 @ 0x420: USB 3.1 on port[2] (offset=2, count=1), next=0 (end)
    r.putSupportedProto(0x420u, 0u, 3u, 0x10u, 2u, 1u);

    const auto pm = x1_xhci::parsePortMap(
        [&](uint32_t off) { return r.read32(off); }, 0x8000u, 2u);
    assert(pm.fromExtCaps);
    assert(pm.portCount == 2u);
    assert(pm.usb2Count == 1u && pm.usb2Mask == 0x1u);
    assert(pm.usb3Count == 1u && pm.usb3Mask == 0x2u);
    assert(pm.isUsb2(0u) && !pm.isUsb3(0u));
    assert(pm.isUsb3(1u) && !pm.isUsb2(1u));
}

static void testFourPortDwc3MpExtCaps()
{
    MockXhciRegs r(0x8000u);
    // Qualcomm Purwa dwc3-mp @ 0x0A400000: 4 ports = USB2[1..2], USB3[3..4]
    r.mmio[0x10u / 4u] = (0x0120u << 16); // xECP = 0x120 -> 0x480
    r.putSupportedProto(0x480u, 4u, 2u, 0x00u, 1u, 2u);
    r.putSupportedProto(0x490u, 0u, 3u, 0x10u, 3u, 2u);

    const auto pm = x1_xhci::parsePortMap(
        [&](uint32_t off) { return r.read32(off); }, 0x8000u, 4u);
    assert(pm.fromExtCaps);
    assert(pm.portCount == 4u);
    assert(pm.usb2Count == 2u && pm.usb2Mask == 0x3u);
    assert(pm.usb3Count == 2u && pm.usb3Mask == 0xCu);
    assert(pm.isUsb2(0u) && pm.isUsb2(1u));
    assert(pm.isUsb3(2u) && pm.isUsb3(3u));
}

static void testReversedAndUsb2OnlyExtCaps()
{
    // Reversed order: USB3 on port[1..2], USB2 on port[3..4]
    MockXhciRegs rev(0x8000u);
    rev.mmio[0x10u / 4u] = (0x0080u << 16); // 0x200
    rev.putSupportedProto(0x200u, 8u, 3u, 0x20u, 1u, 2u);
    rev.putSupportedProto(0x220u, 0u, 2u, 0x00u, 3u, 2u);
    const auto pmRev = x1_xhci::parsePortMap(
        [&](uint32_t off) { return rev.read32(off); }, 0x8000u, 4u);
    assert(pmRev.fromExtCaps);
    assert(pmRev.isUsb3(0u) && pmRev.isUsb3(1u));
    assert(pmRev.isUsb2(2u) && pmRev.isUsb2(3u));
    assert(pmRev.usb2Mask == 0xCu && pmRev.usb3Mask == 0x3u);

    // 1-port USB2-only controller
    MockXhciRegs hsOnly(0x8000u);
    hsOnly.mmio[0x10u / 4u] = (0x0080u << 16);
    hsOnly.putSupportedProto(0x200u, 0u, 2u, 0x00u, 1u, 1u);
    const auto pmHs = x1_xhci::parsePortMap(
        [&](uint32_t off) { return hsOnly.read32(off); }, 0x8000u, 1u);
    assert(pmHs.fromExtCaps);
    assert(pmHs.portCount == 1u);
    assert(pmHs.usb2Count == 1u && pmHs.usb3Count == 0u);
    assert(pmHs.isUsb2(0u));
}

static void testFallbacksAndMalformedCaps()
{
    // 1. xECP == 0 -> fallback for 2-port (USB2[1], USB3[2]) and 4-port (USB2[1..2], USB3[3..4])
    MockXhciRegs empty(0x8000u);
    const auto fb2 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return empty.read32(off); }, 0x8000u, 2u);
    assert(!fb2.fromExtCaps);
    assert(fb2.portCount == 2u && fb2.usb2Count == 1u && fb2.usb3Count == 1u);
    assert(fb2.isUsb2(0u) && fb2.isUsb3(1u));

    const auto fb4 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return empty.read32(off); }, 0x8000u, 4u);
    assert(!fb4.fromExtCaps);
    assert(fb4.portCount == 4u && fb4.usb2Count == 2u && fb4.usb3Count == 2u);
    assert(fb4.isUsb2(0u) && fb4.isUsb2(1u));
    assert(fb4.isUsb3(2u) && fb4.isUsb3(3u));

    const auto fb1 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return empty.read32(off); }, 0x8000u, 1u);
    assert(!fb1.fromExtCaps);
    assert(fb1.portCount == 1u && fb1.usb2Count == 1u && fb1.usb3Count == 0u);

    // 2. Out-of-bounds xECP and all-ones HCCPARAMS1 -> safe fallback without OOB read
    MockXhciRegs bad(0x8000u);
    bad.mmio[0x10u / 4u] = (0x4000u << 16); // byte offset 0x10000 > 0x8000 window
    const auto fbOob = x1_xhci::parsePortMap(
        [&](uint32_t off) { return bad.read32(off); }, 0x8000u, 4u);
    assert(!fbOob.fromExtCaps && fbOob.usb2Mask == 0x3u && fbOob.usb3Mask == 0xCu);

    bad.mmio[0x10u / 4u] = 0xFFFFFFFFu;
    const auto fbOnes = x1_xhci::parsePortMap(
        [&](uint32_t off) { return bad.read32(off); }, 0x8000u, 4u);
    assert(!fbOnes.fromExtCaps && fbOnes.usb2Mask == 0x3u && fbOnes.usb3Mask == 0xCu);

    // 3. Long chain / cap with bad Name String ignored cleanly, clamped maxPorts > 16
    MockXhciRegs badName(0x8000u);
    badName.mmio[0x10u / 4u] = (0x0080u << 16);
    badName.mmio[0x200u / 4u] = x1_xhci::kCapIdSupportedProtocol | (2u << 24);
    badName.mmio[0x204u / 4u] = 0xDEADBEEFu; // not "USB "
    badName.mmio[0x208u / 4u] = 1u | (2u << 8);
    const auto fbBadName = x1_xhci::parsePortMap(
        [&](uint32_t off) { return badName.read32(off); }, 0x8000u, 24u);
    assert(!fbBadName.fromExtCaps && fbBadName.portCount == x1_xhci::kMaxPorts);
    assert(fbBadName.usb2Count == 8u && fbBadName.usb3Count == 8u);
}

static void testDwc3PhySuspendClearing()
{
    // 1. 4-port dwc3-mp: clears PHY 0 and PHY 1 for both USB2 (0xC200/0xC204) and USB3 (0xC2C0/0xC2C4),
    //    never touches PHY 2 (0xC208/0xC2C8)!
    MockXhciRegs mp(0x10000u);
    mp.mmio[0x10u / 4u] = (0x0100u << 16);
    mp.putSupportedProto(0x400u, 4u, 2u, 0x00u, 1u, 2u);
    mp.putSupportedProto(0x410u, 0u, 3u, 0x10u, 3u, 2u);
    const uint32_t u2Init = 0x40102540u; // bit 6 (SUSPHY) + bit 8 (ENBLSLPM) set
    const uint32_t u3Init = 0x01020002u; // bit 17 (SUSPHY) set
    mp.mmio[x1_xhci::gusb2PhyCfgOff(0u) / 4u]  = u2Init;
    mp.mmio[x1_xhci::gusb2PhyCfgOff(1u) / 4u]  = u2Init;
    mp.mmio[x1_xhci::gusb2PhyCfgOff(2u) / 4u]  = u2Init; // sentinel: must NOT be touched
    mp.mmio[x1_xhci::gusb3PipeCtlOff(0u) / 4u] = u3Init;
    mp.mmio[x1_xhci::gusb3PipeCtlOff(1u) / 4u] = u3Init;
    mp.mmio[x1_xhci::gusb3PipeCtlOff(2u) / 4u] = u3Init; // sentinel: must NOT be touched

    const auto pm4 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return mp.read32(off); }, 0x8000u, 4u);
    x1_xhci::clearDwc3PhySuspend(
        [&](uint32_t off) { return mp.read32(off); },
        [&](uint32_t off, uint32_t val) { mp.write32(off, val); },
        pm4);

    assert(mp.writes.size() == 4u);
    assert(mp.read32(0xC200u) == (u2Init & ~x1_xhci::kDwc3Gusb2SusphyEnblslpm));
    assert(mp.read32(0xC204u) == (u2Init & ~x1_xhci::kDwc3Gusb2SusphyEnblslpm));
    assert(mp.read32(0xC208u) == u2Init);
    assert(mp.read32(0xC2C0u) == (u3Init & ~x1_xhci::kDwc3Gusb3Susphy));
    assert(mp.read32(0xC2C4u) == (u3Init & ~x1_xhci::kDwc3Gusb3Susphy));
    assert(mp.read32(0xC2C8u) == u3Init);

    // 2. 2-port DWC3: clears ONLY PHY 0 (0xC200 + 0xC2C0), never touches PHY 1 (0xC204/0xC2C4)!
    MockXhciRegs two(0x10000u);
    two.mmio[0x10u / 4u] = (0x0100u << 16);
    two.putSupportedProto(0x400u, 4u, 2u, 0x00u, 1u, 1u);
    two.putSupportedProto(0x410u, 0u, 3u, 0x10u, 2u, 1u);
    two.mmio[x1_xhci::gusb2PhyCfgOff(0u) / 4u]  = u2Init;
    two.mmio[x1_xhci::gusb2PhyCfgOff(1u) / 4u]  = u2Init;
    two.mmio[x1_xhci::gusb3PipeCtlOff(0u) / 4u] = u3Init;
    two.mmio[x1_xhci::gusb3PipeCtlOff(1u) / 4u] = u3Init;
    const auto pm2 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return two.read32(off); }, 0x8000u, 2u);
    x1_xhci::clearDwc3PhySuspend(
        [&](uint32_t off) { return two.read32(off); },
        [&](uint32_t off, uint32_t val) { two.write32(off, val); },
        pm2);
    assert(two.writes.size() == 2u);
    assert(two.read32(0xC200u) == (u2Init & ~x1_xhci::kDwc3Gusb2SusphyEnblslpm));
    assert(two.read32(0xC204u) == u2Init);
    assert(two.read32(0xC2C0u) == (u3Init & ~x1_xhci::kDwc3Gusb3Susphy));
    assert(two.read32(0xC2C4u) == u3Init);

    // 3. 1-port USB2-only controller: clears 0xC200 only, skips 0xC2C0 entirely; skips 0xFFFFFFFF!
    MockXhciRegs one(0x10000u);
    one.mmio[0x10u / 4u] = (0x0100u << 16);
    one.putSupportedProto(0x400u, 0u, 2u, 0x00u, 1u, 1u);
    one.mmio[x1_xhci::gusb2PhyCfgOff(0u) / 4u]  = 0xFFFFFFFFu;
    one.mmio[x1_xhci::gusb3PipeCtlOff(0u) / 4u] = u3Init;
    const auto pm1 = x1_xhci::parsePortMap(
        [&](uint32_t off) { return one.read32(off); }, 0x8000u, 1u);
    x1_xhci::clearDwc3PhySuspend(
        [&](uint32_t off) { return one.read32(off); },
        [&](uint32_t off, uint32_t val) { one.write32(off, val); },
        pm1);
    assert(one.writes.empty());
    assert(one.read32(0xC2C0u) == u3Init);
}

static void testMultiPortU3WakeStateMachine()
{
    // Exact Purwa 4-port dwc3-mp regression scenario (#53/#57):
    //   port[1] (idx 0): USB2
    //   port[2] (idx 1): USB2 Full-Speed Logitech receiver (SPD=1, CCS=1, PED=1, PP=1, PLS=3)
    //   port[3] (idx 2): USB3 SuperSpeed ASMedia SSD      (SPD=4, CCS=1, PED=1, PP=1, PLS=3)
    //   port[4] (idx 3): USB3
    MockXhciRegs r(0x8000u);
    r.mmio[0x10u / 4u] = (0x0100u << 16);
    r.putSupportedProto(0x400u, 4u, 2u, 0x00u, 1u, 2u);
    r.putSupportedProto(0x410u, 0u, 3u, 0x10u, 3u, 2u);
    const auto pm = x1_xhci::parsePortMap(
        [&](uint32_t off) { return r.read32(off); }, 0x8000u, 4u);

    uint32_t countdown[x1_xhci::kMaxPorts] = {};
    uint32_t wr = 0u;

    // port[2] (idx 1, Full-Speed USB2 mouse in U3): MUST start 2-phase USB2 Resume (PLS=15), NOT direct U0!
    const uint32_t p2U3 = (1u << 0) | (1u << 1) | (3u << 5) | (1u << 9) | (1u << 10);
    assert(x1_xhci::stepPortU3Wake(pm.proto[1], p2U3, countdown[1], &wr) ==
           x1_xhci::U3WakeOp::Usb2StartResume);
    assert(countdown[1] == x1_xhci::kUsb2ResumeTicks);
    assert(wr == ((1u << 9) | (1u << 16) | (15u << 5)));

    // Staggered concurrent USB2 resume on port[1] (idx 0, High-Speed SPD=3) while port[2] is resuming:
    const uint32_t p1U3 = (1u << 0) | (1u << 1) | (3u << 5) | (1u << 9) | (3u << 10);
    const uint32_t p2Res = (1u << 0) | (1u << 1) | (15u << 5) | (1u << 9) | (1u << 10);
    const uint32_t p1Res = (1u << 0) | (1u << 1) | (15u << 5) | (1u << 9) | (3u << 10);

    // Tick 1: port[2] counts 4->3; port[1] starts resume (4)
    assert(x1_xhci::stepPortU3Wake(pm.proto[1], p2Res, countdown[1], &wr) == x1_xhci::U3WakeOp::None);
    assert(countdown[1] == 3u);
    assert(x1_xhci::stepPortU3Wake(pm.proto[0], p1U3, countdown[0], &wr) ==
           x1_xhci::U3WakeOp::Usb2StartResume);
    assert(countdown[0] == 4u);

    // Ticks 2..3: port[2] counts 3->2->1; port[1] counts 4->3->2
    for (int t = 0; t < 2; t++) {
        assert(x1_xhci::stepPortU3Wake(pm.proto[1], p2Res, countdown[1], &wr) == x1_xhci::U3WakeOp::None);
        assert(x1_xhci::stepPortU3Wake(pm.proto[0], p1Res, countdown[0], &wr) == x1_xhci::U3WakeOp::None);
    }
    assert(countdown[1] == 1u && countdown[0] == 2u);

    // Tick 4: port[2] completes -> U0 (PLS=0); port[1] still counting (2->1)
    assert(x1_xhci::stepPortU3Wake(pm.proto[1], p2Res, countdown[1], &wr) ==
           x1_xhci::U3WakeOp::Usb2CompleteToU0);
    assert(countdown[1] == 0u && wr == ((1u << 9) | (1u << 16)));
    assert(x1_xhci::stepPortU3Wake(pm.proto[0], p1Res, countdown[0], &wr) == x1_xhci::U3WakeOp::None);
    assert(countdown[0] == 1u);

    // Tick 5: port[1] completes -> U0 (PLS=0)
    assert(x1_xhci::stepPortU3Wake(pm.proto[0], p1Res, countdown[0], &wr) ==
           x1_xhci::U3WakeOp::Usb2CompleteToU0);
    assert(countdown[0] == 0u && wr == ((1u << 9) | (1u << 16)));

    // port[3] (idx 2, SuperSpeed ASMedia SSD in U3): MUST direct-wake to U0!
    const uint32_t p3U3 = (1u << 0) | (1u << 1) | (3u << 5) | (1u << 9) | (4u << 10);
    assert(x1_xhci::stepPortU3Wake(pm.proto[2], p3U3, countdown[2], &wr) ==
           x1_xhci::U3WakeOp::Usb3DirectToU0);
    assert(wr == ((1u << 9) | (1u << 16)));

    // Belt-and-suspenders: never USB3-direct-wake a port reporting USB2 speed (SPD=1..3)
    assert(x1_xhci::stepPortU3Wake(x1_xhci::PortProto::Usb3, p2U3, countdown[2], &wr) ==
           x1_xhci::U3WakeOp::None);

    // Early disconnect during USB2 resume clears countdown cleanly
    assert(x1_xhci::stepPortU3Wake(pm.proto[1], p2U3, countdown[1], &wr) ==
           x1_xhci::U3WakeOp::Usb2StartResume);
    assert(countdown[1] == 4u);
    assert(x1_xhci::stepPortU3Wake(pm.proto[1], (1u << 9), countdown[1], &wr) ==
           x1_xhci::U3WakeOp::None);
    assert(countdown[1] == 0u);

    // PORTSC offset matching covers all 16 ports (0x420..0x510) and excludes PORTPMSC/PORTLI/PORTHLPMC
    assert(x1_xhci::isPortScOffset(0x420u));
    assert(x1_xhci::isPortScOffset(0x430u));
    assert(x1_xhci::isPortScOffset(0x440u)); // port[3] on 4-port dwc3-mp
    assert(x1_xhci::isPortScOffset(0x450u)); // port[4] on 4-port dwc3-mp
    assert(x1_xhci::isPortScOffset(0x510u)); // port[16]
    assert(!x1_xhci::isPortScOffset(0x520u));
    assert(!x1_xhci::isPortScOffset(0x424u)); // PORTPMSC
    assert(!x1_xhci::isPortScOffset(0x444u)); // port[3] PORTPMSC
    assert(!x1_xhci::isPortScOffset(0x448u)); // port[3] PORTLI
    assert(!x1_xhci::isPortScOffset(0x020u)); // USBCMD
}

} // namespace

int main()
{
    testTwoPortDwc3ExtCaps();
    testFourPortDwc3MpExtCaps();
    testReversedAndUsb2OnlyExtCaps();
    testFallbacksAndMalformedCaps();
    testDwc3PhySuspendClearing();
    testMultiPortU3WakeStateMachine();
    std::printf("PASS: test_xhci_ports (xHCI Supported Protocol caps, fallback, DWC3 multi-PHY, 4-port U3-wake OK)\n");
    return 0;
}

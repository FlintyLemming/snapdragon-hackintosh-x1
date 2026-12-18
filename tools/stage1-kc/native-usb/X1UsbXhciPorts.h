// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1UsbXhciPorts: Clean-room xHCI Supported Protocol Extended Capability parser,
// multi-port U3-resume state machine, and Synopsys DWC3 multi-PHY suspend helper.
//
// Spec references:
//   - xHCI Specification 1.2, Section 7.2 (xHCI Supported Protocol Capability:
//     HCCPARAMS1[31:16]*4, Cap ID 2, Name String "USB ", MajorRev 2 vs 3,
//     Compatible Port Offset / Count)
//   - Synopsys DWC3 / DWC3-MP global PHY registers:
//     GUSB2PHYCFG(n) = 0xC200 + 4*n (bit 6 SUSPHY, bit 8 ENBLSLPM)
//     GUSB3PIPECTL(n) = 0xC2C0 + 4*n (bit 17 SUSPHY)
#pragma once

#include <stdint.h>

namespace x1_xhci {

static constexpr uint32_t kMaxPorts                = 16u;
static constexpr uint32_t kCapIdSupportedProtocol  = 2u;
static constexpr uint32_t kUsbNameString           = 0x20425355u; // "USB " little-endian
static constexpr uint32_t kMaxExtCapHops           = 64u;

static constexpr uint32_t kDwc3Gusb2PhyCfgBase     = 0xC200u;
static constexpr uint32_t kDwc3Gusb3PipeCtlBase    = 0xC2C0u;
static constexpr uint32_t kDwc3MaxPhys             = 16u;
static constexpr uint32_t kDwc3Gusb2SusphyEnblslpm = (1u << 6) | (1u << 8);
static constexpr uint32_t kDwc3Gusb3Susphy         = (1u << 17);

static constexpr uint32_t kPortScPreserveMask      = 0x0E000200u; // PP, WCE/WDE/WOE
static constexpr uint32_t kPortScLws               = (1u << 16);
static constexpr uint32_t kUsb2ResumeTicks         = 4u;          // 4 * 5 ms = 20 ms

enum class PortProto : uint8_t {
    Unknown = 0,
    Usb2    = 2,
    Usb3    = 3,
};

enum class U3WakeOp : uint8_t {
    None = 0,
    Usb2StartResume,
    Usb2CompleteToU0,
    Usb3DirectToU0,
};

struct PortMap {
    uint32_t  portCount          = 0u;
    PortProto proto[kMaxPorts]   = {};
    uint32_t  usb2Mask           = 0u;
    uint32_t  usb3Mask           = 0u;
    uint32_t  usb2Count          = 0u;
    uint32_t  usb3Count          = 0u;
    bool      fromExtCaps        = false;

    bool isUsb2(uint32_t idx0) const
    {
        return idx0 < portCount && proto[idx0] == PortProto::Usb2;
    }

    bool isUsb3(uint32_t idx0) const
    {
        return idx0 < portCount && proto[idx0] == PortProto::Usb3;
    }
};

static inline constexpr uint32_t gusb2PhyCfgOff(uint32_t phyIdx)
{
    return kDwc3Gusb2PhyCfgBase + phyIdx * 4u;
}

static inline constexpr uint32_t gusb3PipeCtlOff(uint32_t phyIdx)
{
    return kDwc3Gusb3PipeCtlBase + phyIdx * 4u;
}

static inline constexpr bool isPortScOffset(uint32_t regOff, uint32_t capLen = 0x20u,
                                            uint32_t maxPorts = kMaxPorts)
{
    const uint32_t first = capLen + 0x400u;
    const uint32_t count = (maxPorts > kMaxPorts) ? kMaxPorts : maxPorts;
    if (regOff < first || count == 0u)
        return false;
    const uint32_t rel = regOff - first;
    return (rel < count * 0x10u) && ((rel & 0xFu) == 0u);
}

template <typename Read32Fn>
static inline PortMap parsePortMap(Read32Fn &&read32, uint32_t windowBytes, uint32_t maxPorts)
{
    PortMap pm{};
    pm.portCount = (maxPorts > kMaxPorts) ? kMaxPorts : maxPorts;
    if (pm.portCount == 0u)
        return pm;

    if (windowBytes >= 0x14u) {
        const uint32_t hcc1 = read32(0x10u);
        if (hcc1 != 0xFFFFFFFFu) {
            const uint32_t xecp = (hcc1 >> 16) & 0xFFFFu;
            uint32_t off = xecp * 4u;
            for (uint32_t hop = 0u;
                 hop < kMaxExtCapHops && off >= 0x20u && (off & 3u) == 0u && off + 12u <= windowBytes;
                 hop++) {
                const uint32_t dw0 = read32(off);
                if (dw0 == 0xFFFFFFFFu || dw0 == 0u)
                    break;
                const uint32_t capId = dw0 & 0xFFu;
                const uint32_t nextDwords = (dw0 >> 8) & 0xFFu;
                if (capId == kCapIdSupportedProtocol) {
                    const uint32_t majorRev = (dw0 >> 24) & 0xFFu;
                    const uint32_t dw1 = read32(off + 0x04u);
                    const uint32_t dw2 = read32(off + 0x08u);
                    if (dw1 == kUsbNameString && (majorRev == 2u || majorRev == 3u)) {
                        const uint32_t portOff = dw2 & 0xFFu;         // 1-based
                        const uint32_t portCnt = (dw2 >> 8) & 0xFFu;
                        const PortProto p = (majorRev == 2u) ? PortProto::Usb2 : PortProto::Usb3;
                        if (portOff >= 1u && portCnt >= 1u) {
                            for (uint32_t k = 0u; k < portCnt; k++) {
                                const uint32_t p1 = portOff + k;
                                if (p1 >= 1u && p1 <= pm.portCount) {
                                    pm.proto[p1 - 1u] = p;
                                    pm.fromExtCaps = true;
                                }
                            }
                        }
                    }
                }
                if (nextDwords == 0u)
                    break;
                const uint32_t delta = nextDwords * 4u;
                if (delta > windowBytes || off + delta <= off || off + delta + 12u > windowBytes)
                    break;
                off += delta;
            }
        }
    }

    if (!pm.fromExtCaps) {
        // Safe fallback for Qualcomm DWC3 / DWC3-MP when xECP is absent or unreadable:
        //   maxPorts >= 4 -> first half USB2 (port[1..2] on 4-port), second half USB3 (port[3..4])
        //   maxPorts <  4 -> port[1] USB2, remaining ports (port[2] on 2-port) USB3
        const uint32_t usb2End = (pm.portCount >= 4u) ? (pm.portCount / 2u) : 1u;
        for (uint32_t idx = 0u; idx < pm.portCount; idx++) {
            pm.proto[idx] = (idx < usb2End) ? PortProto::Usb2 : PortProto::Usb3;
        }
    }

    for (uint32_t idx = 0u; idx < pm.portCount; idx++) {
        if (pm.proto[idx] == PortProto::Usb2) {
            pm.usb2Mask |= (1u << idx);
            pm.usb2Count++;
        } else if (pm.proto[idx] == PortProto::Usb3) {
            pm.usb3Mask |= (1u << idx);
            pm.usb3Count++;
        }
    }
    return pm;
}

template <typename Read32Fn, typename Write32Fn>
static inline void clearDwc3PhySuspend(Read32Fn &&read32, Write32Fn &&write32, const PortMap &pm)
{
    const uint32_t nUsb2 = (pm.usb2Count > kDwc3MaxPhys) ? kDwc3MaxPhys : pm.usb2Count;
    for (uint32_t n = 0u; n < nUsb2; n++) {
        const uint32_t off = gusb2PhyCfgOff(n);
        const uint32_t cur = read32(off);
        if (cur == 0xFFFFFFFFu)
            continue;
        const uint32_t updated = cur & ~kDwc3Gusb2SusphyEnblslpm;
        if (updated != cur)
            write32(off, updated);
    }

    const uint32_t nUsb3 = (pm.usb3Count > kDwc3MaxPhys) ? kDwc3MaxPhys : pm.usb3Count;
    for (uint32_t n = 0u; n < nUsb3; n++) {
        const uint32_t off = gusb3PipeCtlOff(n);
        const uint32_t cur = read32(off);
        if (cur == 0xFFFFFFFFu)
            continue;
        const uint32_t updated = cur & ~kDwc3Gusb3Susphy;
        if (updated != cur)
            write32(off, updated);
    }
}

static inline U3WakeOp stepPortU3Wake(PortProto proto, uint32_t portsc,
                                      uint32_t &usb2Countdown, uint32_t *outWriteVal)
{
    const bool enabled = (portsc & 3u) == 3u; // CCS=1 && PED=1
    const uint32_t pls = (portsc >> 5) & 0xFu;
    const uint32_t spd = (portsc >> 10) & 0xFu;

    if (proto == PortProto::Usb2) {
        if (usb2Countdown > 0u) {
            if (!enabled || pls != 15u) {
                usb2Countdown = 0u;
                return U3WakeOp::None;
            }
            if (--usb2Countdown == 0u) {
                if (outWriteVal)
                    *outWriteVal = (portsc & kPortScPreserveMask) | kPortScLws; // LWS=1, PLS=0 (U0)
                return U3WakeOp::Usb2CompleteToU0;
            }
            return U3WakeOp::None;
        }
        if (enabled && pls == 3u) {
            usb2Countdown = kUsb2ResumeTicks;
            if (outWriteVal)
                *outWriteVal = (portsc & kPortScPreserveMask) | kPortScLws | (15u << 5); // LWS=1, PLS=15 (Resume)
            return U3WakeOp::Usb2StartResume;
        }
        return U3WakeOp::None;
    }

    if (proto == PortProto::Usb3) {
        usb2Countdown = 0u;
        // Never issue USB3 direct U0 wake on USB2 speed codes (1=FS, 2=LS, 3=HS).
        if (enabled && pls == 3u && (spd == 0u || spd >= 4u)) {
            if (outWriteVal)
                *outWriteVal = (portsc & kPortScPreserveMask) | kPortScLws; // LWS=1, PLS=0 (U0)
            return U3WakeOp::Usb3DirectToU0;
        }
        return U3WakeOp::None;
    }

    usb2Countdown = 0u;
    return U3WakeOp::None;
}

} // namespace x1_xhci

// SPDX-License-Identifier: MIT
// Clean-room X1E80100 ADSP GLINK PMIC Battery Manager (qcom_battmgr sc8280xp/x1e80100 protocol)
// and native macOS AppleSmartBattery (IOPMPowerSource) publisher.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include "X1EAdspSurvey.h"
#include "QcomGlink.h"

namespace x1e_batt {

static constexpr uint64_t kIpccPhys         = 0x00408000ULL;
static constexpr uint32_t kIpccSize         = 0x00001000u;
static constexpr uint32_t kIpccSendOff      = 0x0Cu;
static constexpr uint32_t kIpccRecvIdOff    = 0x10u;
static constexpr uint32_t kIpccRecvClearOff = 0x1Cu;
static constexpr uint32_t kIpccNone         = 0xFFFFFFFFu;
static constexpr uint32_t kIpccLpassGlink   = (3u << 16) | 0u; // client=3 (LPASS), signal=0 (GLINK)

static constexpr uint32_t kOwnerBattmgr     = 32778u; // 0x800a
static constexpr uint32_t kOwnerUcsi        = 32779u; // 0x800b (PMIC GLINK UCSI)
static constexpr uint32_t kOwnerAltmode     = 32780u; // 0x800c (PMIC GLINK Type-C PAN)
static constexpr uint32_t kTypeReqResp      = 1u;
static constexpr uint32_t kTypeNotify       = 2u;
static constexpr uint32_t kOpBatStatus      = 0x1u;
static constexpr uint32_t kOpReqNotif       = 0x4u;
static constexpr uint32_t kOpNotif          = 0x7u;
static constexpr uint32_t kOpBatInfo        = 0x9u;
static constexpr uint32_t kOpUcsiRead       = 0x11u;
static constexpr uint32_t kOpUcsiWrite      = 0x12u;
static constexpr uint32_t kOpUcsiNotify     = 0x13u;
static constexpr uint32_t kOpPanCmd         = 0x15u;
static constexpr uint32_t kOpPanNotif       = 0x16u;
static constexpr uint32_t kPanCmdEnable     = 0x10u;
static constexpr uint32_t kPanCmdAck        = 0x11u;

struct __attribute__((packed)) PanCmdReq {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint32_t cmd;
    uint32_t arg;
    uint32_t rsv;
};
static_assert(sizeof(PanCmdReq) == 24u, "PMIC GLINK PAN cmd must be 24 bytes");

struct __attribute__((packed)) UcsiWriteReq {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint8_t  buf[48];
    uint32_t reserved;
};
static_assert(sizeof(UcsiWriteReq) == 64u, "PMIC GLINK UCSI write must be 64 bytes");

struct __attribute__((packed)) PanNotifMsg {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint8_t  port;
    uint8_t  orientation;
    uint8_t  mux;
    uint8_t  reserved;
    uint16_t vid;
    uint16_t svid;
    uint32_t flags;
    uint32_t ext[2];
};
static_assert(sizeof(PanNotifMsg) == 32u, "PMIC GLINK PAN notify must be 32 bytes");

struct PanRawLog {
    uint32_t seq;
    uint32_t len;
    uint32_t opcode;
    uint8_t  payload[12];
};

struct TypecPortSnap {
    bool     valid;
    uint8_t  orientation;
    uint8_t  mux;
    uint8_t  pinAssign;
    uint8_t  extByte;
    bool     hpd;
    bool     irqHpd;
    uint16_t vid;
    uint16_t svid;
    uint16_t svidPayload;
    uint32_t events;
};

struct UcsiConnSnap {
    bool     valid;
    uint8_t  msgIn[16];
    uint16_t statusChange;
    uint8_t  powerOp;
    bool     connected;
    uint8_t  partnerFlags;
    uint8_t  partnerType;
    uint32_t rdo;
    bool     altValid;
    uint16_t altSvid[2];
    uint32_t altMid[2];
};

struct TypecPanSnap {
    uint32_t rxTotal;
    uint32_t lastOpcode;
    uint32_t lastLen;
    uint32_t acksSent;
    bool     enableSent;
    uint32_t pendingAckMask;
    TypecPortSnap ports[3];
    PanRawLog log[8];
    uint32_t logHead;
    uint32_t logCount;
    bool     ucsiReadSent;
    bool     ucsiValid;
    bool     ucsiWriteAck;
    bool     ucsiNeedRead;
    uint32_t ucsiReadSeq;
    uint32_t ucsiCmdSeq;
    uint32_t ucsiStep;
    uint32_t ucsiWaitTicks;
    uint32_t ucsiSubIdx;
    uint16_t ucsiVersion;
    uint32_t ucsiCci;
    uint32_t ucsiBytes;
    uint32_t ucsiRxLen;
    uint32_t ucsiNotifies;
    uint8_t  ucsiBuf[48];
    uint8_t  ucsiNumConn;
    uint32_t ucsiCapAttr;
    uint16_t ucsiPdVer;
    UcsiConnSnap ucsiConn[3];
};

struct __attribute__((packed)) PmicGlinkHdr {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
};

struct __attribute__((packed)) BattUpdateReq {
    PmicGlinkHdr hdr;
    uint32_t battery_id;
};

struct __attribute__((packed)) BattInfoPayload {
    uint32_t power_unit;          // 0=mWh, 1=mAh
    uint32_t design_capacity;
    uint32_t last_full_capacity;
    uint32_t battery_tech;
    uint32_t design_voltage;      // mV
    uint32_t capacity_low;
    uint32_t capacity_warning;
    uint32_t cycle_count;
};

struct __attribute__((packed)) BattStatusPayload {
    uint32_t battery_state;       // BIT(0)=discharging, BIT(1)=charging, BIT(2)=critical
    uint32_t capacity;            // mWh or mAh
    uint32_t rate;                // mW or mA (unsigned magnitude)
    uint32_t battery_voltage;     // mV
    uint32_t power_state;         // BIT(0)=online, BIT(1)=discharging, BIT(2)=charging
    uint32_t charging_source;     // 1=AC, 2=USB, 3=Wireless
    uint32_t temperature;         // tenths of Kelvin
};

struct BattSnapshot {
    bool infoValid;
    bool statusValid;
    uint32_t powerUnit;
    uint32_t designCap;
    uint32_t fullCap;
    uint32_t designMv;
    uint32_t cycleCount;
    uint32_t batState;
    uint32_t curCap;
    uint32_t rate;
    uint32_t voltageMv;
    uint32_t powerState;
    uint32_t chgSource;
    uint32_t tempDeciK;
    int percent;
    bool external;
    bool charging;
    bool full;
    int amperageMa;
    uint32_t rxCount;
    uint32_t infoRxCount;
    uint32_t statusRxCount;
};

} // namespace x1e_batt

class AppleSmartBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(AppleSmartBattery)
public:
    void setNum(const char *key, int64_t val) {
        const OSSymbol *sym = OSSymbol::withCString(key);
        OSNumber *n = OSNumber::withNumber((unsigned long long)val, 32);
        if (sym && n) setPSProperty(sym, n);
        OSSafeReleaseNULL(n);
        OSSafeReleaseNULL(sym);
    }
    void setFlag(const char *key, bool val) {
        const OSSymbol *sym = OSSymbol::withCString(key);
        if (sym) setPSProperty(sym, val ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(sym);
    }
    void publishSnapshot(const x1e_batt::BattSnapshot &s) {
        setBatteryInstalled(true);
        setExternalConnected(s.external);
        setExternalChargeCapable(s.external);
        setIsCharging(s.charging);
        setAtWarnLevel(false);
        setAtCriticalLevel(false);
        setCurrentCapacity(s.percent);
        setMaxCapacity(100);
        setVoltage(s.voltageMv > 0 ? (int)s.voltageMv : 8000);
        setAmperage(s.amperageMa);
        if (s.cycleCount > 0) setCycleCount((int)s.cycleCount);
        setFlag("FullyCharged", s.full);
        setFlag("AppleRawExternalConnected", s.external);
        setNum("InstantAmperage", s.amperageMa);
        uint32_t mv = (s.designMv >= 5000u) ? s.designMv : (s.voltageMv >= 5000u ? s.voltageMv : 7720u);
        uint32_t rawCurMah = (s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.curCap * 1000ULL) / mv) : s.curCap;
        uint32_t rawFullMah = (s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.fullCap * 1000ULL) / mv) : s.fullCap;
        uint32_t rawDesMah = (s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.designCap * 1000ULL) / mv) : s.designCap;
        if (rawFullMah > 0) {
            setNum("AppleRawCurrentCapacity", rawCurMah);
            setNum("AppleRawMaxCapacity", rawFullMah);
            setNum("NominalChargeCapacity", rawFullMah);
        }
        if (rawDesMah > 0) {
            setNum(kIOPMPSDesignCapacityKey, rawDesMah);
        }
        if (s.tempDeciK > 2000u && s.tempDeciK < 4000u) {
            setNum("Temperature", (int64_t)s.tempDeciK * 10);
        }
        updateStatus();
    }
};

OSDefineMetaClassAndStructors(AppleSmartBattery, IOPMPowerSource)

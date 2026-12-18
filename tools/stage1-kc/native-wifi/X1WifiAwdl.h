// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. Ported from UniXNU-sheng/package/WifiAwdl.h for X1Wifi.
// Kernel entry points for macOS software AWDL (awdl0) on X1E80100 / WCN7850.
#ifndef X1_WIFI_AWDL_H
#define X1_WIFI_AWDL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kX1AwdlCoexEnabled    = 1u << 0, // awdl0 sync enabled by wifip2pd
    kX1AwdlCoexActivePeer = 1u << 1, // live AWDL peer(s) or explicit traffic session
    kX1AwdlCoexDataActive = 1u << 2, // AWDL data TX/RX moved within last 15 s
};

void x1_wifi_awdl_register_sysctl(void);
void x1_wifi_awdl_start(const uint8_t primary_mac[6]);
void x1_wifi_awdl_sleep_quiesce(void);
void x1_wifi_awdl_radio_power(int on);
uint32_t x1_wifi_awdl_coex_flags(void);

#ifdef __cplusplus
}
#endif

#endif // X1_WIFI_AWDL_H

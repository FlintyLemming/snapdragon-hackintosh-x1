// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1BtH4: Clean-room HCI H4 streaming packetizer, IBS stripper, and macOS bluetoothd adapter.

#ifndef X1_BT_H4_H
#define X1_BT_H4_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define X1_BT_H4_FRAME_MAX          2048u
#define X1_BT_H4_VSC_RULES_MAX      16u
#define X1_BT_H4_VSC_PAYLOAD_MAX    32u
#define X1_BT_H4_IBS_TXQ_MAX        8192u
#define X1_BT_H4_IBS_WAKE_RETRY_MS  75ULL
#define X1_BT_H4_IBS_WAKE_TIMEOUT_MS 400ULL

enum x1_bt_h4_vsc_action {
    X1_BT_VSC_ACT_SYNTH = 0,
    X1_BT_VSC_ACT_PASS  = 1
};

struct x1_bt_h4_vsc_rule {
    bool used;
    uint16_t opcode;
    uint8_t action;      // X1_BT_VSC_ACT_SYNTH or X1_BT_VSC_ACT_PASS
    uint8_t status;      // HCI status byte (e.g. 0x00 or 0x01)
    uint8_t payload_len; // 0..X1_BT_H4_VSC_PAYLOAD_MAX
    uint8_t payload[X1_BT_H4_VSC_PAYLOAD_MAX];
};

struct x1_bt_h4_ops {
    void *ctx;
    int (*emit_to_uart)(void *ctx, const uint8_t *data, size_t len);
    int (*emit_to_host)(void *ctx, const uint8_t *data, size_t len);
    uint64_t (*now_ms)(void *ctx);
    void (*trace)(void *ctx, const char *line, size_t len);
    void (*lock_rules)(void *ctx);
    void (*unlock_rules)(void *ctx);
};

struct x1_bt_h4_stats {
    uint64_t tx_cmds;
    uint64_t tx_acls;
    uint64_t tx_scos;
    uint64_t tx_isos;
    uint64_t rx_evts;
    uint64_t rx_acls;
    uint64_t rx_scos;
    uint64_t rx_isos;
    uint64_t ibs_stripped;
    uint64_t ibs_wake_ind_rx;
    uint64_t ibs_wake_ack_tx;
    uint64_t ibs_sleep_ind_rx;
    uint64_t ibs_wake_ind_tx;
    uint64_t ibs_wake_ack_rx;
    uint64_t ibs_wake_held;
    uint64_t ibs_wake_retries;
    uint64_t ibs_wake_timeouts;
    uint64_t rx_le_adv;
    uint64_t hci_err_count;
    uint16_t last_err_opcode;
    uint8_t  last_err_status;
    uint8_t  last_err_evt;
    uint64_t edl_blocked;
    uint64_t vsc_shimmed;
    uint64_t lemask_patched;
    uint64_t tx_resyncs;
    uint64_t rx_resyncs;
    uint64_t rand_addr_injected;
    uint16_t last_vsc_opcode;
    uint64_t coex_scan_clamped;
    uint64_t coex_reconfigs;
    uint16_t last_scan_win_raw;
    uint16_t last_scan_int_raw;
    uint16_t last_scan_win_eff;
    uint16_t last_scan_int_eff;
};

struct x1_bt_h4 {
    struct x1_bt_h4_ops ops;
    bool patch_le_mask;
    bool vsc_shim;
    bool trace_enabled;
    bool trace_data;
    bool peer_asleep;
    bool ibs_enabled;
    bool ibs_tx_waking;
    uint64_t ibs_wake_start_ms;
    uint64_t ibs_last_wake_tx_ms;
    uint8_t ibs_txq[X1_BT_H4_IBS_TXQ_MAX];
    size_t ibs_txq_off;
    size_t ibs_txq_len;
    bool random_addr_set;
    bool suppress_next_2005_cc;
    uint8_t fallback_rand_addr[6];
    uint8_t deferred_tx_cmd[64];
    size_t deferred_tx_len;

    // Stage 5 AirDrop A3: Clean-room 2.4 GHz BLE scan duty-cycle coexistence
    bool coex_enabled;
    bool coex_2g_active;
    bool scan_active;
    bool scan_is_ext;
    bool have_legacy_scan_cmd;
    bool have_ext_scan_cmd;
    uint8_t raw_legacy_scan_cmd[11];
    uint8_t raw_ext_scan_cmd[32];
    size_t raw_ext_scan_len;
    uint8_t last_legacy_enable_cmd[6];
    uint8_t last_ext_enable_cmd[10];
    bool host_cmd_inflight;
    uint16_t host_inflight_opcode;
    bool coex_reconfig_pending;
    uint8_t coex_fsm; // 0=IDLE, 1=WAIT_DISABLE_CC, 2=WAIT_PARAMS_CC, 3=WAIT_ENABLE_CC
    uint16_t coex_wait_opcode;
    uint8_t coex_hold_tx_cmd[264];
    size_t coex_hold_tx_len;

    uint8_t tx_buf[X1_BT_H4_FRAME_MAX];
    size_t tx_pos;
    size_t tx_expected;

    uint8_t rx_buf[X1_BT_H4_FRAME_MAX];
    size_t rx_pos;
    size_t rx_expected;

    uint8_t vsc_default_action;
    uint8_t vsc_default_status;
    struct x1_bt_h4_vsc_rule vsc_rules[X1_BT_H4_VSC_RULES_MAX];

    struct x1_bt_h4_stats stats;
};

void x1_bt_h4_init(struct x1_bt_h4 *h4, const struct x1_bt_h4_ops *ops,
                    bool patch_le_mask, bool vsc_shim, bool trace_enabled);
void x1_bt_h4_set_trace_data(struct x1_bt_h4 *h4, bool enabled);
void x1_bt_h4_set_coex_enabled(struct x1_bt_h4 *h4, bool enabled);
void x1_bt_h4_set_coex_2g(struct x1_bt_h4 *h4, bool active);
void x1_bt_h4_set_ibs_enabled(struct x1_bt_h4 *h4, bool enabled);
bool x1_bt_h4_ibs_tx_waiting(const struct x1_bt_h4 *h4);
bool x1_bt_h4_tick(struct x1_bt_h4 *h4);
void x1_bt_h4_reset(struct x1_bt_h4 *h4);
void x1_bt_h4_feed_tx(struct x1_bt_h4 *h4, const uint8_t *data, size_t len);
void x1_bt_h4_feed_rx(struct x1_bt_h4 *h4, const uint8_t *data, size_t len);

void x1_bt_h4_load_default_vsc_rules(struct x1_bt_h4 *h4);
int x1_bt_h4_set_vsc_rule(struct x1_bt_h4 *h4, uint16_t opcode, uint8_t action,
                           uint8_t status, const uint8_t *payload, size_t payload_len);
int x1_bt_h4_del_vsc_rule(struct x1_bt_h4 *h4, uint16_t opcode);
void x1_bt_h4_clear_vsc_rules(struct x1_bt_h4 *h4);
int x1_bt_h4_apply_vsc_cmd(struct x1_bt_h4 *h4, const char *cmd);
size_t x1_bt_h4_format_vsc_rules(struct x1_bt_h4 *h4, char *buf, size_t buf_sz);

#ifdef __cplusplus
}
#endif

#endif // X1_BT_H4_H

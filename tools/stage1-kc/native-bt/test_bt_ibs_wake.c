// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Host ASan/UBSan unit test for X1BtH4 clean-room Qualcomm HCI-IBS TX wake gating,
// retry/timeout fail-safe flush, simultaneous wake collision, reset behavior, and
// B2 HCI error / LE advertising telemetry counters.

#include "X1BtH4.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAMES    32
#define MAX_FRAME_LEN 256

struct frame_log {
    size_t count;
    size_t lens[MAX_FRAMES];
    uint8_t data[MAX_FRAMES][MAX_FRAME_LEN];
};

struct mock_ctx {
    struct frame_log uart_tx;
    struct frame_log host_rx;
    uint64_t now_ms;
};

static int g_checks = 0;
#define CHECK(cond)                                                               \
    do {                                                                          \
        g_checks++;                                                               \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

static int mock_emit_uart(void *ctx, const uint8_t *data, size_t len)
{
    struct mock_ctx *m = (struct mock_ctx *)ctx;
    CHECK(m->uart_tx.count < MAX_FRAMES);
    CHECK(len <= MAX_FRAME_LEN);
    memcpy(m->uart_tx.data[m->uart_tx.count], data, len);
    m->uart_tx.lens[m->uart_tx.count] = len;
    m->uart_tx.count++;
    return 0;
}

static int mock_emit_host(void *ctx, const uint8_t *data, size_t len)
{
    struct mock_ctx *m = (struct mock_ctx *)ctx;
    CHECK(m->host_rx.count < MAX_FRAMES);
    CHECK(len <= MAX_FRAME_LEN);
    memcpy(m->host_rx.data[m->host_rx.count], data, len);
    m->host_rx.lens[m->host_rx.count] = len;
    m->host_rx.count++;
    return 0;
}

static uint64_t mock_now_ms(void *ctx)
{
    return ((struct mock_ctx *)ctx)->now_ms;
}

static void init_fixture(struct x1_bt_h4 *h4, struct mock_ctx *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    struct x1_bt_h4_ops ops = {
        .ctx = ctx,
        .emit_to_uart = mock_emit_uart,
        .emit_to_host = mock_emit_host,
        .now_ms = mock_now_ms,
        .trace = NULL,
        .lock_rules = NULL,
        .unlock_rules = NULL,
    };
    x1_bt_h4_init(h4, &ops, true, true, false);
}

// Case 1: IBS sleep (0xFE) -> TX wake (0xFD) -> hold until 0xFC (WAKE_ACK) -> frame emitted
static void test_case1_sleep_wake_ack_flush(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 100u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);
    CHECK(h4.peer_asleep);
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.stats.ibs_sleep_ind_rx == 1u);
    CHECK(ctx.host_rx.count == 0u);
    CHECK(ctx.uart_tx.count == 0u);

    const uint8_t hci_reset[4] = {0x01u, 0x03u, 0x0Cu, 0x00u};
    x1_bt_h4_feed_tx(&h4, hci_reset, sizeof(hci_reset));
    CHECK(x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(ctx.uart_tx.lens[0] == 1u && ctx.uart_tx.data[0][0] == 0xFDu);
    CHECK(h4.stats.ibs_wake_ind_tx == 1u);
    CHECK(h4.stats.ibs_wake_held == 1u);

    // Before retry interval (50 ms < 75 ms): still held, no extra 0xFD
    ctx.now_ms = 150u;
    CHECK(!x1_bt_h4_tick(&h4));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(h4.stats.ibs_wake_retries == 0u);

    // Controller responds with 0xFC (WAKE_ACK) -> held frame emitted immediately
    const uint8_t wake_ack = 0xFCu;
    x1_bt_h4_feed_rx(&h4, &wake_ack, 1u);
    CHECK(!h4.peer_asleep);
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.stats.ibs_wake_ack_rx == 1u);
    CHECK(h4.stats.ibs_wake_timeouts == 0u);
    CHECK(ctx.host_rx.count == 0u);
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.lens[1] == sizeof(hci_reset));
    CHECK(memcmp(ctx.uart_tx.data[1], hci_reset, sizeof(hci_reset)) == 0);

    // Next frame while awake goes straight to UART without 0xFD
    const uint8_t rd_ver[4] = {0x01u, 0x01u, 0x10u, 0x00u};
    x1_bt_h4_feed_tx(&h4, rd_ver, sizeof(rd_ver));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.lens[2] == sizeof(rd_ver));
    CHECK(memcmp(ctx.uart_tx.data[2], rd_ver, sizeof(rd_ver)) == 0);
    CHECK(h4.stats.ibs_wake_ind_tx == 1u);
}

// Case 2: Multiple frames queued while waiting for 0xFC preserve FIFO order
static void test_case2_multi_frame_fifo_order(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 500u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);

    const uint8_t cmd1[4] = {0x01u, 0x01u, 0x10u, 0x00u};
    const uint8_t acl2[7] = {0x02u, 0x40u, 0x20u, 0x02u, 0x00u, 0xAAu, 0x55u};
    x1_bt_h4_feed_tx(&h4, cmd1, sizeof(cmd1));
    x1_bt_h4_feed_tx(&h4, acl2, sizeof(acl2));

    CHECK(ctx.uart_tx.count == 1u);
    CHECK(ctx.uart_tx.lens[0] == 1u && ctx.uart_tx.data[0][0] == 0xFDu);
    CHECK(h4.stats.ibs_wake_held == 2u);

    const uint8_t wake_ack = 0xFCu;
    x1_bt_h4_feed_rx(&h4, &wake_ack, 1u);
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.lens[1] == sizeof(cmd1) && memcmp(ctx.uart_tx.data[1], cmd1, sizeof(cmd1)) == 0);
    CHECK(ctx.uart_tx.lens[2] == sizeof(acl2) && memcmp(ctx.uart_tx.data[2], acl2, sizeof(acl2)) == 0);
}

// Case 3: Retry cadence (75 ms) and delayed 0xFC recovery
static void test_case3_retry_and_delayed_ack(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 1000u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);

    const uint8_t cmd[4] = {0x01u, 0x09u, 0x10u, 0x00u};
    x1_bt_h4_feed_tx(&h4, cmd, sizeof(cmd));
    CHECK(ctx.uart_tx.count == 1u);

    ctx.now_ms = 1074u;
    CHECK(!x1_bt_h4_tick(&h4));
    CHECK(ctx.uart_tx.count == 1u);

    ctx.now_ms = 1075u;
    CHECK(x1_bt_h4_tick(&h4));
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.lens[1] == 1u && ctx.uart_tx.data[1][0] == 0xFDu);
    CHECK(h4.stats.ibs_wake_retries == 1u);

    ctx.now_ms = 1150u;
    CHECK(x1_bt_h4_tick(&h4));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.lens[2] == 1u && ctx.uart_tx.data[2][0] == 0xFDu);
    CHECK(h4.stats.ibs_wake_retries == 2u);
    CHECK(h4.stats.ibs_wake_timeouts == 0u);

    ctx.now_ms = 1160u;
    const uint8_t wake_ack = 0xFCu;
    x1_bt_h4_feed_rx(&h4, &wake_ack, 1u);
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.stats.ibs_wake_ind_tx == 3u);
    CHECK(h4.stats.ibs_wake_ack_rx == 1u);
    CHECK(h4.stats.ibs_wake_timeouts == 0u);
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(ctx.uart_tx.lens[3] == sizeof(cmd) && memcmp(ctx.uart_tx.data[3], cmd, sizeof(cmd)) == 0);
}

// Case 4: Timeout fallback (400 ms) emits held frame fail-safe when 0xFC never arrives
static void test_case4_timeout_failsafe_flush(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 2000u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);

    const uint8_t cmd[6] = {0x01u, 0x0Cu, 0x20u, 0x02u, 0x01u, 0x00u};
    x1_bt_h4_feed_tx(&h4, cmd, sizeof(cmd));
    CHECK(ctx.uart_tx.count == 1u);

    for (uint64_t t = 2025u; t <= 2375u; t += 25u) {
        ctx.now_ms = t;
        (void)x1_bt_h4_tick(&h4);
    }
    CHECK(x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.stats.ibs_wake_retries == 5u);
    CHECK(h4.stats.ibs_wake_timeouts == 0u);
    CHECK(ctx.uart_tx.count == 6u); // 1 initial 0xFD + 5 retry 0xFD

    ctx.now_ms = 2400u;
    CHECK(x1_bt_h4_tick(&h4));
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(!h4.peer_asleep);
    CHECK(h4.stats.ibs_wake_timeouts == 1u);
    CHECK(ctx.uart_tx.count == 7u);
    CHECK(ctx.uart_tx.lens[6] == sizeof(cmd) && memcmp(ctx.uart_tx.data[6], cmd, sizeof(cmd)) == 0);
}

// Case 5: Simultaneous wake collision (peer sends 0xFD while host awaits 0xFC)
static void test_case5_simultaneous_wake_collision(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 3000u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);

    const uint8_t cmd[4] = {0x01u, 0x03u, 0x0Cu, 0x00u};
    x1_bt_h4_feed_tx(&h4, cmd, sizeof(cmd));
    CHECK(ctx.uart_tx.count == 1u && ctx.uart_tx.data[0][0] == 0xFDu);

    // Peer sends 0xFD -> host sends 0xFC, keeps own TX frame held until peer sends 0xFC
    const uint8_t peer_wake = 0xFDu;
    x1_bt_h4_feed_rx(&h4, &peer_wake, 1u);
    CHECK(x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.stats.ibs_wake_ind_rx == 1u);
    CHECK(h4.stats.ibs_wake_ack_tx == 1u);
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.lens[1] == 1u && ctx.uart_tx.data[1][0] == 0xFCu);

    // Peer sends 0xFC -> held TX frame now flushes
    const uint8_t wake_ack = 0xFCu;
    x1_bt_h4_feed_rx(&h4, &wake_ack, 1u);
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.lens[2] == sizeof(cmd) && memcmp(ctx.uart_tx.data[2], cmd, sizeof(cmd)) == 0);
}

// Case 6: TTY reopen reset discards stale held TX while preserving peer_asleep; IBS disable bypasses gating
static void test_case6_reset_and_ibs_disable(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    ctx.now_ms = 4000u;

    const uint8_t sleep_ind = 0xFEu;
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);

    const uint8_t stale_cmd[4] = {0x01u, 0x01u, 0x10u, 0x00u};
    x1_bt_h4_feed_tx(&h4, stale_cmd, sizeof(stale_cmd));
    CHECK(x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(ctx.uart_tx.count == 1u);

    // TTY closed & reopened: reset clears stale queue, keeps peer_asleep=true
    x1_bt_h4_reset(&h4);
    CHECK(h4.peer_asleep);
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(h4.ibs_txq_len == 0u);

    // New session sends HCI_Reset -> fresh 0xFD -> 0xFC flushes ONLY new HCI_Reset
    const uint8_t new_cmd[4] = {0x01u, 0x03u, 0x0Cu, 0x00u};
    x1_bt_h4_feed_tx(&h4, new_cmd, sizeof(new_cmd));
    CHECK(ctx.uart_tx.count == 2u && ctx.uart_tx.data[1][0] == 0xFDu);

    const uint8_t wake_ack = 0xFCu;
    x1_bt_h4_feed_rx(&h4, &wake_ack, 1u);
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.lens[2] == sizeof(new_cmd) && memcmp(ctx.uart_tx.data[2], new_cmd, sizeof(new_cmd)) == 0);

    // Disabling IBS bypasses TX wake gating even when peer_asleep is true
    x1_bt_h4_feed_rx(&h4, &sleep_ind, 1u);
    CHECK(h4.peer_asleep);
    x1_bt_h4_set_ibs_enabled(&h4, false);
    x1_bt_h4_feed_tx(&h4, stale_cmd, sizeof(stale_cmd));
    CHECK(!x1_bt_h4_ibs_tx_waiting(&h4));
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(ctx.uart_tx.lens[3] == sizeof(stale_cmd) && memcmp(ctx.uart_tx.data[3], stale_cmd, sizeof(stale_cmd)) == 0);
}

// Case 7: IBS bytes inside event payloads are NOT stripped; HCI error & LE adv telemetry tracked
static void test_case7_payload_safety_and_telemetry(void)
{
    struct x1_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // CC for 0x2042 with error status 0x12 and 0xFC/0xFD/0xFE payload bytes
    const uint8_t cc_err[10] = {0x04u, 0x0Eu, 0x07u, 0x01u, 0x42u, 0x20u, 0x12u, 0xFCu, 0xFDu, 0xFEu};
    x1_bt_h4_feed_rx(&h4, cc_err, sizeof(cc_err));
    CHECK(h4.stats.ibs_stripped == 0u);
    CHECK(h4.stats.hci_err_count == 1u);
    CHECK(h4.stats.last_err_evt == 0x0Eu);
    CHECK(h4.stats.last_err_opcode == 0x2042u);
    CHECK(h4.stats.last_err_status == 0x12u);
    CHECK(ctx.host_rx.count == 1u && ctx.host_rx.lens[0] == sizeof(cc_err));

    // CS for 0x0401 with status 0x01 (Unknown HCI Command)
    const uint8_t cs_err[7] = {0x04u, 0x0Fu, 0x04u, 0x01u, 0x01u, 0x01u, 0x04u};
    x1_bt_h4_feed_rx(&h4, cs_err, sizeof(cs_err));
    CHECK(h4.stats.hci_err_count == 2u);
    CHECK(h4.stats.last_err_evt == 0x0Fu);
    CHECK(h4.stats.last_err_opcode == 0x0401u);
    CHECK(h4.stats.last_err_status == 0x01u);

    // LE Meta Adv Report (0x02) + Ext Adv Report (0x0D)
    const uint8_t le_adv[6] = {0x04u, 0x3Eu, 0x03u, 0x02u, 0x01u, 0x00u};
    const uint8_t le_ext[6] = {0x04u, 0x3Eu, 0x03u, 0x0Du, 0x01u, 0x00u};
    x1_bt_h4_feed_rx(&h4, le_adv, sizeof(le_adv));
    x1_bt_h4_feed_rx(&h4, le_ext, sizeof(le_ext));
    CHECK(h4.stats.rx_le_adv == 2u);
    CHECK(h4.stats.rx_evts == 4u);
}

int main(void)
{
    test_case1_sleep_wake_ack_flush();
    test_case2_multi_frame_fifo_order();
    test_case3_retry_and_delayed_ack();
    test_case4_timeout_failsafe_flush();
    test_case5_simultaneous_wake_collision();
    test_case6_reset_and_ibs_disable();
    test_case7_payload_safety_and_telemetry();
    printf("PASS: test_bt_ibs_wake (%d checks)\n", g_checks);
    return 0;
}

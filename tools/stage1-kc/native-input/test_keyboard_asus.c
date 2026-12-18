/* SPDX-License-Identifier: MIT */
/* Host unit test for dynamic keyboard report-ID detection, ASUS 0B05:4543 (196-byte rdesc,
 * RID 0x36/0x37/0x5A), Lenovo 83ED ITE (RID 0x32/0x33) regression, and Fn-key translation. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hid-keyboard.h"
#include "hid-rdesc.h"

struct event_rec {
    uint32_t page;
    uint32_t usage;
    uint32_t down;
};

struct event_log {
    struct event_rec items[64];
    unsigned count;
};

static void record_event(void *ctx, uint32_t page, uint32_t usage, uint32_t down)
{
    struct event_log *log = (struct event_log *)ctx;
    assert(log->count < 64u);
    log->items[log->count].page = page;
    log->items[log->count].usage = usage;
    log->items[log->count].down = down;
    log->count++;
}

/* Exact 196-byte HID report descriptor measured from ASUS Vivobook 14 X1407QA keyboard (0B05:4543). */
static const uint8_t kAsusX1407qaRdesc[196] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x36, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x03, 0x95, 0x05,
    0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x03,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0xdd, 0x05, 0x07, 0x19, 0x00, 0x29, 0xdd, 0x81, 0x00,
    0xc0, 0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x37, 0x19, 0x00, 0x2a, 0x3c, 0x02, 0x15, 0x00,
    0x26, 0x3c, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xc0, 0x06, 0x85, 0xff, 0x09, 0x68, 0xa1,
    0x01, 0x85, 0x39, 0x09, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x08, 0xb1, 0x00,
    0x85, 0x3a, 0x09, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x40, 0xb1, 0x00, 0xc0,
    0x06, 0x32, 0xff, 0x09, 0x83, 0xa1, 0x01, 0x85, 0x06, 0x19, 0x00, 0x2a, 0xff, 0x00, 0x15, 0x00,
    0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x12, 0xb1, 0x00, 0xc0, 0x06, 0x31, 0xff, 0x09, 0x76, 0xa1,
    0x01, 0x85, 0x5a, 0x19, 0x00, 0x2a, 0xff, 0x00, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95,
    0x05, 0x81, 0x00, 0x19, 0x00, 0x2a, 0xff, 0x00, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95,
    0x3f, 0xb1, 0x00, 0xc0
};

/* Minimal Lenovo Yoga Slim 7x ITE 048D:8987 keyboard + consumer descriptor (RID 0x32 / 0x33). */
static const uint8_t kLenovo83edRdesc[] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x32, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x03, 0x95, 0x05,
    0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x03,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0xdd, 0x05, 0x07, 0x19, 0x00, 0x29, 0xdd, 0x81, 0x00,
    0xc0, 0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x33, 0x19, 0x00, 0x2a, 0x3c, 0x02, 0x15, 0x00,
    0x26, 0x3c, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xc0
};

/* Non-keyboard mouse descriptor (must NOT be matched as a keyboard). */
static const uint8_t kMouseOnlyRdesc[] = {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x36, 0x05, 0x09, 0x19, 0x01, 0x29, 0x08, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x75, 0x08, 0x95, 0x07, 0x81, 0x06, 0xc0
};

static void test_asus_0b05_4543(void)
{
    struct hid_rdesc_info rinfo;
    uint8_t k_rid = 0, c_rid = 0, v_rid = 0;
    struct hid_kbd_state state;
    struct event_log log;

    assert(hid_rdesc_parse(kAsusX1407qaRdesc, sizeof(kAsusX1407qaRdesc), &rinfo) == HID_RDESC_OK);
    assert(rinfo.numbered == 1);
    assert(hid_rdesc_report_bytes(&rinfo, HID_REPORT_INPUT, 0x36) == 9u);
    assert(hid_rdesc_report_bytes(&rinfo, HID_REPORT_OUTPUT, 0x36) == 2u);
    assert(hid_rdesc_report_bytes(&rinfo, HID_REPORT_INPUT, 0x37) == 3u);
    assert(hid_rdesc_report_bytes(&rinfo, HID_REPORT_INPUT, 0x5a) == 6u);

    assert(hid_kbd_detect_layout(&rinfo, &k_rid, &c_rid, &v_rid) == 1);
    assert(k_rid == 0x36u);
    assert(c_rid == 0x37u);
    assert(v_rid == 0x5au);

    hid_kbd_init(&state, k_rid, c_rid);
    memset(&log, 0, sizeof(log));

    /* Press Left Shift (0xE1) + 'A' (0x04) via RID 0x36 */
    const uint8_t key_down[9] = {0x36, 0x02, 0x00, 0x04, 0, 0, 0, 0, 0};
    assert(hid_kbd_translate(&state, key_down, sizeof(key_down), record_event, &log) == HID_KBD_EVENTS);
    assert(log.count == 2u);
    assert(log.items[0].page == 0x07u && log.items[0].usage == 0xe1u && log.items[0].down == 1u);
    assert(log.items[1].page == 0x07u && log.items[1].usage == 0x04u && log.items[1].down == 1u);

    /* Lenovo RID 0x32 must be ignored when configured for ASUS 0x36 */
    const uint8_t wrong_rid[9] = {0x32, 0x00, 0x00, 0x05, 0, 0, 0, 0, 0};
    assert(hid_kbd_translate(&state, wrong_rid, sizeof(wrong_rid), record_event, &log) == HID_KBD_IGNORED);
    assert(log.count == 2u);

    /* Consumer Volume Up (0x00E9) via RID 0x37 */
    const uint8_t vol_up[3] = {0x37, 0xe9, 0x00};
    assert(hid_kbd_translate(&state, vol_up, sizeof(vol_up), record_event, &log) == HID_KBD_EVENTS);
    assert(log.count == 3u);
    assert(log.items[2].page == 0x0cu && log.items[2].usage == 0x00e9u && log.items[2].down == 1u);

    /* Release all must keep report IDs intact */
    hid_kbd_release_all(&state, record_event, &log);
    assert(log.count == 6u);
    assert(state.report_keys == 0x36u && state.report_consumer == 0x37u);

    /* Confirm 0x36 still works after release_all */
    const uint8_t key_b[9] = {0x36, 0x00, 0x00, 0x05, 0, 0, 0, 0, 0};
    assert(hid_kbd_translate(&state, key_b, sizeof(key_b), record_event, &log) == HID_KBD_EVENTS);
    assert(log.count == 7u);
    assert(log.items[6].page == 0x07u && log.items[6].usage == 0x05u && log.items[6].down == 1u);
    hid_kbd_release_all(&state, record_event, &log);

#if SNAP_I2C_HID_FNKEYS
    /* Fn-key translation on ASUS RID 0x36/0x37/0x5A */
    struct hid_fnkeys fn;
    assert(hid_fnkeys_init(&fn, HID_FNKEYS_TRANSLATE | HID_FNKEYS_HOST_LOCK) == HID_FNKEYS_OK);
    memset(&log, 0, sizeof(log));

    /* Report 0x5A brightness down (0x10) -> Apple top-case 0x00FF/0x0005 */
    const uint8_t fn_br_down[6] = {0x5a, 0x10, 0, 0, 0, 0};
    const uint8_t fn_none[6]    = {0x5a, 0x00, 0, 0, 0, 0};
    assert(hid_fnkeys_translate(&fn, &state, fn_br_down, sizeof(fn_br_down), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(hid_fnkeys_translate(&fn, &state, fn_none, sizeof(fn_none), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(log.count == 2u);
    assert(log.items[0].page == 0x00ffu && log.items[0].usage == 0x0005u && log.items[0].down == 1u);
    assert(log.items[1].page == 0x00ffu && log.items[1].usage == 0x0005u && log.items[1].down == 0u);

    /* Report 0x5A brightness up (0x20) -> 0x00FF/0x0004 */
    const uint8_t fn_br_up[6] = {0x5a, 0x20, 0, 0, 0, 0};
    assert(hid_fnkeys_translate(&fn, &state, fn_br_up, sizeof(fn_br_up), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(hid_fnkeys_translate(&fn, &state, fn_none, sizeof(fn_none), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(log.count == 4u);
    assert(log.items[2].page == 0x00ffu && log.items[2].usage == 0x0004u && log.items[2].down == 1u);
    assert(log.items[3].page == 0x00ffu && log.items[3].usage == 0x0004u && log.items[3].down == 0u);

    /* Report 0x36 key + Report 0x37 consumer through hid_fnkeys_translate */
    const uint8_t key_a[9]   = {0x36, 0x00, 0x00, 0x04, 0, 0, 0, 0, 0};
    const uint8_t key_rel[9] = {0x36, 0x00, 0x00, 0x00, 0, 0, 0, 0, 0};
    assert(hid_fnkeys_translate(&fn, &state, key_a, sizeof(key_a), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(hid_fnkeys_translate(&fn, &state, key_rel, sizeof(key_rel), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(log.count == 6u);
    assert(log.items[4].page == 0x07u && log.items[4].usage == 0x04u && log.items[4].down == 1u);
    assert(log.items[5].page == 0x07u && log.items[5].usage == 0x04u && log.items[5].down == 0u);

    const uint8_t cons_up[3]  = {0x37, 0xe9, 0x00};
    const uint8_t cons_rel[3] = {0x37, 0x00, 0x00};
    assert(hid_fnkeys_translate(&fn, &state, cons_up, sizeof(cons_up), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(hid_fnkeys_translate(&fn, &state, cons_rel, sizeof(cons_rel), record_event, &log, NULL, NULL) == HID_KBD_EVENTS);
    assert(log.count == 8u);
    assert(log.items[6].page == 0x0cu && log.items[6].usage == 0x00e9u && log.items[6].down == 1u);
    assert(log.items[7].page == 0x0cu && log.items[7].usage == 0x00e9u && log.items[7].down == 0u);
#endif
}

static void test_lenovo_83ed_regression(void)
{
    struct hid_rdesc_info rinfo;
    uint8_t k_rid = 0, c_rid = 0, v_rid = 0;
    struct hid_kbd_state state;
    struct event_log log;

    assert(hid_rdesc_parse(kLenovo83edRdesc, sizeof(kLenovo83edRdesc), &rinfo) == HID_RDESC_OK);
    assert(hid_kbd_detect_layout(&rinfo, &k_rid, &c_rid, &v_rid) == 1);
    assert(k_rid == 0x32u);
    assert(c_rid == 0x33u);
    assert(v_rid == 0x00u);

    /* Zero-initialized legacy state must still default to 0x32 / 0x33 */
    memset(&state, 0, sizeof(state));
    memset(&log, 0, sizeof(log));
    const uint8_t k32[9] = {0x32, 0x01, 0x00, 0x06, 0, 0, 0, 0, 0};
    const uint8_t c33[3] = {0x33, 0xe2, 0x00};
    assert(hid_kbd_translate(&state, k32, sizeof(k32), record_event, &log) == HID_KBD_EVENTS);
    assert(hid_kbd_translate(&state, c33, sizeof(c33), record_event, &log) == HID_KBD_EVENTS);
    assert(log.count == 3u);
    assert(log.items[0].page == 0x07u && log.items[0].usage == 0xe0u && log.items[0].down == 1u);
    assert(log.items[1].page == 0x07u && log.items[1].usage == 0x06u && log.items[1].down == 1u);
    assert(log.items[2].page == 0x0cu && log.items[2].usage == 0x00e2u && log.items[2].down == 1u);

    /* Non-keyboard descriptor must not match */
    assert(hid_rdesc_parse(kMouseOnlyRdesc, sizeof(kMouseOnlyRdesc), &rinfo) == HID_RDESC_OK);
    assert(hid_kbd_detect_layout(&rinfo, &k_rid, &c_rid, &v_rid) == 0);
    assert(k_rid == 0 && c_rid == 0 && v_rid == 0);
}

int main(void)
{
    test_asus_0b05_4543();
    test_lenovo_83ed_regression();
    puts("keyboard PASS: ASUS 0B05:4543 (0x36/0x37/0x5A, Fn-keys) + Lenovo 83ED (0x32/0x33) + non-kbd reject");
    return 0;
}

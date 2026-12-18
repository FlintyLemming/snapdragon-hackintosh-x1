/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1Gpr.h — Qualcomm Audio DSP General Packet Router (GPR) 24-byte codec.
 * Adapted from UniXNU-sheng (package/ShengGpr.h, BSD-2-Clause-Patent) for
 * Lenovo Yoga Slim 7x (X1E80100) bare-metal macOS 27.
 */
#ifndef X1_GPR_H
#define X1_GPR_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define X1_GPR_HEADER_BYTES        24u
#define X1_GPR_VERSION             0u
#define X1_GPR_DOMAIN_MODEM        1u
#define X1_GPR_DOMAIN_ADSP         2u
#define X1_GPR_DOMAIN_APPS         3u
#define X1_GPR_PORT_APM            1u
#define X1_GPR_PORT_PRM            2u
#define X1_GPR_OP_BASIC_RESULT     0x02001005u
#define X1_GPR_OP_APM_GET_SPF      0x01001021u
#define X1_GPR_OP_APM_SPF_STATE    0x02001007u
#define X1_GPR_MAX_PACKET          512u

typedef struct {
    uint32_t version, header_bytes, size;
    uint32_t dst_domain, src_domain, src_port, dst_port, token, opcode;
    const uint8_t *payload;
    uint32_t payload_bytes;
} X1GprPacket;

enum {
    X1GprOk = 0,
    X1GprShort = -1,
    X1GprBadVersion = -2,
    X1GprBadHeader = -3,
    X1GprBadSize = -4
};

uint32_t x1_gpr_encode(uint8_t *out, uint32_t capacity, const X1GprPacket *p,
                        const void *payload, uint32_t payload_bytes);
int x1_gpr_decode(const uint8_t *in, uint32_t length, X1GprPacket *p);
int x1_gpr_basic_result(const X1GprPacket *p, uint32_t *opcode, uint32_t *status);

#ifdef __cplusplus
}
#endif
#endif

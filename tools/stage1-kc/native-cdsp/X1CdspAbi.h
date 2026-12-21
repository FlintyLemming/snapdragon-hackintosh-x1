/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1CdspAbi.h: Shared kernel/userspace ABI for X1CdspNpu (Qualcomm X1E80100
 * Hexagon CDSP / 45 TOPS NPU FastRPC driver on bare-metal macOS 27).
 */
#ifndef X1_CDSP_ABI_H
#define X1_CDSP_ABI_H

#include <stdint.h>

#define X1_CDSP_SERVICE_NAME    "X1CdspNpu"
#define X1_CDSP_ABI_VERSION     1u
#define X1_CDSP_MAX_INVOKE_ARGS 16u

enum {
    X1CdspMethodGetInfo     = 0u,
    X1CdspMethodInitAttach  = 1u,
    X1CdspMethodInitCreate  = 2u,
    X1CdspMethodBufAlloc    = 3u,
    X1CdspMethodBufImport   = 4u,
    X1CdspMethodBufFree     = 5u,
    X1CdspMethodInvoke      = 6u,
    X1CdspMethodPerfVote    = 7u,
    X1CdspMethodAneDequeue  = 8u,
    X1CdspMethodAneComplete = 9u,
    X1CdspMethodSurfaceRW   = 10u,
};

#define X1_ANE_MAX_STRUCT 3584u

enum {
    X1CdspPdRoot    = 0u,
    X1CdspPdUser    = 1u,
    X1CdspPdSensors = 2u,
};

#define X1_CDSP_ATTR_UNSIGNED_MODULE (1u << 3)
#define X1_CDSP_MEM_FLAG_CONTIG      (1u << 0)
#define X1_CDSP_MEM_FLAG_STATIC_RO   (1u << 1)
#define X1_CDSP_MEM_FLAG_DSP_ONLY    (1u << 2)
#define X1_CDSP_IMPORT_IOSURFACE     (1u << 0)

struct X1CdspInfo {
    uint32_t abiVersion;
    uint32_t cdspReady;
    uint32_t glinkUp;
    uint32_t cbReg;
    uint32_t smmuBank;
    uint32_t sid;
    uint32_t pdMode;
    int32_t  clientId;
    uint64_t invokeCount;
    uint64_t mappedBytes;
};

struct X1CdspAttachArgs {
    uint32_t pd;          // X1CdspPdRoot / Sensors
    uint32_t reserved;
    int32_t  dspRet;
    int32_t  clientId;
};

struct X1CdspCreateArgs {
    uint64_t shellUserVa; // user buffer holding fastrpc_shell_unsigned_3 / _3
    uint32_t shellLen;
    uint32_t attrs;       // e.g. X1_CDSP_ATTR_UNSIGNED_MODULE
    uint32_t sigLen;
    uint32_t initMemBytes;// 0 -> auto max(4 MiB, shellLen * 4)
    char     comm[32];    // process name
    int32_t  dspRet;      // [out]
    int32_t  clientId;    // [out]
};

struct X1CdspBufAllocIn {
    uint64_t size;
    uint32_t flags;       // X1CdspMemFlagContig etc.
    uint32_t reserved;
};

struct X1CdspBufAllocOut {
    uint32_t bufId;
    uint32_t cpuToken;    // pass to IOConnectMapMemory(..., cpuToken, ...)
    uint64_t dspIova;     // 64-bit DSP address: ((uint64_t)cbReg << 32) | iova32
    uint64_t alignedSize;
};

struct X1CdspBufImportIn {
    uint64_t userVaOrSurfaceId; // user virtual address or IOSurfaceID when X1_CDSP_IMPORT_IOSURFACE
    uint64_t size;
    uint32_t flags;
    uint32_t reserved;
};

struct X1CdspBufImportOut {
    uint32_t bufId;
    uint32_t reserved;
    uint64_t dspIova;
    uint64_t alignedSize;
};

struct X1CdspBufFreeIn {
    uint32_t bufId;
    uint32_t reserved;
};

struct X1CdspInvokeArg {
    uint64_t ptr;         // user VA (inline) or offset within bufId (when bufId != 0)
    uint64_t length;
    uint32_t bufId;       // 0 = inline copy, != 0 = zero-copy mapped DMA buffer
    uint32_t attr;
};

struct X1CdspInvokeIn {
    uint32_t handle;
    uint32_t sc;
    uint32_t timeoutMs;
    uint32_t flags;
    struct X1CdspInvokeArg args[X1_CDSP_MAX_INVOKE_ARGS];
};

struct X1CdspInvokeOut {
    int32_t  dspRet;
    uint32_t reserved;
};

struct X1CdspPerfVoteIn {
    uint32_t enable;      // 1 = boost NSP + DDR BW floor, 0 = release
    uint32_t nspLevel;    // 0 = max
};

struct X1CdspSurfaceRWIn {
    uint32_t surfaceId;
    uint32_t op;          // 0 = read (IOSurface -> userVa), 1 = write (userVa -> IOSurface)
    uint64_t offset;
    uint64_t len;
    uint64_t userVa;
};

struct X1CdspSurfaceRWOut {
    uint64_t bytesDone;
    uint64_t surfaceCap;
};

struct X1CdspAneDequeueIn {
    uint32_t timeoutMs;
    uint32_t reserved;
};

struct X1CdspAneReq {
    uint64_t reqId;
    uint32_t pid;
    uint32_t ucType;
    uint32_t selector;
    uint32_t isAsync;
    uint32_t scalarInCnt;
    uint32_t structInSz;
    uint32_t structOutCap;
    uint32_t reserved;
    uint64_t scalarIn[16];
    uint8_t  structIn[X1_ANE_MAX_STRUCT];
};

struct X1CdspAneResp {
    uint64_t reqId;
    int32_t  kr;
    uint32_t sendAsync;
    int32_t  asyncStatus;
    uint32_t asyncRefCnt;
    uint32_t scalarOutCnt;
    uint32_t structOutSz;
    uint64_t scalarOut[16];
    uint64_t asyncRefs[16];
    uint8_t  structOut[X1_ANE_MAX_STRUCT];
};

#if defined(__cplusplus)
static_assert(sizeof(struct X1CdspAneReq) <= 4096u, "X1CdspAneReq exceeds inline IOKit 4KB limit");
static_assert(sizeof(struct X1CdspAneResp) <= 4096u, "X1CdspAneResp exceeds inline IOKit 4KB limit");
#else
_Static_assert(sizeof(struct X1CdspAneReq) <= 4096u, "X1CdspAneReq exceeds inline IOKit 4KB limit");
_Static_assert(sizeof(struct X1CdspAneResp) <= 4096u, "X1CdspAneResp exceeds inline IOKit 4KB limit");
#endif

#endif /* X1_CDSP_ABI_H */

// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1AdrenoService.h: Publishes NativeAdrenoGpuPublished IOService and
// NativeAdrenoUserClient implementing NativeAdrenoABI v2 for Turnip Darwin KMD.

#ifndef X1_ADRENO_SERVICE_H
#define X1_ADRENO_SERVICE_H

#include <stdint.h>

void x1AdrenoRecordSurfaceWrites(const uint64_t *pages, uint32_t count, bool complete,
                                  uint64_t fence, uint32_t ring);
void x1AdrenoServicePublish();
void x1AdrenoServiceRefreshTelemetry();
void x1AdrenoServicePeriodicTelemetry();

#endif // X1_ADRENO_SERVICE_H

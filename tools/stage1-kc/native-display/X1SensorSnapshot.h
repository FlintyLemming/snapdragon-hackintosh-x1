// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

namespace x1_frpc {
// Takes ownership of an open, read-only ADSP firmware handle. The 83ED sensor
// directory includes a 181 KiB INF. Bound the copy even if file metadata is bad.
static constexpr size_t kMaxSensorSnapshot = 256u * 1024u;
static inline uint8_t *snapshotSensorFile(void *handle, uint64_t size)
{
    uint8_t *data = nullptr;
    if (size && size <= kMaxSensorSnapshot) {
        const size_t length = static_cast<size_t>(size);
        data = static_cast<uint8_t *>(IOMallocZero(length));
        if (data && x1_adsp_fw_read(handle, 0, data, length) != 0) {
            IOFree(data, length);
            data = nullptr;
        }
    }
    x1_adsp_fw_close(handle);
    return data;
}
}

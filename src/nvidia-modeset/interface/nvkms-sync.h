/*
 * SPDX-FileCopyrightText: Copyright (c) 2017 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#if !defined(NVKMS_SYNC_H)
#define NVKMS_SYNC_H

#ifdef __cplusplus
extern "C" {
#endif

#include "nvtypes.h"

/* These functions are implemented in nvkms-lib. */

enum nvKmsNotifierStatus {
    NVKMS_NOTIFIER_STATUS_NOT_BEGUN,
    NVKMS_NOTIFIER_STATUS_BEGUN,
    NVKMS_NOTIFIER_STATUS_FINISHED,
};

struct nvKmsParsedNotifier {
    NvU64 timeStamp;
    NvBool timeStampValid;
    NvBool tearing;
    enum nvKmsNotifierStatus status;
    NvU8 presentCount;
};

static inline NvU32 nvKmsSizeOfNotifier(void) {
    return 16;
}

void nvKmsSetNotifier(NvU32 index, void *base, NvU64 timeStamp);

void nvKmsResetNotifier(NvU32 index, void *base);

void nvKmsParseNotifier(NvU32 index, const void *base,
                        struct nvKmsParsedNotifier *out);

struct nvKmsParsedSemaphore {
    NvU32 payload;
};

static inline NvU32 nvKmsSizeOfSemaphore(void) {
    return 16;
}

NvU32 nvKmsSemaphorePayloadOffset(void);

void nvKmsResetSemaphore(NvU32 index, void *base,
                         NvU32 payload);

void nvKmsParseSemaphore(NvU32 index, const void *base,
                         struct nvKmsParsedSemaphore *out);

#ifdef __cplusplus
};
#endif

#endif /* NVKMS_SYNC_H */

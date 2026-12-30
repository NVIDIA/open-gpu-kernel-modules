/* SPDX-License-Identifier: MIT */
#ifndef NVKMS_INDEX_H
#define NVKMS_INDEX_H
#include "nvkms-types.h"

struct NvKmsPerOpenDev;
NvBool nvixUser(const struct NvKmsPerOpenDev *openDev);
NvBool nvixValidEdid(const NVDpyEvoRec *d);
NvBool nvixEligible(const NVDispEvoRec *disp, NvU32 api, NvU32 hw,
                    const struct NvKmsFlipCommonParams *p);
NvBool nvixResolved(const NVFlipChannelEvoHwState *old,
                    const NVFlipChannelEvoHwState *next);
#endif

/* SPDX-License-Identifier: MIT */
/* Read live display state under the existing NVKMS semaphore only. */
#include "nvkms-index.h"
#include "class/clca7e.h"
#include "class/clca70.h"

/* VLV-91A8, as stored by the little-endian EDID parser on the test host. */
#define NVIX_VLV 0x9659U
#define NVIX_INDEX 0x91a8U
/* EDID 1.x base and extension blocks have equal size. */
#define NVIX_BLOCK 128U
#define NVIX_EXTENSIONS 126U
#define NVIX_VERSION 18U
#define NVIX_MANUFACTURER 8U
#define NVIX_PRODUCT 10U

static NvU32 ReadLe16(const NvU8 *p)
{
    return p[0] | ((NvU32)p[1] << 8);
}

/* Check the retained, parsed data on display query only. This cannot
 * authenticate a physical device or detect an upstream EDID emulator. */
NvBool nvixValidEdid(const NVDpyEvoRec *d)
{
    static const NvU8 header[] = {0, 255, 255, 255, 255, 255, 255, 0};
    const NvU8 *p = d->edid.buffer;
    size_t i;
    NvU8 sum = 0;

    if (!p || !d->parsedEdid.valid || d->edid.isNativeDID ||
        d->edid.length < NVIX_BLOCK ||
        d->edid.length != (1U + p[NVIX_EXTENSIONS]) * NVIX_BLOCK ||
        p[NVIX_VERSION] != 1 ||
        ReadLe16(p + NVIX_MANUFACTURER) != d->parsedEdid.info.manuf_id ||
        ReadLe16(p + NVIX_PRODUCT) != d->parsedEdid.info.product_id)
        return FALSE;
    for (i = 0; i < sizeof(header); ++i)
        if (p[i] != header[i])
            return FALSE;
    for (i = 0; i < d->edid.length; ++i) {
        sum += p[i];
        if (((i + 1) % NVIX_BLOCK == 0) && sum)
            return FALSE;
    }
    return TRUE;
}

static NvBool IndexModel(const NVDpyEvoRec *d)
{
    return d->parsedEdid.valid &&
           d->parsedEdid.info.manuf_id == NVIX_VLV &&
           d->parsedEdid.info.product_id == NVIX_INDEX;
}

/* Return no identity for clones or conflicting display objects. */
static const NVDpyEvoRec *SingleDpy(const NVDispEvoRec *disp, NvU32 mask)
{
    const NVDpyEvoRec *d, *found = NULL;

    if (!mask || (mask & (mask - 1)))
        return NULL;
    FOR_ALL_EVO_DPYS(d, disp->validDisplays, disp) {
        if (nvDpyIdToNvU32(d->id) != mask)
            continue;
        if (found)
            return NULL;
        found = d;
    }
    return found;
}

/* Never cache head identity. API active can mean request intent
 * even on a NONE timing. Require NONE independently at all three levels. */
static NvBool IndexRoute(const NVDispEvoRec *disp, NvU32 api, NvU32 hw)
{
    const NVDevEvoRec *dev = disp->pDevEvo;
    const NVDpyEvoRec *d, *other;
    const NVConnectorEvoRec *c;
    const NVEvoChannel *w;
    const NVDispApiHeadStateEvoRec *a;
    const NVDispHeadStateEvoRec *h;
    NvU32 mask, i;

    if (!dev->gpus || dev->displaylessHw ||
        dev->dispClass != NVCA70_DISPLAY || dev->numSubDevices != 1 ||
        dev->nDispEvo != 1 || disp->displayOwner != 0 ||
        dev->pDispEvo[0] != disp || dev->gpus[0].pDispEvo != disp ||
        dev->numApiHeads > ARRAY_LEN(disp->apiHeadState) ||
        dev->numHeads > ARRAY_LEN(disp->headState) ||
        api >= dev->numApiHeads || hw >= dev->numHeads)
        return FALSE;
    a = &disp->apiHeadState[api];
    h = &disp->headState[hw];
    w = dev->head[hw].layer[NVKMS_MAIN_LAYER];
    if (!dev->head[hw].numLayers || !w || !w->caps.vrrTearingFlips ||
        w->hwclass != NVCA7E_WINDOW_CHANNEL_DMA ||
        dev->numWindows > ARRAY_LEN(dev->window) ||
        w->instance >= dev->numWindows || dev->window[w->instance] != w ||
        dev->headForWindow[w->instance] != hw || a->hwHeadsMask != NVBIT(hw))
        return FALSE;
    mask = nvDpyIdListToNvU32(a->activeDpys);
    d = SingleDpy(disp, mask);
    if (!d || d->pDispEvo != disp || d->apiHead != api ||
        !nvDpyIdIsInDpyIdList(d->id, disp->connectedDisplays) ||
        !d->isVrHmd || d->internal || d->hotplugged || nvDpyEvoIsDPMST(d))
        return FALSE;
    if (!d->ixNativeEdid || !d->edid.buffer || d->edid.length < NVIX_BLOCK ||
        d->edid.length != (1U + d->edid.buffer[NVIX_EXTENSIONS]) * NVIX_BLOCK ||
        d->edid.isNativeDID || !IndexModel(d) ||
        ReadLe16(d->edid.buffer + NVIX_MANUFACTURER) != NVIX_VLV ||
        ReadLe16(d->edid.buffer + NVIX_PRODUCT) != NVIX_INDEX)
        return FALSE;
    c = d->pConnectorEvo;
    if (!c || c != h->pConnectorEvo || c->pDispEvo != disp ||
        c->type != NVKMS_CONNECTOR_TYPE_DP || c->dpSerializerEnabled ||
        c->signalFormat != NVKMS_CONNECTOR_SIGNAL_FORMAT_DP ||
        nvDpyIdToNvU32(c->displayId) != mask || h->activeRmId != mask)
        return FALSE;
    for (i = 0; i < dev->numApiHeads; ++i) {
        if (i != api && ((disp->apiHeadState[i].hwHeadsMask & NVBIT(hw)) ||
            nvDpyIdIsInDpyIdList(d->id, disp->apiHeadState[i].activeDpys)))
            return FALSE;
    }
    for (i = 0; i < dev->numHeads; ++i) {
        if (i != hw && (disp->headState[i].pConnectorEvo == c ||
                        disp->headState[i].activeRmId == mask ||
                        dev->head[i].layer[NVKMS_MAIN_LAYER] == w))
            return FALSE;
    }
    FOR_ALL_EVO_DPYS(other, disp->connectedDisplays, disp) {
        if (other != d && (IndexModel(other) || other->pConnectorEvo == c))
            return FALSE;
    }
    /* A HeadSurface worker can synthesize a request distinct from the
     * original client flip. Leave that path untouched. */
    if (disp->pHsChannel[api])
        return FALSE;
    if (a->timings.vrr.type != NVKMS_VRR_TYPE_NONE ||
        h->timings.vrr.type != NVKMS_VRR_TYPE_NONE)
        return FALSE;
    if (d->vrr.type != NVKMS_DPY_VRR_TYPE_NONE)
        return FALSE;
    return TRUE;
}

/* The caller requires a user flip, dirty main layer, effective VRR
 * permission and no deferred update. Reject cheap exclusions before
 * traversing any route. All pointers remain local to the proposal. */
NvBool nvixEligible(const NVDispEvoRec *disp, NvU32 api, NvU32 hw,
                    const struct NvKmsFlipCommonParams *p)
{
    const NVDevEvoRec *dev;
    const NVEvoSubDevHeadStateRec *prior;

    if (!disp || !p || !disp->pDevEvo)
        return FALSE;
    if (!p->allowVrr)
        return FALSE;
    if (!disp->pDevEvo->vrr.enabled)
        return FALSE;
    if (p->layer[NVKMS_MAIN_LAYER].skipPendingFlips)
        return FALSE;
    if (p->layer[NVKMS_MAIN_LAYER].tearing)
        return FALSE;
    /* A zero minimum interval does not imply a request to tear. Keep
     * positive intervals under the original NVIDIA policy. */
    if (p->layer[NVKMS_MAIN_LAYER].minPresentInterval != 0)
        return FALSE;
    if (p->layer[NVKMS_MAIN_LAYER].timeStamp)
        return FALSE;
    if (p->layer[NVKMS_MAIN_LAYER].perEyeStereoFlip ||
        (p->layer[NVKMS_MAIN_LAYER].surface.specified &&
         p->layer[NVKMS_MAIN_LAYER].surface.handle[NVKMS_RIGHT]))
        return FALSE;
    if (!p->layer[NVKMS_MAIN_LAYER].surface.specified ||
        !p->layer[NVKMS_MAIN_LAYER].surface.handle[NVKMS_LEFT])
        return FALSE;
    if (!IndexRoute(disp, api, hw))
        return FALSE;
    /* A specified field need not change its value. Even a required OLUT
     * reload can only force non-tearing again. Decline inconsistent prior
     * automatic LUT state; check resolved input/TMO transitions separately.
     * Do not predict or suppress any subsequent NVIDIA validation or work. */
    dev = disp->pDevEvo;
    prior = &dev->gpus[0].headState[hw];
    if (!prior->outputLut.fromOverride) {
        if (dev->lut.apiHead[api].curOutputLutEnabled) {
            NvU32 i = dev->lut.apiHead[api].curLUTIndex;

            if (i >= ARRAY_LEN(dev->lut.apiHead[api].LUT) ||
                !dev->lut.apiHead[api].LUT[i] ||
                prior->outputLut.pLutSurfaceEvo != dev->lut.apiHead[api].LUT[i] ||
                prior->outputLut.offset != offsetof(NVEvoLutDataRec, output))
                return FALSE;
        } else if (prior->outputLut.pLutSurfaceEvo || prior->outputLut.offset)
            return FALSE;
    }
    return TRUE;
}

/* A conservative subset of stable mono transitions. Require the exact
 * source format, even when two formats map to the same hardware format.
 * This only observes state. NVIDIA still runs its HAL and LUT checks. */
NvBool nvixResolved(const NVFlipChannelEvoHwState *old,
                    const NVFlipChannelEvoHwState *next)
{
    const NVSurfaceEvoRec *a = old->pSurfaceEvo[NVKMS_LEFT];
    const NVSurfaceEvoRec *b = next->pSurfaceEvo[NVKMS_LEFT];

    return a && b && !old->pSurfaceEvo[NVKMS_RIGHT] &&
        !next->pSurfaceEvo[NVKMS_RIGHT] && !next->tearing &&
        next->minPresentInterval == 0 && !next->timeStamp &&
        !old->perEyeStereoFlip && !next->perEyeStereoFlip &&
        old->sizeIn.width == next->sizeIn.width &&
        old->sizeIn.height == next->sizeIn.height &&
        old->sizeOut.width == next->sizeOut.width &&
        old->sizeOut.height == next->sizeOut.height &&
        a->format == b->format &&
        a->widthInPixels == b->widthInPixels &&
        a->heightInPixels == b->heightInPixels && a->layout == b->layout &&
        old->inputLut.pLutSurfaceEvo == next->inputLut.pLutSurfaceEvo &&
        old->inputLut.offset == next->inputLut.offset &&
        old->tmoLut.pLutSurfaceEvo == next->tmoLut.pLutSurfaceEvo &&
        old->tmoLut.offset == next->tmoLut.offset &&
        old->tmoSatCorrEnable == next->tmoSatCorrEnable;
}

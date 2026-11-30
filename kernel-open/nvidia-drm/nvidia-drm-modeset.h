/*
 * Copyright (c) 2016, NVIDIA CORPORATION. All rights reserved.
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#ifndef __NVIDIA_DRM_MODESET_H__
#define __NVIDIA_DRM_MODESET_H__

#include "nvidia-drm-conftest.h"

#if defined(NV_DRM_AVAILABLE)

#include "nvidia-drm-helper.h"
#include "nvkms-kapi.h"

struct drm_device;
struct nv_drm_crtc;
struct work_struct;

nv_drm_atomic_state_base_t *
nv_drm_atomic_state_alloc(struct drm_device *dev);
void nv_drm_atomic_state_clear(nv_drm_atomic_state_base_t *state);
void nv_drm_atomic_state_free(nv_drm_atomic_state_base_t *state);

int nv_drm_atomic_check(struct drm_device *dev,
                        nv_drm_atomic_state_base_t *state);

int nv_drm_atomic_commit(struct drm_device *dev,
                         nv_drm_atomic_state_base_t *state, bool nonblock);


void nv_drm_handle_flip_occurred(struct nv_drm_device *nv_dev,
                                 const struct NvKmsKapiEventFlipOccurred *event);
void nv_drm_complete_held_flip(struct nv_drm_crtc *nv_crtc);
void nv_drm_record_scanout(struct nv_drm_crtc *nv_crtc, u64 gpu_time,
                           ktime_t time, u32 raster_count);
void nv_drm_flip_vblank_timeout(struct work_struct *work);
void nv_drm_set_flip_vblank_stopped(struct nv_drm_crtc *nv_crtc, bool stopped);

int nv_drm_shut_down_all_crtcs(struct drm_device *dev);

#endif /* NV_DRM_AVAILABLE */

#endif /* __NVIDIA_DRM_MODESET_H__ */

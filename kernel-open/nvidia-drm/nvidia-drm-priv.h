/*
 * Copyright (c) 2015-2026, NVIDIA CORPORATION. All rights reserved.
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

#ifndef __NVIDIA_DRM_PRIV_H__
#define __NVIDIA_DRM_PRIV_H__

#include "nvidia-drm-conftest.h" /* NV_DRM_AVAILABLE */

#if defined(NV_DRM_AVAILABLE)

#if defined(NV_DRM_DRMP_H_PRESENT)
#include <drm/drmP.h>
#endif
#include <drm/drm_print.h>

#include <drm/drm_device.h>
#include <drm/drm_gem.h>

#include "nvidia-drm-os-interface.h"

#include "nvkms-kapi.h"

#define NV_DRM_LOG_ERR(__fmt, ...) \
    DRM_ERROR("[nvidia-drm] " __fmt "\n", ##__VA_ARGS__)

/*
 * DRM_WARN() was added in v4.9 by kernel commit
 * 30b0da8d556e65ff935a56cd82c05ba0516d3e4a
 *
 * Before this commit, only DRM_INFO and DRM_ERROR were defined and
 * DRM_INFO(fmt, ...) was defined as
 * printk(KERN_INFO "[" DRM_NAME "] " fmt, ##__VA_ARGS__). So, if
 * DRM_WARN is undefined this defines NV_DRM_LOG_WARN following the
 * same pattern as DRM_INFO.
 */
#ifdef DRM_WARN
#define NV_DRM_LOG_WARN(__fmt, ...) \
    DRM_WARN("[nvidia-drm] " __fmt "\n", ##__VA_ARGS__)
#else
#define NV_DRM_LOG_WARN(__fmt, ...) \
    printk(KERN_WARNING "[" DRM_NAME "] [nvidia-drm] " __fmt "\n", ##__VA_ARGS__)
#endif

#define NV_DRM_LOG_INFO(__fmt, ...) \
    DRM_INFO("[nvidia-drm] " __fmt "\n", ##__VA_ARGS__)

#define NV_DRM_DEV_LOG_INFO(__dev, __fmt, ...) \
    NV_DRM_LOG_INFO("[GPU ID 0x%08x] " __fmt, __dev->gpu_info.gpu_id, ##__VA_ARGS__)

#define NV_DRM_DEV_LOG_WARN(__dev, __fmt, ...) \
    NV_DRM_LOG_WARN("[GPU ID 0x%08x] " __fmt, __dev->gpu_info.gpu_id, ##__VA_ARGS__)

#define NV_DRM_DEV_LOG_ERR(__dev, __fmt, ...) \
    NV_DRM_LOG_ERR("[GPU ID 0x%08x] " __fmt, __dev->gpu_info.gpu_id, ##__VA_ARGS__)

#define NV_DRM_WARN(__condition) WARN_ON((__condition))

#define NV_DRM_DEBUG_DRIVER(__fmt, ...) \
    DRM_DEBUG_DRIVER("[nvidia-drm] " __fmt "\n", ##__VA_ARGS__)

#define NV_DRM_DEV_DEBUG_DRIVER(__dev, __fmt, ...) \
    DRM_DEBUG_DRIVER("[GPU ID 0x%08x] " __fmt,     \
                     __dev->gpu_info.gpu_id, ##__VA_ARGS__)

enum nv_drm_input_color_space {
    NV_DRM_INPUT_COLOR_SPACE_NONE,
    NV_DRM_INPUT_COLOR_SPACE_SCRGB_LINEAR,
    NV_DRM_INPUT_COLOR_SPACE_BT2100_PQ,
    NV_DRM_INPUT_COLOR_SPACE_MAX
};

enum nv_drm_dithering_mode {
    NV_DRM_DITHERING_MODE_AUTO = 0,
    NV_DRM_DITHERING_MODE_OFF,
    NV_DRM_DITHERING_MODE_STATIC_2X2,
    NV_DRM_DITHERING_MODE_DYNAMIC_2X2,
    NV_DRM_DITHERING_MODE_TEMPORAL,
    NV_DRM_DITHERING_MODE_ON,
    NV_DRM_DITHERING_MODE_MAX
};

enum nv_drm_connector_color_format {
    NV_DRM_CONNECTOR_COLOR_FORMAT_AUTO = 0,
    NV_DRM_CONNECTOR_COLOR_FORMAT_RGB,
    NV_DRM_CONNECTOR_COLOR_FORMAT_YCbCr422,
    NV_DRM_CONNECTOR_COLOR_FORMAT_YCbCr444,
};

enum nv_drm_connector_output_bpc {
    NV_DRM_CONNECTOR_OUTPUT_BPC_AUTO = 0,
    NV_DRM_CONNECTOR_OUTPUT_BPC_6,
    NV_DRM_CONNECTOR_OUTPUT_BPC_8,
    NV_DRM_CONNECTOR_OUTPUT_BPC_10,
    NV_DRM_CONNECTOR_OUTPUT_BPC_12,
};

struct nv_drm_dynamic_display_event {
    struct list_head head;
    NvKmsKapiDisplay hDisplay;
};

struct nv_drm_device {
    nv_gpu_info_t gpu_info;
    MIGDeviceId gpu_mig_device;

    struct drm_device *dev;

    struct NvKmsKapiDevice *pDevice;

    /*
     * Lock to protect drm-subsystem and fields of this structure
     * from concurrent access.
     *
     * Do not hold this lock if some lock from core drm-subsystem
     * is already held, locking order should be like this -
     *
     *   mutex_lock(nv_drm_device::lock);
     *     ....
     *     mutex_lock(drm_device::mode_config::lock);
     *     ....
     *     .......
     *     mutex_unlock(drm_device::mode_config::lock);
     *     ........
     *     ..
     *     mutex_lock(drm_device::struct_mutex);
     *     ....
     *     ........
     *     mutex_unlock(drm_device::struct_mutex);
     *     ..
     *   mutex_unlock(nv_drm_device::lock);
     */
    struct mutex lock;

    NvU32 pitchAlignment;

    NvU8 genericPageKind;
    NvU8 pageKindGeneration;
    NvU8 sectorLayout;
    NvU64 modifiers[6 /* block linear */ + 1 /* linear */ + 1 /* terminator */];

    struct delayed_work hotplug_event_work;
    struct delayed_work content_protection_event_work;

    /**
     * @dynamic_display_event_work:
     *
     * Adds the encoders for displays whose dynamic (MST) connection events
     * were recorded by the NVKMS event thread.  Creating an encoder takes DRM
     * locks, so it must not run on the event thread.
     */
    struct delayed_work dynamic_display_event_work;

    /**
     * @dynamic_display_lock:
     *
     * Protects @dynamic_display_list.  The NVKMS event thread appends the
     * display handles of the dynamic connection events it receives, and
     * dynamic_display_event_work drains the list.
     */
    spinlock_t dynamic_display_lock;
    struct list_head dynamic_display_list;

    /**
     * @cp_lock:
     *
     * Protects the content protection fields of every nv_drm_connector
     * (cp, cp_event_pending, cp_topology and cp_topology_pending).
     *
     * The NVKMS event thread records these fields and then queues
     * content_protection_event_work, which publishes them.  The event thread
     * must never wait for a DRM lock, because a blocking atomic commit can
     * hold one while waiting for a flip event that only this thread delivers.
     *
     * Lock order: dev->mode_config.connection_mutex before cp_lock.  cp_lock
     * is never held while waiting for a DRM lock.
     */
    struct mutex cp_lock;

    /**
     * @encoder_lock:
     *
     * Serializes encoder lookup in the display event handlers with the
     * insertion and removal of encoders.  Encoders are normally added at
     * load, but a dynamic display connection adds one at runtime from
     * dynamic_display_event_work.
     *
     * An encoder is only visible to the event handlers once its
     * nv_connector is set; both that assignment and the encoder list
     * insertion happen under this lock.  The lookup helpers never return an
     * encoder whose nv_connector is still NULL.
     *
     * The NVKMS event thread holds this lock while looking up an encoder, so
     * it must not be held while waiting for any DRM modeset lock.  In
     * particular, nv_connector is not assigned under mode_config.mutex.
     */
    struct mutex encoder_lock;

    atomic_t enable_event_handling;

    /**
     * @flip_event_wq:
     *
     * The wait queue on which nv_drm_atomic_commit_internal() sleeps until
     * next flip event occurs.
     */
    wait_queue_head_t flip_event_wq;

    NvU64 semsurf_stride;
    NvU64 semsurf_max_submitted_offset;

    NvBool hasVideoMemory;

    NvBool contiguousPhysicalMappings;

    NvBool supportsSyncpts;
    NvBool supportsColorPassthrough;
    NvBool isSocDgpuDisplayNeedingWar;
    NvBool subOwnershipGranted;
    NvBool hasFramebufferConsole;

    struct drm_property *nv_out_fence_property;
    struct drm_property *nv_input_colorspace_property;
    struct drm_property *nv_hdcp_level_property;

    struct {
        NvU32 count;
        NvU32 next_index;
    } display_semaphores;

#if defined(NV_DRM_HAS_HDR_OUTPUT_METADATA)
    struct drm_property *nv_hdr_output_metadata_property;
#endif
    struct drm_property *nv_hdcp_topology_property;

    struct drm_property *nv_plane_lms_ctm_property;
    struct drm_property *nv_plane_lms_to_itp_ctm_property;
    struct drm_property *nv_plane_itp_to_lms_ctm_property;
    struct drm_property *nv_plane_blend_ctm_property;

    struct drm_property *nv_plane_degamma_tf_property;
    struct drm_property *nv_plane_degamma_lut_property;
    struct drm_property *nv_plane_degamma_lut_size_property;
    struct drm_property *nv_plane_degamma_multiplier_property;

    struct drm_property *nv_plane_tmo_lut_property;
    struct drm_property *nv_plane_tmo_lut_size_property;
    struct drm_property *nv_plane_tmo_sat_corr_enable_property;

    struct drm_property *nv_plane_color_passthrough_property;

    struct drm_property *nv_crtc_regamma_tf_property;
    struct drm_property *nv_crtc_regamma_lut_property;
    struct drm_property *nv_crtc_regamma_lut_size_property;
    struct drm_property *nv_crtc_regamma_divisor_property;

    struct drm_property *nv_crtc_color_passthrough_property;

    struct drm_property *nv_connector_dithering_mode_property;

    struct drm_property *nv_connector_color_format_property;
    struct drm_property *nv_connector_output_bpc_property;

    struct drm_property *nv_connector_hdmi_vsif_metadata_property;

    struct drm_property *nv_connector_allm_capable_property;
    struct drm_property *nv_connector_allm_mode_property;

    struct nv_drm_device *next;

    NvU64 vtFbBaseAddress;
    NvU64 vtFbSize;

    nv_drm_workthread vblank_worker;

    struct mutex drm_lut_surface_pool_mutex;
    struct list_head drm_lut_surface_pool;
};

static inline NvU32 nv_drm_next_display_semaphore(
    struct nv_drm_device *nv_dev)
{
    NvU32 current_index = nv_dev->display_semaphores.next_index++;

    if (nv_dev->display_semaphores.next_index >=
        nv_dev->display_semaphores.count) {
        nv_dev->display_semaphores.next_index = 0;
    }

    return current_index;
}

static inline struct nv_drm_device *to_nv_device(
    struct drm_device *dev)
{
    return dev->dev_private;
}

extern const struct NvKmsKapiFunctionsTable* const nvKms;

#endif /* defined(NV_DRM_AVAILABLE) */

#endif /* __NVIDIA_DRM_PRIV_H__ */

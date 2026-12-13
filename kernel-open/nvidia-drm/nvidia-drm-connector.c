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

#include "nvidia-drm-conftest.h" /* NV_DRM_AVAILABLE */

#if defined(NV_DRM_AVAILABLE)

#include "nvidia-drm-helper.h"
#include "nvidia-drm-priv.h"
#include "nvidia-drm-connector.h"
#include "nvidia-drm-crtc.h"
#include "nvidia-drm-utils.h"
#include "nvidia-drm-encoder.h"
#include "nv_drm_common_ioctl.h"

/*
 * Commit fcd70cd36b9b ("drm: Split out drm_probe_helper.h")
 * moves a number of helper function definitions from
 * drm/drm_crtc_helper.h to a new drm_probe_helper.h.
 */
#if defined(NV_DRM_DRM_PROBE_HELPER_H_PRESENT)
#include <drm/drm_probe_helper.h>
#endif
#include <drm/drm_crtc_helper.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_edid.h>
#include <drm/drm_sysfs.h>

static void nv_drm_connector_set_allm_capable(struct nv_drm_connector *nv_connector,
                                              NvBool allmCapable);

/*
 * Dithering support requires connector atomic_check, which we only enable on
 * kernels with HDR metadata support (v5.14+). This serves as a proxy for
 * "new enough kernel" with the new atomic_check signature that takes
 * drm_atomic_state.
 */
#if defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT)
static int
nv_drm_connector_translate_dither_mode(enum nv_drm_dithering_mode mode,
                                       enum NvKmsDpyAttributeRequestedDitheringValue *state,
                                       enum NvKmsDpyAttributeRequestedDitheringModeValue *hw_mode)
{
    switch (mode) {
    case NV_DRM_DITHERING_MODE_AUTO:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_AUTO;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_AUTO;
        break;
    case NV_DRM_DITHERING_MODE_OFF:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_DISABLED;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_AUTO;
        break;
    case NV_DRM_DITHERING_MODE_STATIC_2X2:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_ENABLED;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_STATIC_2X2;
        break;
    case NV_DRM_DITHERING_MODE_DYNAMIC_2X2:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_ENABLED;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_DYNAMIC_2X2;
        break;
    case NV_DRM_DITHERING_MODE_TEMPORAL:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_ENABLED;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_TEMPORAL;
        break;
    case NV_DRM_DITHERING_MODE_ON:
        *state = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_ENABLED;
        *hw_mode = NV_KMS_DPY_ATTRIBUTE_REQUESTED_DITHERING_MODE_AUTO;
        break;
    default:
        return -EINVAL;
    }

    return 0;
}

static int
nv_drm_connector_translate_color_format(enum nv_drm_connector_color_format fmt,
                                        NvU32 *nvkms_fmt)
{
    switch (fmt) {
    case NV_DRM_CONNECTOR_COLOR_FORMAT_AUTO:
        *nvkms_fmt = NV_KMS_DPY_ATTRIBUTE_REQUESTED_COLOR_FORMAT_UNKNOWN;
        return 0;
    case NV_DRM_CONNECTOR_COLOR_FORMAT_RGB:
        *nvkms_fmt = NV_KMS_DPY_ATTRIBUTE_REQUESTED_COLOR_FORMAT_RGB;
        return 0;
    case NV_DRM_CONNECTOR_COLOR_FORMAT_YCbCr422:
        *nvkms_fmt = NV_KMS_DPY_ATTRIBUTE_REQUESTED_COLOR_FORMAT_YCbCr422;
        return 0;
    case NV_DRM_CONNECTOR_COLOR_FORMAT_YCbCr444:
        *nvkms_fmt = NV_KMS_DPY_ATTRIBUTE_REQUESTED_COLOR_FORMAT_YCbCr444;
        return 0;
    }
    return -EINVAL;
}

static int
nv_drm_connector_translate_output_bpc(enum nv_drm_connector_output_bpc bpc,
                                      NvU32 *nvkms_bpc)
{
    switch (bpc) {
    case NV_DRM_CONNECTOR_OUTPUT_BPC_AUTO:
        *nvkms_bpc = NV_KMS_DPY_ATTRIBUTE_CURRENT_COLOR_BPC_UNKNOWN;
        return 0;
    case NV_DRM_CONNECTOR_OUTPUT_BPC_6:
        *nvkms_bpc = NV_KMS_DPY_ATTRIBUTE_CURRENT_COLOR_BPC_6;
        return 0;
    case NV_DRM_CONNECTOR_OUTPUT_BPC_8:
        *nvkms_bpc = NV_KMS_DPY_ATTRIBUTE_CURRENT_COLOR_BPC_8;
        return 0;
    case NV_DRM_CONNECTOR_OUTPUT_BPC_10:
        *nvkms_bpc = NV_KMS_DPY_ATTRIBUTE_CURRENT_COLOR_BPC_10;
        return 0;
    case NV_DRM_CONNECTOR_OUTPUT_BPC_12:
        *nvkms_bpc = NV_KMS_DPY_ATTRIBUTE_CURRENT_COLOR_BPC_12;
        return 0;
    }
    return -EINVAL;
}
#endif /* NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT */

#if IS_ENABLED(CONFIG_I2C)
static int nv_drm_mst_ddc_xfer(struct i2c_adapter *adapter,
                              struct i2c_msg *msgs, int num)
{
    struct nv_drm_connector *nv_connector =
        container_of(adapter, struct nv_drm_connector, mst_ddc);
    struct nv_drm_device *nv_dev = to_nv_device(nv_connector->base.dev);
    struct NvKmsMstI2cTransfer transfer = { };
    const unsigned int supported_i2c_flags = I2C_M_RD
#if defined(I2C_M_DMA_SAFE)
        | I2C_M_DMA_SAFE
#endif
        ;
    const struct i2c_msg *write = NULL;
    struct i2c_msg *read = NULL;
    int i;

    /* The adapter quirks already limit message count, order and length. */
    for (i = 0; i < num; i++) {
        if (msgs[i].flags & ~supported_i2c_flags) {
            return -EOPNOTSUPP;
        }
    }
    if (msgs[0].flags & I2C_M_RD) {
        read = &msgs[0];
    } else {
        write = &msgs[0];
        if (num == 2) {
            read = &msgs[1];
        }
    }
    if (write != NULL) {
        transfer.writeAddress = write->addr;
        transfer.writeSize = write->len;
        memcpy(transfer.writeData, write->buf, write->len);
    }
    if (read != NULL) {
        transfer.readAddress = read->addr;
        transfer.readSize = read->len;
    }
    if (!nvKms->mstI2cTransfer(nv_dev->pDevice,
                              READ_ONCE(nv_connector->mst_ddc_display), &transfer)) {
        return -EIO;
    }
    if (read != NULL) {
        memcpy(read->buf, transfer.readData, read->len);
    }
    return num;
}

static u32 nv_drm_mst_ddc_functionality(struct i2c_adapter *adapter)
{
    return I2C_FUNC_I2C | I2C_FUNC_SMBUS_EMUL;
}

static const struct i2c_algorithm nv_drm_mst_ddc_algo = {
    .master_xfer = nv_drm_mst_ddc_xfer,
    .functionality = nv_drm_mst_ddc_functionality,
};

static const struct i2c_adapter_quirks nv_drm_mst_ddc_quirks = {
    .flags = I2C_AQ_COMB_WRITE_THEN_READ
#if defined(I2C_AQ_NO_ZERO_LEN)
        | I2C_AQ_NO_ZERO_LEN
#endif
        ,
    .max_num_msgs = 2,
    .max_write_len = NVKMS_MST_I2C_MAX_DATA,
    .max_read_len = NVKMS_MST_I2C_MAX_DATA,
    .max_comb_1st_msg_len = NVKMS_MST_I2C_MAX_DATA,
    .max_comb_2nd_msg_len = NVKMS_MST_I2C_MAX_DATA,
};

static void nv_drm_mst_ddc_init(struct nv_drm_connector *nv_connector,
                               NvU32 hDisplay)
{
    struct drm_connector *connector = &nv_connector->base;
    struct i2c_adapter *adapter = &nv_connector->mst_ddc;
    int ret;

    /* Only MST sinks lack a DDC path of their own. */
    if (nv_connector->type != NVKMS_CONNECTOR_TYPE_DP ||
        nv_connector->dpAddress[0] == '\0') {
        return;
    }

    nv_connector->mst_ddc_display = hDisplay;
    adapter->owner = THIS_MODULE;
    adapter->algo = &nv_drm_mst_ddc_algo;
    adapter->quirks = &nv_drm_mst_ddc_quirks;
    adapter->dev.parent = connector->dev->dev;
    /* Match the DRM MST adapter name recognized by existing DDC clients. */
    snprintf(adapter->name, sizeof(adapter->name), "DPMST");
    ret = i2c_add_adapter(adapter);
    if (ret != 0) {
        NV_DRM_LOG_ERR("Failed to register MST DDC adapter: %d", ret);
        return;
    }
    connector->ddc = adapter;
}

static void nv_drm_mst_ddc_fini(struct nv_drm_connector *nv_connector)
{
    if (nv_connector->base.ddc == &nv_connector->mst_ddc) {
        i2c_del_adapter(&nv_connector->mst_ddc);
        nv_connector->base.ddc = NULL;
    }
}
#else
static void nv_drm_mst_ddc_init(struct nv_drm_connector *nv_connector,
                               NvU32 hDisplay) { }
static void nv_drm_mst_ddc_fini(struct nv_drm_connector *nv_connector) { }
#endif

static void nv_drm_connector_destroy(struct drm_connector *connector)
{
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);

    drm_connector_unregister(connector);
    nv_drm_mst_ddc_fini(nv_connector);

    drm_connector_cleanup(connector);

    if (nv_connector->edid != NULL) {
        nv_drm_free(nv_connector->edid);
    }

    drm_property_blob_put(nv_connector->hdcp_topology_blob);

    nv_drm_free(nv_connector);
}

static bool
__nv_drm_detect_encoder(struct NvKmsKapiDynamicDisplayParams *pDetectParams,
                        struct drm_connector *connector,
                        struct drm_encoder *encoder)
{
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);
    struct drm_device *dev = connector->dev;
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    struct nv_drm_encoder *nv_encoder;

    /*
     * DVI-I connectors can drive both digital and analog
     * encoders.  If a digital connection has been forced then
     * skip analog encoders.
     */

    if (connector->connector_type == DRM_MODE_CONNECTOR_DVII &&
        connector->force == DRM_FORCE_ON_DIGITAL &&
        encoder->encoder_type == DRM_MODE_ENCODER_DAC) {
        return false;
    }

    nv_encoder = to_nv_encoder(encoder);

    memset(pDetectParams, 0, sizeof(*pDetectParams));

    pDetectParams->handle = nv_encoder->hDisplay;

    switch (connector->force) {
        case DRM_FORCE_ON:
        case DRM_FORCE_ON_DIGITAL:
            pDetectParams->forceConnected = NV_TRUE;
            break;
        case DRM_FORCE_OFF:
            pDetectParams->forceDisconnected = NV_TRUE;
            break;
        case DRM_FORCE_UNSPECIFIED:
            break;
    }

#if defined(NV_DRM_CONNECTOR_HAS_OVERRIDE_EDID)
    if (connector->override_edid) {
#else
    if (drm_edid_override_connector_update(connector) > 0) {
#endif
        const struct drm_property_blob *edid = connector->edid_blob_ptr;

        if (edid->length <= sizeof(pDetectParams->edid.buffer)) {
            memcpy(pDetectParams->edid.buffer, edid->data, edid->length);
            pDetectParams->edid.bufferSize = edid->length;
            pDetectParams->overrideEdid = NV_TRUE;
        } else {
            WARN_ON(edid->length >
                    sizeof(pDetectParams->edid.buffer));
        }
    }

    if (!nvKms->getDynamicDisplayInfo(nv_dev->pDevice, pDetectParams)) {
        NV_DRM_DEV_LOG_ERR(
            nv_dev,
            "Failed to detect display state");
        return false;
    }

    dev->mode_config.max_width  = pDetectParams->maxWidthInPixels;
    dev->mode_config.max_height = pDetectParams->maxHeightInPixels;

#if defined(NV_DRM_CONNECTOR_HAS_VRR_CAPABLE_PROPERTY)
    drm_connector_attach_vrr_capable_property(&nv_connector->base);
    drm_connector_set_vrr_capable_property(&nv_connector->base, pDetectParams->vrrSupported ? true : false);
#endif

    nv_drm_connector_set_allm_capable(nv_connector,
                                      pDetectParams->allmCapable);

    if (pDetectParams->connected) {
        if (!pDetectParams->overrideEdid && pDetectParams->edid.bufferSize) {

            if ((nv_connector->edid = nv_drm_calloc(
                        1,
                        pDetectParams->edid.bufferSize)) != NULL) {

                memcpy(nv_connector->edid,
                       pDetectParams->edid.buffer,
                       pDetectParams->edid.bufferSize);
            } else {
                NV_DRM_LOG_ERR("Out of Memory");
            }
        }

        return true;
    }

    return false;
}

static enum drm_connector_status __nv_drm_connector_detect_internal(
    struct drm_connector *connector)
{
    struct drm_device *dev = connector->dev;
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);

    enum drm_connector_status status = connector_status_disconnected;

    struct drm_encoder *detected_encoder = NULL;
    struct nv_drm_encoder *nv_detected_encoder = NULL;
    struct drm_encoder *encoder;

    struct NvKmsKapiDynamicDisplayParams *pDetectParams = NULL;

    BUG_ON(!mutex_is_locked(&dev->mode_config.mutex));

    if (nv_connector->edid != NULL) {
        nv_drm_free(nv_connector->edid);
        nv_connector->edid = NULL;
    }

    nv_drm_connector_set_allm_capable(nv_connector, NV_FALSE);

    if ((pDetectParams = nv_drm_calloc(
                1,
                sizeof(*pDetectParams))) == NULL) {
        WARN_ON(pDetectParams == NULL);
        goto done;
    }

    nv_drm_connector_for_each_possible_encoder(connector, encoder) {
        if (__nv_drm_detect_encoder(pDetectParams, connector, encoder)) {
            detected_encoder = encoder;
            break;
        }
    } nv_drm_connector_for_each_possible_encoder_end;

    if (detected_encoder == NULL) {
        goto done;
    }

    nv_detected_encoder = to_nv_encoder(detected_encoder);

    status = connector_status_connected;

    nv_connector->nv_detected_encoder = nv_detected_encoder;

    if (nv_connector->type == NVKMS_CONNECTOR_TYPE_DVI_I) {
        drm_object_property_set_value(
            &connector->base,
            dev->mode_config.dvi_i_subconnector_property,
            detected_encoder->encoder_type == DRM_MODE_ENCODER_DAC ?
                DRM_MODE_SUBCONNECTOR_DVIA :
                DRM_MODE_SUBCONNECTOR_DVID);
    }

done:

    nv_drm_free(pDetectParams);

    if (status == connector_status_disconnected &&
        nv_connector->modeset_permission_filep) {
        nv_drm_connector_revoke_permissions(dev, nv_connector);
    }

    return status;
}

static void nv_drm_connector_atomic_destroy_state(
            struct drm_connector *connector,
            struct drm_connector_state *state);

#if defined(NV_DRM_CONNECTOR_FUNCS_HAS_ATOMIC_CREATE_STATE)
/**
 * nv_drm_connector_atomic_create_state - connector state creation hook
 * @crtc: DRM connector
 *
 * Allocate an empty DRM connector state.
 */
static struct drm_connector_state *
nv_drm_connector_atomic_create_state(struct drm_connector *connector)
{
    struct nv_drm_connector_state *nv_connector_state =
        nv_drm_calloc(1, sizeof(*nv_connector_state));

    if (!nv_connector_state) {
        return ERR_PTR(-ENOMEM);
    }

#if defined(NV_DRM_ATOMIC_HELPER_CONNECTOR_STATE_INIT)
    __drm_atomic_helper_connector_state_init(&nv_connector_state->base, connector);
#else
    __drm_atomic_helper_connector_state_reset(&nv_connector_state->base, connector);
#endif

    return &nv_connector_state->base;
}
#else
static void nv_drm_connector_reset(struct drm_connector *connector)
{
    struct nv_drm_connector_state  * nv_connector_state =
            nv_drm_calloc(1, sizeof(*nv_connector_state));

    if (!nv_connector_state) {
        return;
    }

    if (connector->state != NULL) {
        nv_drm_connector_atomic_destroy_state(connector, connector->state);
        connector->state = NULL;
    }

    __drm_atomic_helper_connector_reset(connector, &nv_connector_state->base);
}
#endif

static struct drm_connector_state* nv_drm_connector_atomic_duplicate_state(struct drm_connector *connector)
{
    struct nv_drm_connector_state *nv_drm_old_connector_state =
           to_nv_drm_connector_state(connector->state);
    struct nv_drm_connector_state *nv_drm_new_connector_state =
           nv_drm_calloc(1, sizeof(*nv_drm_new_connector_state));

    if (!nv_drm_new_connector_state) {
        return NULL;
    }

    __drm_atomic_helper_connector_duplicate_state(connector, &nv_drm_new_connector_state->base);

    nv_drm_new_connector_state->dithering_mode = nv_drm_old_connector_state->dithering_mode;
    nv_drm_new_connector_state->color_format = nv_drm_old_connector_state->color_format;
    nv_drm_new_connector_state->output_bpc = nv_drm_old_connector_state->output_bpc;
    nv_drm_new_connector_state->hdmi_vsif_metadata =
        nv_drm_old_connector_state->hdmi_vsif_metadata;
    if (nv_drm_new_connector_state->hdmi_vsif_metadata) {
        drm_property_blob_get(nv_drm_new_connector_state->hdmi_vsif_metadata);
    }

    nv_drm_new_connector_state->allmMode =
        nv_drm_old_connector_state->allmMode;

    return &nv_drm_new_connector_state->base;
}

static void nv_drm_connector_atomic_destroy_state(
            struct drm_connector *connector,
            struct drm_connector_state *state)
{
    struct nv_drm_connector_state *nv_drm_connector_state =
           to_nv_drm_connector_state(state);

    __drm_atomic_helper_connector_destroy_state(state);

    drm_property_blob_put(nv_drm_connector_state->hdmi_vsif_metadata);

    nv_drm_free(nv_drm_connector_state);
}

static void __nv_drm_connector_force(struct drm_connector *connector)
{
    __nv_drm_connector_detect_internal(connector);
}

static enum drm_connector_status
nv_drm_connector_detect(struct drm_connector *connector, bool force)
{
    return __nv_drm_connector_detect_internal(connector);
}

static int nv_drm_connector_atomic_set_property(
    struct drm_connector *connector,
    struct drm_connector_state *state,
    struct drm_property *property,
    uint64_t val)
{
    struct nv_drm_device *nv_dev = to_nv_device(connector->dev);
    struct nv_drm_connector_state *nv_connector_state =
        to_nv_drm_connector_state(state);

    if (property == nv_dev->nv_connector_dithering_mode_property) {
        if (val >= NV_DRM_DITHERING_MODE_MAX) {
            return -EINVAL;
        }
        nv_connector_state->dithering_mode = val;
        return 0;
    } else if (property == nv_dev->nv_connector_color_format_property) {
        nv_connector_state->color_format = val;
        return 0;
    } else if (property == nv_dev->nv_connector_output_bpc_property) {
        nv_connector_state->output_bpc = val;
        return 0;
    } else if (property == nv_dev->nv_hdcp_level_property) {
        // nv_hdcp_level_property is read only
        return -EINVAL;
    }
    

    if (property == nv_dev->nv_connector_hdmi_vsif_metadata_property) {
        return nv_drm_atomic_replace_property_blob_from_id_size_range(
                    nv_dev->dev,
                    &nv_connector_state->hdmi_vsif_metadata,
                    val,
                    NV_DRM_HDMI_VSIF_METADATA_MIN_PAYLOAD_SIZE,
                    NV_DRM_HDMI_VSIF_METADATA_MAX_PAYLOAD_SIZE);
    }

    if (property == nv_dev->nv_connector_allm_mode_property) {
        struct nv_drm_connector *nv_connector = to_nv_connector(connector);
        if (val > NV_DRM_ALLM_MODE_ENABLED_FORCED) {
            return -EINVAL;
        }
        if (((enum nv_drm_allm_mode) val != NV_DRM_ALLM_MODE_DISABLED) &&
            !nv_connector->allmCapable) {
            NV_DRM_DEV_LOG_INFO(
                nv_dev,
                "allmMode=%llu requires allm capability. Display is not ALLM-capable",
                val);
            return -EINVAL;
        }
        nv_connector_state->allmMode = (enum nv_drm_allm_mode) val;
        return 0;
    }

    /* Unknown property - DRM core handles standard connector properties */
    return -EINVAL;
}

static int nv_drm_connector_atomic_get_property(
    struct drm_connector *connector,
    const struct drm_connector_state *state,
    struct drm_property *property,
    uint64_t *val)
{
    struct nv_drm_device *nv_dev = to_nv_device(connector->dev);
    struct nv_drm_connector *nv_conn = to_nv_connector(connector);    
    const struct nv_drm_connector_state *nv_connector_state =
        to_nv_drm_connector_state_const(state);

    if (property == nv_dev->nv_connector_dithering_mode_property) {
        *val = nv_connector_state->dithering_mode;
        return 0;
    } else if (property == nv_dev->nv_connector_color_format_property) {
        *val = nv_connector_state->color_format;
        return 0;
    } else if (property == nv_dev->nv_connector_output_bpc_property) {
        *val = nv_connector_state->output_bpc;
        return 0;
    } else if (property == nv_dev->nv_hdcp_level_property) {
        *val = nv_conn->cp;
        return 0;
    }

    if (property == nv_dev->nv_connector_hdmi_vsif_metadata_property) {
        *val = nv_connector_state->hdmi_vsif_metadata ?
            nv_connector_state->hdmi_vsif_metadata->base.id : 0;
        return 0;
    }

    if (property == nv_dev->nv_connector_allm_capable_property) {
        *val = nv_conn->allmCapable ? 1 : 0;
        return 0;
    }

    if (property == nv_dev->nv_connector_allm_mode_property) {
        *val = nv_connector_state->allmMode;
        return 0;
    }

    /* Unknown property - DRM core handles standard connector properties */
    return -EINVAL;
}

static struct drm_connector_funcs nv_connector_funcs = {
    .destroy                = nv_drm_connector_destroy,
#if defined(NV_DRM_CONNECTOR_FUNCS_HAS_ATOMIC_CREATE_STATE)
    .atomic_create_state    = nv_drm_connector_atomic_create_state,
#else
    .reset                  = nv_drm_connector_reset,
#endif
    .force                  = __nv_drm_connector_force,
    .detect                 = nv_drm_connector_detect,
    .fill_modes             = drm_helper_probe_single_connector_modes,
    .atomic_duplicate_state = nv_drm_connector_atomic_duplicate_state,
    .atomic_destroy_state   = nv_drm_connector_atomic_destroy_state,
    .atomic_set_property    = nv_drm_connector_atomic_set_property,
    .atomic_get_property    = nv_drm_connector_atomic_get_property,
};

static int nv_drm_connector_get_modes(struct drm_connector *connector)
{
    struct drm_device *dev = connector->dev;
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);
    struct nv_drm_encoder *nv_detected_encoder =
                           nv_connector->nv_detected_encoder;
    NvU32 modeIndex = 0;
    int   count = 0;


    if (nv_connector->edid != NULL) {
        nv_drm_connector_update_edid_property(connector, nv_connector->edid);
    }

    while (1) {
        struct drm_display_mode *mode;
        struct NvKmsKapiDisplayMode displayMode;
        NvBool valid = 0;
        NvBool preferredMode = NV_FALSE;
        int ret;

        ret = nvKms->getDisplayMode(nv_dev->pDevice,
                                    nv_detected_encoder->hDisplay,
                                    modeIndex++, &displayMode, &valid,
                                    &preferredMode);

        if (ret < 0) {
            NV_DRM_DEV_LOG_ERR(
                nv_dev,
                "Failed to get mode at modeIndex %d of NvKmsKapiDisplay 0x%08x",
                modeIndex, nv_detected_encoder->hDisplay);
            break;
        }

        /* Is end of mode-list */

        if (ret == 0) {
            break;
        }

        /* Ignore invalid modes */

        if (!valid) {
            continue;
        }

        mode = drm_mode_create(connector->dev);

        if (mode == NULL) {
            NV_DRM_DEV_LOG_ERR(
                nv_dev,
                "Failed to create mode for NvKmsKapiDisplay 0x%08x",
                nv_detected_encoder->hDisplay);
            continue;
        }

        nvkms_display_mode_to_drm_mode(&displayMode, mode);

        if (preferredMode) {
            mode->type |= DRM_MODE_TYPE_PREFERRED;
        }

        /* Add a mode to a connector's probed_mode list */

        drm_mode_probed_add(connector, mode);

        count++;
    }

    return count;
}

static enum drm_mode_status nv_drm_connector_mode_valid(struct drm_connector    *connector,
#if defined(NV_DRM_CONNECTOR_HELPER_FUNCS_MODE_VALID_HAS_CONST_MODE_ARG)
                                                        const struct drm_display_mode *mode)
#else
                                                        struct drm_display_mode *mode)
#endif
{
    struct drm_device *dev = connector->dev;
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    struct nv_drm_encoder *nv_detected_encoder =
                           to_nv_connector(connector)->nv_detected_encoder;
    struct NvKmsKapiDisplayMode displayMode;

    if (nv_detected_encoder == NULL) {
        return MODE_BAD;
    }

    drm_mode_to_nvkms_display_mode(mode, &displayMode);

    if (!nvKms->validateDisplayMode(nv_dev->pDevice,
                                    nv_detected_encoder->hDisplay,
                                    &displayMode)) {
        return MODE_BAD;
    }

    return MODE_OK;
}

static struct drm_encoder*
nv_drm_connector_best_encoder(struct drm_connector *connector)
{
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);

    if (nv_connector->nv_detected_encoder != NULL) {
        return &nv_connector->nv_detected_encoder->base;
    }

    return NULL;
}

#if defined(NV_DRM_MODE_CREATE_DP_COLORSPACE_PROPERTY_HAS_SUPPORTED_COLORSPACES_ARG)
static const NvU32 __nv_drm_connector_supported_colorspaces =
    BIT(DRM_MODE_COLORIMETRY_BT2020_RGB) |
    BIT(DRM_MODE_COLORIMETRY_BT2020_YCC);
#endif

#if defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT)
static int
__nv_drm_connector_atomic_check(struct drm_connector *connector,
                                nv_drm_atomic_state_base_t *state)
{
    struct drm_connector_state *new_connector_state =
        drm_atomic_get_new_connector_state(state, connector);
    struct drm_connector_state *old_connector_state =
        drm_atomic_get_old_connector_state(state, connector);
    struct nv_drm_device *nv_dev = to_nv_device(connector->dev);
    struct nv_drm_connector *nv_connector = to_nv_connector(connector);
    struct nv_drm_connector_state *nv_new_connector_state =
        to_nv_drm_connector_state(new_connector_state);
    struct nv_drm_connector_state *nv_old_connector_state =
        to_nv_drm_connector_state(old_connector_state);
    struct drm_crtc *crtc = new_connector_state->crtc;
    static const enum NvKmsAllmMode allmModeMap[] = {
        [NV_DRM_ALLM_MODE_DISABLED]        = NVKMS_ALLM_MODE_DISABLED,
        [NV_DRM_ALLM_MODE_ENABLED_DYNAMIC] = NVKMS_ALLM_MODE_ENABLED_DYNAMIC,
        [NV_DRM_ALLM_MODE_ENABLED_FORCED]  = NVKMS_ALLM_MODE_ENABLED_FORCED,
    };
    struct drm_crtc_state *crtc_state;
    struct nv_drm_crtc_state *nv_crtc_state;
    struct NvKmsKapiHeadRequestedConfig *req_config;
    NvU32 nvkms_fmt;
    NvU32 nvkms_bpc;
    int ret;

    if (!crtc) {
        return 0;
    }

    crtc_state = drm_atomic_get_new_crtc_state(state, crtc);
    nv_crtc_state = to_nv_crtc_state(crtc_state);
    req_config = &nv_crtc_state->req_config;

    /*
     * The property setter validates userspace writes, but hotplug/detect can
     * change connector capability while atomic state still preserves a
     * non-disabled ALLM mode.
     */
    if ((nv_new_connector_state->allmMode != NV_DRM_ALLM_MODE_DISABLED) &&
        !nv_connector->allmCapable) {
        NV_DRM_DEV_LOG_INFO(
            nv_dev,
            "allmMode requires allm capability. Display is not ALLM-capable");
        return -EINVAL;
    }

    /* Handle dithering changes */
    req_config->flags.ditheringChanged =
        nv_old_connector_state->dithering_mode !=
        nv_new_connector_state->dithering_mode;
    if (req_config->flags.ditheringChanged) {
        enum NvKmsDpyAttributeRequestedDitheringValue state;
        enum NvKmsDpyAttributeRequestedDitheringModeValue mode;
        ret = nv_drm_connector_translate_dither_mode(
            nv_new_connector_state->dithering_mode, &state, &mode);
        if (ret != 0) {
            return ret;
        }
        req_config->modeSetConfig.dithering.state = state;
        req_config->modeSetConfig.dithering.mode = mode;
    }

    /* Handle color format changes */
    req_config->flags.colorFormatChanged =
        (nv_old_connector_state->color_format !=
         nv_new_connector_state->color_format);
    ret = nv_drm_connector_translate_color_format(
        nv_new_connector_state->color_format, &nvkms_fmt);
    if (ret != 0) {
        return ret;
    }
    req_config->modeSetConfig.colorFormat = nvkms_fmt;

    /* Handle output bpc changes */
    req_config->flags.colorBpcChanged =
        (nv_old_connector_state->output_bpc !=
         nv_new_connector_state->output_bpc);
    ret = nv_drm_connector_translate_output_bpc(
        nv_new_connector_state->output_bpc, &nvkms_bpc);
    if (ret != 0) {
        return ret;
    }
    req_config->modeSetConfig.colorBpc = nvkms_bpc;

    /* Handle HDMI VSIF metadata changes */
    req_config->flags.hdmiVsifMetadataChanged =
        !nv_drm_blobs_equal(nv_old_connector_state->hdmi_vsif_metadata,
                            nv_new_connector_state->hdmi_vsif_metadata);
    if (req_config->flags.hdmiVsifMetadataChanged) {
        if (nv_new_connector_state->hdmi_vsif_metadata &&
            nv_new_connector_state->hdmi_vsif_metadata->data) {
            struct drm_nvidia_hdmi_vsif_metadata* vsif_metadata =
                (struct drm_nvidia_hdmi_vsif_metadata*)
                nv_new_connector_state->hdmi_vsif_metadata->data;
            NvU32 payload_size =
                nv_new_connector_state->hdmi_vsif_metadata->length;
            WARN_ON(payload_size < NV_DRM_HDMI_VSIF_METADATA_MIN_PAYLOAD_SIZE ||
                    payload_size > NV_DRM_HDMI_VSIF_METADATA_MAX_PAYLOAD_SIZE);
            memcpy(req_config->modeSetConfig.hdmiVsifMetadata.payload,
                   vsif_metadata->payload,
                   payload_size);
            req_config->modeSetConfig.hdmiVsifMetadata.payloadSize =
                payload_size;
        } else {
            req_config->modeSetConfig.hdmiVsifMetadata.payloadSize = 0;
        }
    }

    /* Handle ALLM enable changes */
    req_config->flags.allmModeChanged =
        (nv_old_connector_state->allmMode !=
         nv_new_connector_state->allmMode);
    req_config->modeSetConfig.allmMode =
        allmModeMap[nv_new_connector_state->allmMode];

    /*
     * Override metadata for the entire head instead of allowing NVKMS to derive
     * it from the layers' metadata.
     *
     * This is the metadata that will sent to the display, and if applicable,
     * layers will be tone mapped to this metadata rather than that of the
     * display.
     */
    req_config->flags.hdrInfoFrameChanged =
        !drm_connector_atomic_hdr_metadata_equal(old_connector_state,
                                                 new_connector_state);
    if (new_connector_state->hdr_output_metadata &&
        new_connector_state->hdr_output_metadata->data) {

        /*
         * Note that HDMI definitions are used here even though we might not
         * be using HDMI. While that seems odd, it is consistent with
         * upstream behavior.
         */

        struct hdr_output_metadata *hdr_metadata =
            new_connector_state->hdr_output_metadata->data;
        struct hdr_metadata_infoframe *info_frame =
            &hdr_metadata->hdmi_metadata_type1;
        unsigned int i;

        if (hdr_metadata->metadata_type != HDMI_STATIC_METADATA_TYPE1) {
            return -EINVAL;
        }

        for (i = 0; i < ARRAY_SIZE(info_frame->display_primaries); i++) {
            req_config->modeSetConfig.hdrInfoFrame.staticMetadata.displayPrimaries[i].x =
                info_frame->display_primaries[i].x;
            req_config->modeSetConfig.hdrInfoFrame.staticMetadata.displayPrimaries[i].y =
                info_frame->display_primaries[i].y;
        }

        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.whitePoint.x =
            info_frame->white_point.x;
        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.whitePoint.y =
            info_frame->white_point.y;
        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.maxDisplayMasteringLuminance =
            info_frame->max_display_mastering_luminance;
        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.minDisplayMasteringLuminance =
            info_frame->min_display_mastering_luminance;
        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.maxCLL =
            info_frame->max_cll;
        req_config->modeSetConfig.hdrInfoFrame.staticMetadata.maxFALL =
            info_frame->max_fall;

        req_config->modeSetConfig.hdrInfoFrame.eotf = info_frame->eotf;

        req_config->modeSetConfig.hdrInfoFrame.enabled = NV_TRUE;
    } else {
        req_config->modeSetConfig.hdrInfoFrame.enabled = NV_FALSE;
    }

    req_config->flags.colorimetryChanged =
        (old_connector_state->colorspace != new_connector_state->colorspace);
    // When adding a case here, also add to __nv_drm_connector_supported_colorspaces
    switch (new_connector_state->colorspace) {
        case DRM_MODE_COLORIMETRY_DEFAULT:
            req_config->modeSetConfig.colorimetry =
                NVKMS_OUTPUT_COLORIMETRY_DEFAULT;
            break;
        case DRM_MODE_COLORIMETRY_BT601_YCC:
            req_config->modeSetConfig.colorimetry =
                NVKMS_OUTPUT_COLORIMETRY_BT601;
            break;
        case DRM_MODE_COLORIMETRY_BT709_YCC:
            req_config->modeSetConfig.colorimetry =
                NVKMS_OUTPUT_COLORIMETRY_BT709;
            break;
        case DRM_MODE_COLORIMETRY_BT2020_RGB:
        case DRM_MODE_COLORIMETRY_BT2020_YCC:
            // Ignore RGB/YCC
            // See https://patchwork.freedesktop.org/patch/525496/?series=111865&rev=4
            req_config->modeSetConfig.colorimetry =
                NVKMS_OUTPUT_COLORIMETRY_BT2100;
            break;
        default:
            // XXX HDR TODO: Add support for more color spaces
            NV_DRM_DEV_LOG_ERR(nv_dev, "Unsupported color space");
            return -EINVAL;
    }

    return 0;
}
#endif /* defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT) */

static const struct drm_connector_helper_funcs nv_connector_helper_funcs = {
    .get_modes    = nv_drm_connector_get_modes,
    .mode_valid   = nv_drm_connector_mode_valid,
    .best_encoder = nv_drm_connector_best_encoder,
#if defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT)
    .atomic_check = __nv_drm_connector_atomic_check,
#endif
};

static struct drm_connector*
nv_drm_connector_new(struct drm_device *dev,
                     NvU32 physicalIndex, NvKmsConnectorType type,
                     NvBool internal,
                     char dpAddress[NVKMS_DP_ADDRESS_STRING_LENGTH],
                     NvU32 hDisplay)
{
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    struct nv_drm_connector *nv_connector = NULL;
    struct nv_drm_connector_state *nv_connector_state = NULL;
    int ret = -ENOMEM;

    if ((nv_connector = nv_drm_calloc(1, sizeof(*nv_connector))) == NULL) {
        goto failed;
    }

    if ((nv_connector_state =
            nv_drm_calloc(1, sizeof(*nv_connector_state))) == NULL) {
        goto failed_state_alloc;
    }

    nv_connector->base.state = &nv_connector_state->base;
    nv_connector->base.state->connector = &nv_connector->base;

    nv_connector->physicalIndex = physicalIndex;
    nv_connector->type     = type;
    nv_connector->internal = internal;
    nv_connector->modeset_permission_filep = NULL;
    nv_connector->modeset_permission_crtc = NULL;
    nv_connector->cp = NVKMS_CONTENT_PROTECTION_OFF;

    strcpy(nv_connector->dpAddress, dpAddress);

    ret = drm_connector_init(
        dev,
        &nv_connector->base, &nv_connector_funcs,
        nvkms_connector_type_to_drm_connector_type(type, internal));

    if (ret != 0) {
        NV_DRM_DEV_LOG_ERR(
            nv_dev,
            "Failed to initialize connector created from physical index %u",
            nv_connector->physicalIndex);
        goto failed_connector_init;
    }

    drm_connector_helper_add(&nv_connector->base, &nv_connector_helper_funcs);

    nv_connector->base.polled = DRM_CONNECTOR_POLL_HPD;

    if (nv_connector->type == NVKMS_CONNECTOR_TYPE_VGA) {
        nv_connector->base.polled =
            DRM_CONNECTOR_POLL_CONNECT | DRM_CONNECTOR_POLL_DISCONNECT;
    }

#ifdef NV_DRM_SUPPORT_CONTENT_PROTECTION_PROPERTY
    /* attach content protection properties */
    if ((nv_connector->type == NVKMS_CONNECTOR_TYPE_DP) ||
        (nv_connector->type == NVKMS_CONNECTOR_TYPE_HDMI)) {
        ret = drm_connector_attach_content_protection_property(&nv_connector->base, true);
        if (ret != 0) {
            NV_DRM_DEV_LOG_ERR(
                nv_dev,
                "Failed to attach content protection properties to connector created from physical index %u",
                nv_connector->physicalIndex);
            goto failed_connector_init;
        }
        /* attach nvidia defined connector properties */
        drm_object_attach_property(&nv_connector->base.base,
                                   nv_dev->nv_hdcp_topology_property,
                                   0);
        drm_object_attach_property(&nv_connector->base.base,
                                   nv_dev->nv_hdcp_level_property,
                                   0);
    }
#endif


#if defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT)
    if (nv_connector->type == NVKMS_CONNECTOR_TYPE_HDMI) {
#if defined(NV_DRM_MODE_CREATE_DP_COLORSPACE_PROPERTY_HAS_SUPPORTED_COLORSPACES_ARG)
        if (drm_mode_create_hdmi_colorspace_property(
                &nv_connector->base,
                __nv_drm_connector_supported_colorspaces) == 0) {
#else
        if (drm_mode_create_hdmi_colorspace_property(&nv_connector->base) == 0) {
#endif
            drm_connector_attach_colorspace_property(&nv_connector->base);
        }
        drm_connector_attach_hdr_output_metadata_property(&nv_connector->base);

        if (nv_dev->nv_connector_hdmi_vsif_metadata_property) {
            drm_object_attach_property(&nv_connector->base.base,
                                       nv_dev->nv_connector_hdmi_vsif_metadata_property,
                                       0);
        }

        if (nv_dev->nv_connector_allm_capable_property) {
            drm_object_attach_property(&nv_connector->base.base,
                                       nv_dev->nv_connector_allm_capable_property,
                                       0);
        }
        if (nv_dev->nv_connector_allm_mode_property) {
            drm_object_attach_property(&nv_connector->base.base,
                                       nv_dev->nv_connector_allm_mode_property,
                                       NV_DRM_ALLM_MODE_DISABLED);
        }
    } else if (nv_connector->type == NVKMS_CONNECTOR_TYPE_DP) {
#if defined(NV_DRM_MODE_CREATE_DP_COLORSPACE_PROPERTY_HAS_SUPPORTED_COLORSPACES_ARG)
        if (drm_mode_create_dp_colorspace_property(
                &nv_connector->base,
                __nv_drm_connector_supported_colorspaces) == 0) {
#else
        if (drm_mode_create_dp_colorspace_property(&nv_connector->base) == 0) {
#endif
            drm_connector_attach_colorspace_property(&nv_connector->base);
        }
        drm_connector_attach_hdr_output_metadata_property(&nv_connector->base);
    }
#endif /* defined(NV_DRM_CONNECTOR_ATTACH_HDR_OUTPUT_METADATA_PROPERTY_PRESENT) */

    /* Attach dithering mode property */
    if (nv_dev->nv_connector_dithering_mode_property) {
        drm_object_attach_property(&nv_connector->base.base,
                                   nv_dev->nv_connector_dithering_mode_property,
                                   NV_DRM_DITHERING_MODE_AUTO);
    }

    /* Attach color format and output bpc properties for HDMI connectors */
    if (nv_connector->type == NVKMS_CONNECTOR_TYPE_HDMI) {
        if (nv_dev->nv_connector_color_format_property) {
            drm_object_attach_property(
                &nv_connector->base.base,
                nv_dev->nv_connector_color_format_property,
                NV_DRM_CONNECTOR_COLOR_FORMAT_AUTO);
        }
        if (nv_dev->nv_connector_output_bpc_property) {
            drm_object_attach_property(
                &nv_connector->base.base,
                nv_dev->nv_connector_output_bpc_property,
                NV_DRM_CONNECTOR_OUTPUT_BPC_AUTO);
        }
    }

    nv_drm_mst_ddc_init(nv_connector, hDisplay);

    /* Register connector with DRM subsystem */

    ret = drm_connector_register(&nv_connector->base);

    if (ret != 0) {
        NV_DRM_DEV_LOG_ERR(
            nv_dev,
            "Failed to register connector created from physical index %u",
            nv_connector->physicalIndex);
        goto failed_connector_register;
    }

    return &nv_connector->base;

failed_connector_register:
    nv_drm_mst_ddc_fini(nv_connector);
    drm_connector_cleanup(&nv_connector->base);

failed_connector_init:
    nv_drm_free(nv_connector->base.state);

failed_state_alloc:
    nv_drm_free(nv_connector);

failed:
    return ERR_PTR(ret);
}

/*
 * Get connector with given physical index one exists. Otherwise, create and
 * return a new connector.
 */
struct drm_connector*
nv_drm_get_connector(struct drm_device *dev,
                     NvU32 physicalIndex, NvKmsConnectorType type,
                     NvBool internal,
                     char dpAddress[NVKMS_DP_ADDRESS_STRING_LENGTH],
                     NvU32 hDisplay)
{
    struct drm_connector *connector = NULL;
    struct drm_connector_list_iter conn_iter;
    drm_connector_list_iter_begin(dev, &conn_iter);

    /* Lookup for existing connector with same physical index */
    drm_for_each_connector_iter(connector, &conn_iter) {
        struct nv_drm_connector *nv_connector = to_nv_connector(connector);

        if (nv_connector->physicalIndex == physicalIndex) {
            BUG_ON(nv_connector->type != type ||
                   nv_connector->internal != internal);

            if (strcmp(nv_connector->dpAddress, dpAddress) == 0) {
#if IS_ENABLED(CONFIG_I2C)
                /* A reused connector can be associated with a new display. */
                WRITE_ONCE(nv_connector->mst_ddc_display, hDisplay);
#endif
                goto done;
            }
        }
    }
    connector = NULL;

done:
    drm_connector_list_iter_end(&conn_iter);

    if (!connector) {
        connector = nv_drm_connector_new(dev,
                                         physicalIndex, type, internal,
                                         dpAddress, hDisplay);
    }

    return connector;
}

/*
 * Revoke the permissions on this connector.
 */
bool nv_drm_connector_revoke_permissions(struct drm_device *dev,
                                         struct nv_drm_connector* nv_connector)
{
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    bool ret = true;

    if (nv_connector->modeset_permission_crtc) {
        if (nv_connector->nv_detected_encoder) {
            ret = nvKms->revokePermissions(
                nv_dev->pDevice, nv_connector->modeset_permission_crtc->head,
                nv_connector->nv_detected_encoder->hDisplay);
        }
        nv_connector->modeset_permission_crtc->modeset_permission_filep = NULL;
        nv_connector->modeset_permission_crtc = NULL;
    }
    nv_connector->modeset_permission_filep = NULL;
    return ret;
}

/*
 * The caller must hold dev->mode_config.mutex (for nv_connector->cp) and
 * dev->mode_config.connection_mutex (for calling drm_hdcp_update_content_protection).
 */
void nv_drm_connector_update_content_protection(struct nv_drm_connector *nv_connector)
{
#ifdef NV_DRM_SUPPORT_CONTENT_PROTECTION_PROPERTY
    struct drm_connector *connector = &nv_connector->base;
    struct drm_device *dev = connector->dev;
    struct drm_connector_state *state;
    unsigned int content_protection;
    unsigned int hdcp_content_type;
    bool update_cp = false;
    unsigned int cp_val;

    WARN_ON(!mutex_is_locked(&dev->mode_config.mutex));
    WARN_ON(!drm_modeset_is_locked(&dev->mode_config.connection_mutex));

    state = connector->state;
    content_protection = state->content_protection;
    hdcp_content_type = state->hdcp_content_type;

    if ((content_protection == DRM_MODE_CONTENT_PROTECTION_DESIRED) &&
        (hdcp_content_type == DRM_MODE_HDCP_CONTENT_TYPE0)) {
        if ((nv_connector->cp == NVKMS_CONTENT_PROTECTION_HDCP1X_ON) ||
            (nv_connector->cp == NVKMS_CONTENT_PROTECTION_HDCP2X_TYPE0_ON) ||
            (nv_connector->cp == NVKMS_CONTENT_PROTECTION_HDCP2X_TYPE1_ON)) {
            cp_val = DRM_MODE_CONTENT_PROTECTION_ENABLED;
            update_cp = true;
        }
    } else if ((content_protection == DRM_MODE_CONTENT_PROTECTION_DESIRED) &&
             (hdcp_content_type == DRM_MODE_HDCP_CONTENT_TYPE1)) {
        if (nv_connector->cp == NVKMS_CONTENT_PROTECTION_HDCP2X_TYPE1_ON) {
            cp_val = DRM_MODE_CONTENT_PROTECTION_ENABLED;
            update_cp = true;
        }
    } else if (content_protection == DRM_MODE_CONTENT_PROTECTION_ENABLED) {
        if ((nv_connector->cp == NVKMS_CONTENT_PROTECTION_OFF) || 
            (nv_connector->cp == NVKMS_CONTENT_PROTECTION_FAILED)) {
            cp_val = DRM_MODE_CONTENT_PROTECTION_DESIRED;
            update_cp = true;
        }
    }

    if (update_cp) {
        drm_hdcp_update_content_protection(connector, cp_val);
    }
#endif
}

int nv_drm_connector_update_topology_property(struct nv_drm_connector *nv_connector,
                                              const void *topology)
{
#ifdef NV_DRM_SUPPORT_CONTENT_PROTECTION_PROPERTY
    struct drm_connector *connector = &nv_connector->base;
    struct drm_device *dev = connector->dev;
    struct nv_drm_device *nv_dev = to_nv_device(dev);
    int ret;

    ret = drm_property_replace_global_blob(dev,
                                            &nv_connector->hdcp_topology_blob,
                                            NVKMS_HDCP_TOPOLOGY_SIZE,
                                            topology,
                                            &connector->base,
                                            nv_dev->nv_hdcp_topology_property);
    // Generate uevent on cp property when topology is updated
#if defined(NV_DRM_SYSFS_CONNECTOR_PROPERTY_EVENT_PRESENT)
    drm_sysfs_connector_property_event(connector,
        dev->mode_config.content_protection_property);
#elif defined(NV_DRM_SYSFS_CONNECTOR_STATUS_EVENT_PRESENT)
    drm_sysfs_connector_status_event(connector,
        dev->mode_config.content_protection_property);
#endif

    return ret;
#else
    return 0;
#endif
}

static void nv_drm_connector_set_allm_capable(struct nv_drm_connector *nv_connector,
                                              NvBool allmCapable)
{
    struct nv_drm_device *nv_dev = to_nv_device(nv_connector->base.dev);

    nv_connector->allmCapable = allmCapable;

    if ((nv_connector->type == NVKMS_CONNECTOR_TYPE_HDMI) &&
        nv_dev->nv_connector_allm_capable_property) {
        drm_object_property_set_value(&nv_connector->base.base,
                                      nv_dev->nv_connector_allm_capable_property,
                                      nv_connector->allmCapable);
    }
}

#endif

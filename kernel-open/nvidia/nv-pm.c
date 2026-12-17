/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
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

#define  __NO_VERSION__

#include "os-interface.h"
#include "nv-linux.h"
#include "nv-hypervisor.h"

void nv_pm_init_dynamic
(
    nvidia_stack_t *sp,
    struct pci_dev *pci_dev
)
{
    nv_linux_state_t *nvl = pci_get_drvdata(pci_dev);
    nv_state_t *nv = NV_STATE_PTR(nvl);
    NvBool pr3_acpi_method_present = NV_FALSE;

    if (nv_get_hypervisor_type() != OS_HYPERVISOR_UNKNOWN)
    {
        pr3_acpi_method_present = nv_acpi_power_resource_method_present(pci_dev);
    }
    else if (pci_dev->bus && pci_dev->bus->self)
    {
        pr3_acpi_method_present = nv_acpi_power_resource_method_present(pci_dev->bus->self);
    }

    rm_init_dynamic_power_management(sp, nv, pr3_acpi_method_present);
}

void nv_pm_deinit_dynamic
(
    nv_linux_state_t *nvl
)
{
}

/*!
 * @brief Drop a runtime PM reference and trigger the runtime idle check.
 *
 * GPL modules simply call pm_runtime_put(). Otherwise, the reference is
 * dropped with pm_runtime_put_noidle() and the idle check is triggered by
 * reading the PCI sysfs config file, as the PCI core does a
 * pm_runtime_get_sync()/pm_runtime_put_sync() around that access.
 *
 * @param[in]  nvl     Per gpu linux state
 *
 * @returns NV_STATUS
 */
NV_STATUS nv_pm_runtime_put
(
    nv_linux_state_t *nvl
)
{
#if defined(NV_PM_RUNTIME_AVAILABLE)
    pm_runtime_put(nvl->dev);

    return NV_OK;
#else
    return NV_ERR_NOT_SUPPORTED;
#endif
}

NvBool nv_pm_runtime_available
(
    nv_linux_state_t *nvl
)
{
#if defined(NV_PM_RUNTIME_AVAILABLE)
    return NV_TRUE;
#else
    return NV_FALSE;
#endif
}


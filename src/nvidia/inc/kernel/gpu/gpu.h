#ifndef NV_KERNEL_GPU_H
#define NV_KERNEL_GPU_H

#include "g_gpu_nvoc.h"

// True after RM confirms loss of an external GPU.
static inline NvBool
gpuIsExternalGpuSurpriseRemoval(OBJGPU *pGpu)
{
    return pGpu->getProperty(pGpu, PDB_PROP_GPU_IS_EXTERNAL_GPU) &&
           pGpu->getProperty(pGpu, PDB_PROP_GPU_IS_LOST);
}

#endif


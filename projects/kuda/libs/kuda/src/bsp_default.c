/*
 * bsp_default.c - weak BSP fallbacks for a core-only link.
 *
 * With no libkudabsp.a linked, kuInit falls back to the CPU sim backend on a
 * generic sm_87 device model with no built-in operators.  Generic cubin and
 * fatbin images use the shared parsers; a machine BSP overrides these weak
 * symbols (see internal.h for the archive link order / -u contract).
 */
#include "internal.h"
#include "cubin.h"
#include "fatbin.h"
#include <kuda_sim.h>
#include <stdlib.h>
#include <string.h>

__attribute__((weak)) const struct kuda_backend *kuda_backend_bsp(void)
{
    return NULL;
}

__attribute__((weak)) CUresult kuda_sim_device_attr(CUdevice_attribute attrib,
                                                    int *pi)
{
    switch (attrib) {
    case KU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK:          *pi = 1024; break;
    case KU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_X:                *pi = 1024; break;
    case KU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Y:                *pi = 1024; break;
    case KU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Z:                *pi = 64; break;
    case KU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_X:                 *pi = 0x7fffffff; break;
    case KU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Y:                 *pi = 65535; break;
    case KU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Z:                 *pi = 65535; break;
    case KU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK:    *pi = 48 * 1024; break;
    case KU_DEVICE_ATTRIBUTE_TOTAL_CONSTANT_MEMORY:          *pi = 64 * 1024; break;
    case KU_DEVICE_ATTRIBUTE_WARP_SIZE:                      *pi = 32; break;
    case KU_DEVICE_ATTRIBUTE_MAX_REGISTERS_PER_BLOCK:        *pi = 65536; break;
    case KU_DEVICE_ATTRIBUTE_CLOCK_RATE:                     *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT:           *pi = 1; break;
    case KU_DEVICE_ATTRIBUTE_INTEGRATED:                     *pi = 1; break;
    case KU_DEVICE_ATTRIBUTE_CAN_MAP_HOST_MEMORY:            *pi = 1; break;
    case KU_DEVICE_ATTRIBUTE_CONCURRENT_KERNELS:             *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_MEMORY_CLOCK_RATE:              *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_GLOBAL_MEMORY_BUS_WIDTH:        *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_L2_CACHE_SIZE:                  *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_MULTIPROCESSOR: *pi = 1024; break;
    case KU_DEVICE_ATTRIBUTE_ASYNC_ENGINE_COUNT:             *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_UNIFIED_ADDRESSING:             *pi = 1; break;
    case KU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR:       *pi = 8; break;
    case KU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR:       *pi = 7; break;
    case KU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_MULTIPROCESSOR:
        *pi = 48 * 1024;
        break;
    case KU_DEVICE_ATTRIBUTE_MAX_REGISTERS_PER_MULTIPROCESSOR: *pi = 65536; break;
    case KU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH:             *pi = 0; break;
    case KU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN:
        *pi = 48 * 1024;
        break;
    case KU_DEVICE_ATTRIBUTE_MAX_BLOCKS_PER_MULTIPROCESSOR:  *pi = 16; break;
    case KU_DEVICE_ATTRIBUTE_RESERVED_SHARED_MEMORY_PER_BLOCK: *pi = 0; break;
    default:
        return KUDA_ERROR_INVALID_VALUE;
    }
    return KUDA_SUCCESS;
}

__attribute__((weak)) int kuda_sim_arch_ok(int arch)
{
    (void)arch;
    return 1;
}

__attribute__((weak)) CUresult kuda_sim_module_load_image(CUmodule mod,
                                                          const void *image,
                                                          size_t size_hint)
{
    if (fatbin_probe(image, size_hint < 16 ? size_hint : 16)) {
        size_t extent = fatbin_image_size(image);
        if (extent == 0 || (size_hint != (size_t)-1 && size_hint < extent))
            return KUDA_ERROR_INVALID_IMAGE;
        int major = 0, minor = 0;
        CUresult r = mod->ctx->be->device_attr(mod->ctx->dev,
            KU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, &major);
        if (r)
            return r;
        r = mod->ctx->be->device_attr(mod->ctx->dev,
            KU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, &minor);
        if (r)
            return r;
        const uint8_t *cub = NULL;
        size_t cub_size = 0;
        int rc = fatbin_select(image, extent, major * 10 + minor, &cub, &cub_size);
        if (rc == FATBIN_ERR_COMPRESSED)
            return KUDA_ERROR_NOT_SUPPORTED;
        if (rc == FATBIN_ERR_NO_BINARY)
            return KUDA_ERROR_NO_BINARY_FOR_GPU;
        if (rc != FATBIN_OK)
            return KUDA_ERROR_INVALID_IMAGE;
        image = cub;
        size_hint = cub_size;
    }

    size_t size = cubin_image_size(image, size_hint);
    if (size == 0)
        return KUDA_ERROR_INVALID_IMAGE;
    uint8_t *copy = (uint8_t *)malloc(size);
    struct cubin_image *img = (struct cubin_image *)malloc(sizeof(*img));
    if (!copy || !img) {
        free(copy);
        free(img);
        return KUDA_ERROR_OUT_OF_MEMORY;
    }
    memcpy(copy, image, size);
    int rc = cubin_parse(img, copy, size);
    if (rc != KUBIN_OK) {
        free(copy);
        free(img);
        return rc == KUBIN_ERR_RESOURCES ? KUDA_ERROR_OUT_OF_MEMORY
                                         : KUDA_ERROR_INVALID_IMAGE;
    }

    for (int i = 0; i < img->nkernels; i++) {
        const struct cubin_kernel *src = &img->kernels[i];
        struct kuda_kernel_info *dst = &mod->kernels[i];
        memcpy(dst->name, src->name, sizeof(dst->name));
        dst->nparams = src->nparams;
        dst->param_base = src->param_base;
        dst->param_total = src->param_total;
        dst->shared_size = src->shared_size;
        dst->frame_size = src->frame_size;
        dst->reg_count = src->reg_count;
        dst->cbank0_size = src->cbank[0].size;
        for (unsigned p = 0; p < src->nparams; p++) {
            dst->params[p].ordinal = src->params[p].ordinal;
            dst->params[p].offset = src->params[p].offset;
            dst->params[p].size = src->params[p].size;
        }
    }
    mod->image_copy = copy;
    mod->image_size = size;
    mod->arch = img->sm;
    mod->nkernels = img->nkernels;
    mod->be_priv = img;
    return KUDA_SUCCESS;
}

static const struct kuda_sim_kernel no_kernels[1];
__attribute__((weak)) const struct kuda_sim_module kuda_sim_module_ops = {
    KUDA_SIM_MODULE_MAGIC, 0, no_kernels
};
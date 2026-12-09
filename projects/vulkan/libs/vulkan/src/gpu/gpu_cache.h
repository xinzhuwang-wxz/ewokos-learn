/*
 * gpu_cache.h - the GPU back-end's on-disk cache of compiled programs.
 *
 * The back-end's whole startup cost is the on-device mesa compile
 * (GLSL -> NIR -> QPU); the graphics route pays it twice, once per pass.  That
 * output depends on nothing but the generated GLSL and the live silicon, so a
 * launch that regenerates the same text can reload the previously serialized
 * daemon blob instead of recompiling.  This module owns that persistence: the
 * record format, its staleness checks, and the file layout.  See gpu_cache.c's
 * header comment for the keying and staleness argument.
 *
 * A record carries the blob PLUS the metadata the back-end needs to drive it,
 * because the blob alone is not sufficient: dispatch resolves uniforms by name
 * through the reflection tables, and the graphics route also needs the
 * transpiler's stream layout.  Both come from the compile, so both are cached.
 *
 * Compiled only under VULKAN_GPU_BACKEND (src/gpu is added to SRCS only then).
 */
#ifndef VULKAN_GPU_CACHE_H
#define VULKAN_GPU_CACHE_H

#include <stdint.h>
#include <stddef.h>

#include "spirv_to_glsl.h"
#include <pglcompiler.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Record kinds.  They share one file layout - a header, one kind-specific
 * layout struct, an "a" reflection section and an optional "b" one, then the
 * blob - and differ only in which struct and how many sections they use:
 *   COMPUTE  spirv_glsl_info   + the compute stage's uniform table in "a"
 *   GFX      spirv_geom_layout + the xform table in "a", the raster one in "b"
 */
#define VK_GPU_CACHE_COMPUTE 0
#define VK_GPU_CACHE_GFX     1

/* One record.  The binding arrays are malloc'd and owned by the record; a
 * caller that wants to keep one STEALS it (assigns the pointer, then NULLs the
 * field) so vk_gpu_cache_rec_free() does not release it twice. */
typedef struct vk_gpu_cache_rec {
    uint8_t  *blob;              /* serialized daemon blob                     */
    uint32_t  blob_size;

    spirv_glsl_info   info;      /* VK_GPU_CACHE_COMPUTE only                  */
    spirv_geom_layout glayout;   /* VK_GPU_CACHE_GFX only                      */

    struct pglc_uniform_binding *a_bindings;
    uint32_t                     a_nbindings;
    uint32_t                     a_dwords;   /* compute: the uniform span
                                              * gfx:     the xform region, which
                                              *          is the blob split     */
    struct pglc_uniform_binding *b_bindings;
    uint32_t                     b_nbindings;
    uint32_t                     b_dwords;   /* gfx only: the raster region    */
} vk_gpu_cache_rec;

/* Cache key: FNV-1a over the generated GLSL that was compiled (`b` may be NULL
 * for a single-source record).  A separator between the two texts keeps
 * ("ab", NULL) and ("a", "b") distinct. */
uint64_t vk_gpu_cache_key(const char *a, const char *b);

/* Load and integrity-check a record.  The source-aware variant additionally
 * requires the record's SHA-256 source identity to match the exact generated
 * GLSL; GPU dispatch uses this variant.  The original entry point is retained
 * for ABI compatibility and verifies format, payload integrity and bounds. */
vk_gpu_cache_rec *vk_gpu_cache_load(uint32_t gpu_ver, int kind, uint64_t key);
vk_gpu_cache_rec *vk_gpu_cache_load_source(uint32_t gpu_ver, int kind, uint64_t key,
                                           const char *a, const char *b);

/* Persist a complete temporary record and publish it only when no record
 * already exists at the cache path.  Existing valid records are preserved;
 * publication failures are silent and the caller removes only its temporary.
 * Four O_EXCL slots and vfsd-registered identities are shared and retried by
 * every process.  Full slots reject creation; identity mismatches remain
 * bounded orphans.  The original entry points retain their ABI; the source
 * variants bind records to generated GLSL. */
void vk_gpu_cache_store_compute(uint32_t gpu_ver, uint64_t key,
                                const spirv_glsl_info *info,
                                uint32_t unif_dwords,
                                const struct pglc_uniform_binding *bindings,
                                uint32_t nbindings,
                                const void *blob, uint32_t blob_size);

void vk_gpu_cache_store_gfx(uint32_t gpu_ver, uint64_t key,
                            const spirv_geom_layout *glayout,
                            uint32_t xf_dwords,
                            const struct pglc_uniform_binding *xf_bindings,
                            uint32_t nxf_bindings,
                            uint32_t rs_dwords,
                            const struct pglc_uniform_binding *rs_bindings,
                            uint32_t nrs_bindings,
                            const void *blob, uint32_t blob_size);

void vk_gpu_cache_store_compute_source(uint32_t gpu_ver, uint64_t key,
                                       const char *source,
                                       const spirv_glsl_info *info,
                                       uint32_t unif_dwords,
                                       const struct pglc_uniform_binding *bindings,
                                       uint32_t nbindings,
                                       const void *blob, uint32_t blob_size);

void vk_gpu_cache_store_gfx_source(uint32_t gpu_ver, uint64_t key,
                                   const char *xform_source,
                                   const char *raster_source,
                                   const spirv_geom_layout *glayout,
                                   uint32_t xf_dwords,
                                   const struct pglc_uniform_binding *xf_bindings,
                                   uint32_t nxf_bindings,
                                   uint32_t rs_dwords,
                                   const struct pglc_uniform_binding *rs_bindings,
                                   uint32_t nrs_bindings,
                                   const void *blob, uint32_t blob_size);

/* Best-effort removal after a load or daemon upload rejects a record.  An open
 * ramfs record may make removal fail safely; a later attempt can retry it. */
void vk_gpu_cache_invalidate(uint32_t gpu_ver, int kind, uint64_t key);

/* Release a record and everything it owns.  Safe on NULL. */
void vk_gpu_cache_rec_free(vk_gpu_cache_rec *r);

#ifdef __cplusplus
}
#endif

#endif /* VULKAN_GPU_CACHE_H */

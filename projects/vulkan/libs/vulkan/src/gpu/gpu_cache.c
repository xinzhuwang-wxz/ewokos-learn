/*
 * gpu_cache.c - the GPU back-end's on-disk compiled-program cache (gpu_cache.h).
 *
 * WHY IT EXISTS
 * gpu_device.c's per-pipeline prepare is: transpile SPIR-V to GLSL, compile it
 * with the on-device mesa back-end, serialize the result into the daemon's wire
 * blob, upload it.  Of those, the compile dominates by orders of magnitude - it
 * is the vendored mesa GLSL->NIR frontend plus the machine's NIR->QPU/ir3
 * back-end, and on V3D the register-allocation ladder retries whole strategies
 * from scratch.  The graphics route pays it TWICE (the xform kernel and the
 * raster kernel).  None of that output depends on anything but the generated
 * GLSL and the live silicon, yet libvulkan recomputed it on EVERY process
 * launch: portablegl has a shader disk cache, but Vulkan had none at all (its
 * VkPipelineCache object is a no-op stub - see api/pipeline.c).  This closes
 * that gap.
 *
 * WHAT A HIT STILL PAYS
 * The SPIR-V transpile and the per-process vk_program_upload.  The transpile
 * cannot be skipped because the generated GLSL *is* the key (see below), but it
 * is string generation over the module's instruction list - milliseconds.  The
 * upload is one IPC round trip.  The compile and the serialize are gone.
 *
 * KEYING
 * The filename key is FNV-1a over the GENERATED GLSL, not over the app's
 * SPIR-V; it is only a locator.  The record also carries SHA-256 over the same
 * source and the GPU load path compares it with the current transpile, so an
 * FNV collision or a record copied from another key cannot become a hit.  Any
 * change to spirv_to_glsl.c or to spirv_to_geom_kernels changes the emitted
 * text and invalidates the old record.  Keying on the SPIR-V instead would
 * have been cheaper still (it would skip the transpile too) but would have
 * needed a hand-maintained transpiler version, and a missed bump serves stale
 * QPU - which on V3D does not fail cleanly, it can wedge the CSD dispatcher.
 *
 * Two axes the source text cannot cover are validated in the record header:
 *   - gpu_ver, the live generation from vkclient_gpu_version() (also part of
 *     the filename): code emitted for a Pi5 wedges a Pi4's CSD;
 *   - pglc_blob_format_version(), the backend's wire format: a blob written by
 *     a build with a different section layout is rejected before it is
 *     uploaded.  The client must check this itself rather than let the daemon
 *     do it - Adreno's bsp_cl validates only the blob magic - which is why the
 *     pglcompiler contract exposes the value.
 * A semantic blob change that does NOT bump that version still needs
 * VK_GPU_CACHE_VER raised by hand.  If the daemon rejects such a record, the
 * caller discards it, recompiles and publishes a fresh complete record.
 *
 * LIFETIME
 * The directory is on the ramfs mount (/tmp), so records survive an app relaunch
 * but not a reboot - the same lifetime as portablegl's /tmp/pgl_shader_cache.
 *
 * Format (all integer fields native little-endian):
 *   [magic 4][ver 4][wire 4 = pglc_blob_format_version()][gpu_ver 4][kind 4]
 *   [key 8][source SHA-256 32][payload SHA-256 32]
 *   [blob_size 4][layout_size 4][layout layout_size]
 *   [a_nbindings 4][a_dwords 4][a_bindings a_nbindings * sizeof(pglc_uniform_binding)]
 *   [b_nbindings 4][b_dwords 4][b_bindings ...]
 *   [blob blob_size]
 * The source digest binds the record to the exact generated GLSL.  The payload
 * digest covers every byte from blob_size through the blob; fixed header fields
 * are checked directly.  Records are completely written and closed under a
 * temporary name, then published only if the final name is absent (a dedicated
 * vfsd cache-publish command on EwokOS, link+unlink on POSIX hosts).  Existing
 * valid records are never swapped or truncated.  Invalid loads and rejected
 * uploads invalidate their final name so a later compile can rebuild it.
 * /tmp is ramfs, so records survive an app relaunch but not a reboot and need
 * no crash-durability fsync.  Four O_EXCL temporary slots are shared across
 * processes, with their identities registered in vfsd.  Every cache operation
 * retries them; a later process can therefore recover a predecessor's file.
 * Ramfsd rechecks full content while vfsd checks the registered node/current
 * name/hash and refs before deletion.  Missing or mismatched identities stay
 * bounded orphans rather than becoming unverified deletions.
 */
#include "gpu_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>

#ifdef __ewokos__
#include <ewoksys/ipc.h>
#include <ewoksys/proc.h>
#include <ewoksys/proto.h>
#include <ewoksys/vfs.h>
#include <ewoksys/vfsc.h>
#include <ewoksys/devcmd.h>
#endif

#ifndef VK_GPU_CACHE_DIR
#define VK_GPU_CACHE_DIR      "/tmp/vk_shader_cache"
#endif
#define VK_GPU_CACHE_MAGIC    0x43504B56u  /* 'V','K','P','C' */
#define VK_GPU_CACHE_VER      2u
#define VK_GPU_CACHE_HASH_SIZE 32u
/* Bounds on the variable sections.  They are never expected to be reached (a
 * blob is tens of KB and a reflection table tens of entries); they exist so a
 * corrupt or hostile file cannot turn a length field into a huge allocation. */
#define VK_GPU_CACHE_MAX_BLOB (32u * 1024u * 1024u)
#define VK_GPU_CACHE_MAX_BIND 4096u

typedef struct {
    uint32_t state[8];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} cache_hash;

static uint32_t hash_rotr(uint32_t v, unsigned n)
{
    return (v >> n) | (v << (32u - n));
}

static void hash_transform(cache_hash *h, const uint8_t block[64])
{
    static const uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,
        0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,
        0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,
        0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,
        0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,
        0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,
        0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,
        0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,
        0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t w[64], a, b, c, d, e, f, g, hh;
    unsigned i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = hash_rotr(w[i - 15], 7) ^ hash_rotr(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = hash_rotr(w[i - 2], 17) ^ hash_rotr(w[i - 2], 19) ^
                      (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h->state[0]; b = h->state[1]; c = h->state[2]; d = h->state[3];
    e = h->state[4]; f = h->state[5]; g = h->state[6]; hh = h->state[7];
    for (i = 0; i < 64; i++) {
        uint32_t s1 = hash_rotr(e, 6) ^ hash_rotr(e, 11) ^ hash_rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = hh + s1 + ch + k[i] + w[i];
        uint32_t s0 = hash_rotr(a, 2) ^ hash_rotr(a, 13) ^ hash_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h->state[0] += a; h->state[1] += b; h->state[2] += c; h->state[3] += d;
    h->state[4] += e; h->state[5] += f; h->state[6] += g; h->state[7] += hh;
}

static void hash_init(cache_hash *h)
{
    static const uint32_t initial[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    memset(h, 0, sizeof(*h));
    memcpy(h->state, initial, sizeof(initial));
}

static void hash_update(cache_hash *h, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    h->total += size;
    while (size) {
        size_t n = sizeof(h->block) - h->used;
        if (n > size)
            n = size;
        memcpy(h->block + h->used, p, n);
        h->used += n;
        p += n;
        size -= n;
        if (h->used == sizeof(h->block)) {
            hash_transform(h, h->block);
            h->used = 0;
        }
    }
}

static void hash_final(cache_hash *h, uint8_t out[VK_GPU_CACHE_HASH_SIZE])
{
    uint8_t pad[128] = { 0x80 };
    uint8_t length[8];
    uint64_t bits = h->total * 8u;
    size_t pad_size = h->used < 56 ? 56 - h->used : 120 - h->used;
    unsigned i;

    hash_update(h, pad, pad_size);
    for (i = 0; i < 8; i++)
        length[i] = (uint8_t)(bits >> (56 - i * 8));
    hash_update(h, length, sizeof(length));
    for (i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(h->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)h->state[i];
    }
}

static void source_hash(const char *a, const char *b,
                        uint8_t out[VK_GPU_CACHE_HASH_SIZE])
{
    static const uint8_t separator = 0x1f;
    cache_hash h;
    hash_init(&h);
    hash_update(&h, a, strlen(a));
    hash_update(&h, &separator, 1);
    if (b)
        hash_update(&h, b, strlen(b));
    hash_final(&h, out);
}

uint64_t vk_gpu_cache_key(const char *a, const char *b)
{
    uint64_t h = 14695981039346656037ULL;
    const unsigned char *p;
    for (p = (const unsigned char *)a; p && *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    h ^= 0x1Fu; h *= 1099511628211ULL;
    for (p = (const unsigned char *)b; p && *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    return h;
}

/* Record path: VK_GPU_CACHE_DIR/<gpu_ver>_<kind>_<key>.bin */
static void cache_path(char *buf, size_t bufsz, uint32_t gpu_ver, int kind,
                       uint64_t key)
{
    snprintf(buf, bufsz, "%s/%u_%d_%016llx.bin",
             VK_GPU_CACHE_DIR, gpu_ver, kind, (unsigned long long)key);
}

static int cache_publish(const char *tmp, const char *path)
{
#ifdef __ewokos__
    proto_t in, out;
    int res;

    PF->init(&in)->adds(&in, tmp)->adds(&in, path);
    PF->init(&out);
    res = ipc_call(get_vfsd_pid(), VFS_CACHE_PUBLISH, &in, &out);
    PF->clear(&in);
    if (res != 0) {
        PF->clear(&out);
        errno = EIO;
        return -1;
    }
    res = proto_read_int(&out);
    PF->clear(&out);
    if (res != 0) {
        errno = res;
        return -1;
    }
    return 0;
#else
    if (link(tmp, path) != 0)
        return -1;
    return unlink(tmp);
#endif
}

#define VK_GPU_CACHE_TEMP_SLOTS 4u
#define VK_GPU_CACHE_TEMP_MAGIC 0x4d504b56u
#define VK_GPU_CACHE_PATH_MAX 256

typedef struct {
    dev_t dev;
    ino_t ino;
    uintptr_t node;
    int32_t mount_pid;
    size_t size;
    uint8_t digest[VK_GPU_CACHE_HASH_SIZE];
} cache_identity;

#ifdef __ewokos__
static int cache_path_missing(const char *path)
{
    struct stat st;
    return stat(path, &st) != 0 && errno == ENOENT;
}
#endif

static int cache_identity_read(const char *path, cache_identity *identity)
{
    FILE *fp;
    cache_hash hash;
    uint8_t buf[4096];
    dev_t dev = 0;
    ino_t ino = 0;
    uintptr_t node = 0;
    size_t size = 0, n, expected_size;
    int rc = 0;

    memset(identity, 0, sizeof(*identity));
#ifdef __ewokos__
    {
        fsinfo_t info;
        if (vfs_get_by_name(path, &info) != 0)
            return cache_path_missing(path) ? 1 : -1;
        if (info.stat.size < 0)
            return -1;
        node = (uintptr_t)info.node;
        identity->mount_pid = info.mount_pid;
        size = (size_t)info.stat.size;
    }
#else
    {
        struct stat st;
        if (stat(path, &st) != 0)
            return errno == ENOENT ? 1 : -1;
        if (st.st_size < 0)
            return -1;
        dev = st.st_dev;
        ino = st.st_ino;
        size = (size_t)st.st_size;
    }
#endif
    expected_size = size;
    size = 0;
    fp = fopen(path, "rb");
    if (!fp)
        return errno == ENOENT ? 1 : -1;
    hash_init(&hash);
    while ((n = fread(buf, 1, sizeof(buf), fp)) != 0) {
        if (size > (size_t)-1 - n) {
            rc = -1;
            break;
        }
        size += n;
        hash_update(&hash, buf, n);
    }
    if (ferror(fp))
        rc = -1;
    if (fclose(fp) != 0)
        rc = -1;
    if (rc != 0)
        return rc;

#ifdef __ewokos__
    {
        fsinfo_t info;
        if (vfs_get_by_name(path, &info) != 0)
            return cache_path_missing(path) ? 1 : -1;
        if ((uintptr_t)info.node != node || info.stat.size < 0 ||
            (size_t)info.stat.size != expected_size)
            return -1;
    }
#else
    {
        struct stat st;
        if (stat(path, &st) != 0)
            return errno == ENOENT ? 1 : -1;
        if (st.st_dev != dev || st.st_ino != ino || st.st_size < 0 ||
            (size_t)st.st_size != expected_size)
            return -1;
    }
#endif
    identity->dev = dev;
    identity->ino = ino;
    identity->node = node;
    identity->size = size;
    hash_final(&hash, identity->digest);
    return 0;
}

#ifndef __ewokos__
static int cache_identity_equal(const cache_identity *a, const cache_identity *b)
{
    return a->dev == b->dev && a->ino == b->ino && a->node == b->node &&
           a->size == b->size &&
           memcmp(a->digest, b->digest, sizeof(a->digest)) == 0;
}
#endif

static void temp_paths(char *path, char *meta, size_t size, uint32_t slot)
{
    snprintf(path, size, "%s/.tmp_%u", VK_GPU_CACHE_DIR, slot);
    snprintf(meta, size, "%s.meta", path);
}

#ifndef __ewokos__
static int cache_meta_write(const char *tmp, const cache_identity *identity)
{
    char meta[VK_GPU_CACHE_PATH_MAX];
    FILE *fp;
    uint32_t magic = VK_GPU_CACHE_TEMP_MAGIC;
    uint64_t dev = identity->dev, ino = identity->ino, node = identity->node;
    uint64_t size = identity->size;
    int fd, ok;

    snprintf(meta, sizeof(meta), "%s.meta", tmp);
    fd = open(meta, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0)
        return -1;
    fp = fdopen(fd, "wb");
    if (!fp) {
        close(fd);
        return -1;
    }
    ok = fwrite(&magic, 4, 1, fp) == 1 &&
         fwrite(&dev, 8, 1, fp) == 1 && fwrite(&ino, 8, 1, fp) == 1 &&
         fwrite(&node, 8, 1, fp) == 1 && fwrite(&size, 8, 1, fp) == 1 &&
         fwrite(identity->digest, 1, sizeof(identity->digest), fp) ==
             sizeof(identity->digest);
    if (fclose(fp) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

static int cache_meta_read(const char *tmp, cache_identity *identity)
{
    char meta[VK_GPU_CACHE_PATH_MAX];
    FILE *fp;
    uint32_t magic;
    uint64_t dev, ino, node, size;
    int ok = 0;

    memset(identity, 0, sizeof(*identity));
    snprintf(meta, sizeof(meta), "%s.meta", tmp);
    fp = fopen(meta, "rb");
    if (!fp)
        return 1;
    if (fread(&magic, 4, 1, fp) == 1 && magic == VK_GPU_CACHE_TEMP_MAGIC &&
        fread(&dev, 8, 1, fp) == 1 && fread(&ino, 8, 1, fp) == 1 &&
        fread(&node, 8, 1, fp) == 1 && fread(&size, 8, 1, fp) == 1 &&
        fread(identity->digest, 1, sizeof(identity->digest), fp) ==
            sizeof(identity->digest) && fgetc(fp) == EOF && !ferror(fp)) {
        identity->dev = (dev_t)dev;
        identity->ino = (ino_t)ino;
        identity->node = (uintptr_t)node;
        identity->size = (size_t)size;
        ok = 1;
    }
    fclose(fp);
    return ok ? 0 : -1;
}
#endif

#ifndef VK_GPU_CACHE_UNLINK_HOOK
#define VK_GPU_CACHE_UNLINK_HOOK cache_verified_unlink
#endif

static int __attribute__((unused)) cache_verified_unlink(const char *tmp)
{
    int rc;
#ifdef __ewokos__
    cache_identity current;
    proto_t in, out;

    rc = cache_identity_read(tmp, &current);
    if (rc == 1)
        return 0;
    if (rc != 0)
        return -1;
    PF->init(&in)->adds(&in, tmp)->addi(&in, current.node);
    PF->init(&out);
    rc = dev_cntl_by_pid(current.mount_pid, DEV_CMD_CACHE_UNLINK, &in, &out);
    PF->clear(&in);
    PF->clear(&out);
    return rc == 0 || (rc < 0 && errno == ENOENT) ? 0 : -1;
#else
    char meta[VK_GPU_CACHE_PATH_MAX];
    cache_identity expected, current;

    snprintf(meta, sizeof(meta), "%s.meta", tmp);
    rc = cache_identity_read(tmp, &current);
    if (rc == 1) {
        unlink(meta);
        return 0;
    }
    if (rc != 0 || cache_meta_read(tmp, &expected) != 0 ||
        !cache_identity_equal(&expected, &current))
        return -1;
    rc = cache_identity_read(tmp, &current);
    if (rc != 0 || !cache_identity_equal(&expected, &current))
        rc = -1;
    else
        rc = unlink(tmp);
    if (rc == 0 || (rc < 0 && errno == ENOENT)) {
        unlink(meta);
        return 0;
    }
    return -1;
#endif
}

static void cache_recover_temp(void)
{
    char path[VK_GPU_CACHE_PATH_MAX], meta[VK_GPU_CACHE_PATH_MAX];
    uint32_t slot;
    for (slot = 0; slot < VK_GPU_CACHE_TEMP_SLOTS; slot++) {
        temp_paths(path, meta, sizeof(path), slot);
        VK_GPU_CACHE_UNLINK_HOOK(path);
    }
}

static pthread_mutex_t cache_temp_lock = PTHREAD_MUTEX_INITIALIZER;

static void cache_recover_temp_locked(void)
{
    pthread_mutex_lock(&cache_temp_lock);
    cache_recover_temp();
    pthread_mutex_unlock(&cache_temp_lock);
}

static int cache_temp_create(char *tmp, size_t tmp_size)
{
    char meta[VK_GPU_CACHE_PATH_MAX];
    uint32_t slot;
    for (slot = 0; slot < VK_GPU_CACHE_TEMP_SLOTS; slot++) {
        int fd;
        temp_paths(tmp, meta, tmp_size, slot);
        fd = open(tmp, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    return -1;
}

static void cache_ensure_dir(void)
{
    mkdir(VK_GPU_CACHE_DIR, 0755);
}

void vk_gpu_cache_rec_free(vk_gpu_cache_rec *r)
{
    if (!r)
        return;
    free(r->blob);
    free(r->a_bindings);
    free(r->b_bindings);
    free(r);
}

void vk_gpu_cache_invalidate(uint32_t gpu_ver, int kind, uint64_t key)
{
    char path[256];
    cache_recover_temp_locked();
    if (gpu_ver == 0u ||
        (kind != VK_GPU_CACHE_COMPUTE && kind != VK_GPU_CACHE_GFX))
        return;
    cache_path(path, sizeof(path), gpu_ver, kind, key);
    unlink(path);
}

/* Reject a record whose counts fall outside the arrays a dispatch indexes with.
 * The directory lives on a world-writable ramfs, so a record is untrusted input
 * even after its header and key check out. */
static int layout_valid(int kind, const vk_gpu_cache_rec *r)
{
    if (kind == VK_GPU_CACHE_GFX) {
        const spirv_geom_layout *g = &r->glayout;
        if (g->num_attrs    < 0 || g->num_attrs    > SPIRV_MAX_LOCATIONS)      return 0;
        if (g->num_varyings < 0 || g->num_varyings > SPIRV_MAX_LOCATIONS)      return 0;
        if (g->num_samplers < 0 || g->num_samplers > SPIRV_GEOM_MAX_SAMPLERS)  return 0;
        if (g->num_flat     < 0 || g->num_flat     > SPIRV_MAX_FLAT)           return 0;
        return 1;
    }
    {
        const spirv_glsl_info *i = &r->info;
        if (i->num_bindings < 0 || i->num_bindings > SPIRV_MAX_BINDINGS)       return 0;
        if (i->num_inputs   < 0 || i->num_inputs   > SPIRV_MAX_LOCATIONS)      return 0;
        if (i->num_outputs  < 0 || i->num_outputs  > SPIRV_MAX_LOCATIONS)      return 0;
        return 1;
    }
}

static int bindings_valid(const struct pglc_uniform_binding *bindings,
                          uint32_t count, uint32_t dwords)
{
    uint32_t i;
    if (count && !bindings)
        return 0;
    for (i = 0; i < count; i++) {
        const struct pglc_uniform_binding *b = &bindings[i];
        if (!memchr(b->name, '\0', sizeof(b->name)) ||
            b->num_components == 0u || b->dword_offset > dwords ||
            b->num_components > dwords - b->dword_offset)
            return 0;
    }
    return 1;
}

static int cache_read(void *dst, size_t size, size_t count, FILE *fp, cache_hash *h)
{
    size_t done = fread(dst, size, count, fp);
    if (done)
        hash_update(h, dst, size * done);
    return done == count;
}

static vk_gpu_cache_rec *cache_load(uint32_t gpu_ver, int kind, uint64_t key,
                                    const char *a, const char *b)
{
    char path[256];
    FILE *fp;
    vk_gpu_cache_rec *r;
    cache_hash hash;
    uint8_t stored_hash[VK_GPU_CACHE_HASH_SIZE];
    uint8_t actual_hash[VK_GPU_CACHE_HASH_SIZE];
    uint8_t stored_source[VK_GPU_CACHE_HASH_SIZE];
    uint32_t magic, ver, wire, gver, knd, want;
    uint32_t blob_size, layout_size, anb = 0, bnb = 0;
    uint64_t stored;
    int ok = 0, invalidate = 1;

    cache_recover_temp_locked();
    if (gpu_ver == 0u ||
        (kind != VK_GPU_CACHE_COMPUTE && kind != VK_GPU_CACHE_GFX))
        return NULL;

    cache_path(path, sizeof(path), gpu_ver, kind, key);
    fp = fopen(path, "rb");
    if (!fp)
        return NULL;

    r = (vk_gpu_cache_rec *)calloc(1, sizeof(*r));
    if (!r) {
        fclose(fp);
        return NULL;
    }

    if (fread(&magic, 4, 1, fp) != 1 || magic != VK_GPU_CACHE_MAGIC)        goto out;
    if (fread(&ver,   4, 1, fp) != 1 || ver   != VK_GPU_CACHE_VER)           goto out;
    if (fread(&wire,  4, 1, fp) != 1 || wire  != pglc_blob_format_version()) goto out;
    if (fread(&gver,  4, 1, fp) != 1 || gver  != gpu_ver)                    goto out;
    if (fread(&knd,   4, 1, fp) != 1 || knd   != (uint32_t)kind)             goto out;
    if (fread(&stored, 8, 1, fp) != 1 || stored != key)                      goto out;
    if (fread(stored_source, 1, sizeof(stored_source), fp) != sizeof(stored_source))
        goto out;
    if (a) {
        source_hash(a, b, actual_hash);
        if (memcmp(stored_source, actual_hash, sizeof(stored_source)) != 0)
            goto out;
    }
    if (fread(stored_hash, 1, sizeof(stored_hash), fp) != sizeof(stored_hash))
        goto out;

    hash_init(&hash);
    if (!cache_read(&blob_size, 4, 1, fp, &hash) ||
        blob_size == 0u || blob_size > VK_GPU_CACHE_MAX_BLOB)                goto out;
    if (!cache_read(&layout_size, 4, 1, fp, &hash))                          goto out;
    want = (kind == VK_GPU_CACHE_GFX) ? (uint32_t)sizeof(spirv_geom_layout)
                                      : (uint32_t)sizeof(spirv_glsl_info);
    if (layout_size != want)                                                 goto out;

    if (kind == VK_GPU_CACHE_GFX) {
        if (!cache_read(&r->glayout, sizeof(r->glayout), 1, fp, &hash))       goto out;
    } else {
        if (!cache_read(&r->info, sizeof(r->info), 1, fp, &hash))             goto out;
    }
    if (!layout_valid(kind, r))                                              goto out;

    if (!cache_read(&anb, 4, 1, fp, &hash) || anb > VK_GPU_CACHE_MAX_BIND)   goto out;
    if (!cache_read(&r->a_dwords, 4, 1, fp, &hash))                          goto out;
    if (anb) {
        r->a_bindings = (struct pglc_uniform_binding *)
                        calloc(anb, sizeof(*r->a_bindings));
        if (!r->a_bindings) {
            invalidate = 0;
            goto out;
        }
        if (!cache_read(r->a_bindings, sizeof(*r->a_bindings), anb, fp, &hash))
            goto out;
        r->a_nbindings = anb;
    }

    if (!cache_read(&bnb, 4, 1, fp, &hash) || bnb > VK_GPU_CACHE_MAX_BIND)   goto out;
    if (!cache_read(&r->b_dwords, 4, 1, fp, &hash))                          goto out;
    if (bnb) {
        r->b_bindings = (struct pglc_uniform_binding *)
                        calloc(bnb, sizeof(*r->b_bindings));
        if (!r->b_bindings) {
            invalidate = 0;
            goto out;
        }
        if (!cache_read(r->b_bindings, sizeof(*r->b_bindings), bnb, fp, &hash))
            goto out;
        r->b_nbindings = bnb;
    }
    if (kind == VK_GPU_CACHE_COMPUTE && bnb != 0u)                           goto out;
    if (!bindings_valid(r->a_bindings, anb, r->a_dwords) ||
        !bindings_valid(r->b_bindings, bnb, r->b_dwords))                    goto out;

    r->blob = (uint8_t *)malloc(blob_size);
    if (!r->blob) {
        invalidate = 0;
        goto out;
    }
    if (!cache_read(r->blob, 1, blob_size, fp, &hash))                       goto out;
    r->blob_size = blob_size;
    hash_final(&hash, actual_hash);
    if (memcmp(stored_hash, actual_hash, sizeof(stored_hash)) != 0)          goto out;
    if (fgetc(fp) != EOF || ferror(fp))                                      goto out;
    ok = 1;

out:
    fclose(fp);
    if (!ok) {
        vk_gpu_cache_rec_free(r);
        if (invalidate)
            unlink(path);
        return NULL;
    }
    return r;
}

vk_gpu_cache_rec *vk_gpu_cache_load(uint32_t gpu_ver, int kind, uint64_t key)
{
    return cache_load(gpu_ver, kind, key, NULL, NULL);
}

vk_gpu_cache_rec *vk_gpu_cache_load_source(uint32_t gpu_ver, int kind, uint64_t key,
                                           const char *a, const char *b)
{
    if (!a)
        return NULL;
    return cache_load(gpu_ver, kind, key, a, b);
}

static int cache_write_part(const void *src, size_t size, size_t count, FILE *fp)
{
    return fwrite(src, size, count, fp) == count;
}

static void cache_write_unlocked(uint32_t gpu_ver, int kind, uint64_t key,
                        const char *source_a, const char *source_b,
                        const void *layout, uint32_t layout_size,
                        const struct pglc_uniform_binding *ab, uint32_t anb,
                        uint32_t adw,
                        const struct pglc_uniform_binding *bb, uint32_t bnb,
                        uint32_t bdw,
                        const void *blob, uint32_t blob_size)
{
    char path[256], tmp[256];
    FILE *fp;
    cache_hash hash;
    uint8_t source_digest[VK_GPU_CACHE_HASH_SIZE] = { 0 };
    uint8_t payload_digest[VK_GPU_CACHE_HASH_SIZE];
    uint32_t magic = VK_GPU_CACHE_MAGIC, ver = VK_GPU_CACHE_VER;
    uint32_t wire = pglc_blob_format_version(), knd = (uint32_t)kind;
    uint32_t want = (kind == VK_GPU_CACHE_GFX) ? (uint32_t)sizeof(spirv_geom_layout)
                                               : (uint32_t)sizeof(spirv_glsl_info);
    int fd, ok;

    cache_recover_temp();
    if (gpu_ver == 0u || !layout || !blob || blob_size == 0u ||
        blob_size > VK_GPU_CACHE_MAX_BLOB || layout_size != want ||
        anb > VK_GPU_CACHE_MAX_BIND || bnb > VK_GPU_CACHE_MAX_BIND ||
        (kind == VK_GPU_CACHE_COMPUTE && bnb != 0u))
        return;
    if (anb && !ab) anb = 0;
    if (bnb && !bb) bnb = 0;
    if (!bindings_valid(ab, anb, adw) || !bindings_valid(bb, bnb, bdw))
        return;

    if (source_a)
        source_hash(source_a, source_b, source_digest);
    hash_init(&hash);
    hash_update(&hash, &blob_size, 4);
    hash_update(&hash, &layout_size, 4);
    hash_update(&hash, layout, layout_size);
    hash_update(&hash, &anb, 4);
    hash_update(&hash, &adw, 4);
    if (anb)
        hash_update(&hash, ab, (size_t)anb * sizeof(*ab));
    hash_update(&hash, &bnb, 4);
    hash_update(&hash, &bdw, 4);
    if (bnb)
        hash_update(&hash, bb, (size_t)bnb * sizeof(*bb));
    hash_update(&hash, blob, blob_size);
    hash_final(&hash, payload_digest);

    cache_ensure_dir();
    cache_path(path, sizeof(path), gpu_ver, kind, key);
    fd = cache_temp_create(tmp, sizeof(tmp));
    if (fd < 0)
        return;
    fp = fdopen(fd, "wb");
    if (!fp) {
        cache_identity identity;
        close(fd);
#ifdef __ewokos__
        if (cache_identity_read(tmp, &identity) == 0 &&
            vfs_cache_register(getpid(), tmp, identity.node, identity.size,
                               identity.digest) == 0)
            cache_verified_unlink(tmp);
#else
        if (cache_identity_read(tmp, &identity) == 0 &&
            cache_meta_write(tmp, &identity) == 0)
            VK_GPU_CACHE_UNLINK_HOOK(tmp);
#endif
        return;
    }

    ok = cache_write_part(&magic, 4, 1, fp) &&
         cache_write_part(&ver, 4, 1, fp) &&
         cache_write_part(&wire, 4, 1, fp) &&
         cache_write_part(&gpu_ver, 4, 1, fp) &&
         cache_write_part(&knd, 4, 1, fp) &&
         cache_write_part(&key, 8, 1, fp) &&
         cache_write_part(source_digest, 1, sizeof(source_digest), fp) &&
         cache_write_part(payload_digest, 1, sizeof(payload_digest), fp) &&
         cache_write_part(&blob_size, 4, 1, fp) &&
         cache_write_part(&layout_size, 4, 1, fp) &&
         cache_write_part(layout, layout_size, 1, fp) &&
         cache_write_part(&anb, 4, 1, fp) &&
         cache_write_part(&adw, 4, 1, fp) &&
         (!anb || cache_write_part(ab, sizeof(*ab), anb, fp)) &&
         cache_write_part(&bnb, 4, 1, fp) &&
         cache_write_part(&bdw, 4, 1, fp) &&
         (!bnb || cache_write_part(bb, sizeof(*bb), bnb, fp)) &&
         cache_write_part(blob, 1, blob_size, fp);
    if (fclose(fp) != 0)
        ok = 0;
    {
        cache_identity identity;
#ifdef __ewokos__
        if (cache_identity_read(tmp, &identity) != 0 ||
            vfs_cache_register(getpid(), tmp, identity.node, identity.size,
                               identity.digest) != 0)
            return;
#ifdef VK_GPU_CACHE_PUBLISH_HOOK
#define cache_publish_call VK_GPU_CACHE_PUBLISH_HOOK
#else
#define cache_publish_call cache_publish
#endif
        if (ok && cache_publish_call(tmp, path) == 0) {
            vfs_cache_forget(tmp, identity.node);
            return;
        }
#else
        char meta[VK_GPU_CACHE_PATH_MAX];
        if (cache_identity_read(tmp, &identity) != 0 ||
            cache_meta_write(tmp, &identity) != 0)
            return;
        snprintf(meta, sizeof(meta), "%s.meta", tmp);
        if (ok && cache_publish(tmp, path) == 0) {
            unlink(meta);
            return;
        }
#endif
    }
    VK_GPU_CACHE_UNLINK_HOOK(tmp);
}

static void cache_write(uint32_t gpu_ver, int kind, uint64_t key,
                        const char *source_a, const char *source_b,
                        const void *layout, uint32_t layout_size,
                        const struct pglc_uniform_binding *ab, uint32_t anb,
                        uint32_t adw,
                        const struct pglc_uniform_binding *bb, uint32_t bnb,
                        uint32_t bdw,
                        const void *blob, uint32_t blob_size)
{
    pthread_mutex_lock(&cache_temp_lock);
    cache_write_unlocked(gpu_ver, kind, key, source_a, source_b,
                         layout, layout_size, ab, anb, adw, bb, bnb, bdw,
                         blob, blob_size);
    pthread_mutex_unlock(&cache_temp_lock);
}

void vk_gpu_cache_store_compute(uint32_t gpu_ver, uint64_t key,
                                const spirv_glsl_info *info,
                                uint32_t unif_dwords,
                                const struct pglc_uniform_binding *bindings,
                                uint32_t nbindings,
                                const void *blob, uint32_t blob_size)
{
    cache_write(gpu_ver, VK_GPU_CACHE_COMPUTE, key, NULL, NULL,
                info, (uint32_t)sizeof(*info),
                bindings, nbindings, unif_dwords,
                NULL, 0u, 0u,
                blob, blob_size);
}

void vk_gpu_cache_store_gfx(uint32_t gpu_ver, uint64_t key,
                            const spirv_geom_layout *glayout,
                            uint32_t xf_dwords,
                            const struct pglc_uniform_binding *xf_bindings,
                            uint32_t nxf_bindings,
                            uint32_t rs_dwords,
                            const struct pglc_uniform_binding *rs_bindings,
                            uint32_t nrs_bindings,
                            const void *blob, uint32_t blob_size)
{
    cache_write(gpu_ver, VK_GPU_CACHE_GFX, key, NULL, NULL,
                glayout, (uint32_t)sizeof(*glayout),
                xf_bindings, nxf_bindings, xf_dwords,
                rs_bindings, nrs_bindings, rs_dwords,
                blob, blob_size);
}

void vk_gpu_cache_store_compute_source(uint32_t gpu_ver, uint64_t key,
                                       const char *source,
                                       const spirv_glsl_info *info,
                                       uint32_t unif_dwords,
                                       const struct pglc_uniform_binding *bindings,
                                       uint32_t nbindings,
                                       const void *blob, uint32_t blob_size)
{
    cache_write(gpu_ver, VK_GPU_CACHE_COMPUTE, key, source, NULL,
                info, (uint32_t)sizeof(*info),
                bindings, nbindings, unif_dwords,
                NULL, 0u, 0u, blob, blob_size);
}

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
                                   const void *blob, uint32_t blob_size)
{
    cache_write(gpu_ver, VK_GPU_CACHE_GFX, key, xform_source, raster_source,
                glayout, (uint32_t)sizeof(*glayout),
                xf_bindings, nxf_bindings, xf_dwords,
                rs_bindings, nrs_bindings, rs_dwords, blob, blob_size);
}

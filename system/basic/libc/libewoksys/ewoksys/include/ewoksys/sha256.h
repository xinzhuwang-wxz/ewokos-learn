#ifndef EWOKSYS_SHA256_H
#define EWOKSYS_SHA256_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EWOK_SHA256_SIZE 32u

typedef struct {
    uint32_t state[8];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} ewok_sha256_ctx;

static uint32_t ewok_sha256_rotr(uint32_t v, unsigned n)
{
    return (v >> n) | (v << (32u - n));
}

static void ewok_sha256_transform(ewok_sha256_ctx *h, const uint8_t block[64])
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
        uint32_t s0 = ewok_sha256_rotr(w[i - 15], 7) ^ ewok_sha256_rotr(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = ewok_sha256_rotr(w[i - 2], 17) ^ ewok_sha256_rotr(w[i - 2], 19) ^
                      (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h->state[0]; b = h->state[1]; c = h->state[2]; d = h->state[3];
    e = h->state[4]; f = h->state[5]; g = h->state[6]; hh = h->state[7];
    for (i = 0; i < 64; i++) {
        uint32_t s1 = ewok_sha256_rotr(e, 6) ^ ewok_sha256_rotr(e, 11) ^ ewok_sha256_rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = hh + s1 + ch + k[i] + w[i];
        uint32_t s0 = ewok_sha256_rotr(a, 2) ^ ewok_sha256_rotr(a, 13) ^ ewok_sha256_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h->state[0] += a; h->state[1] += b; h->state[2] += c; h->state[3] += d;
    h->state[4] += e; h->state[5] += f; h->state[6] += g; h->state[7] += hh;
}

static void ewok_sha256_init(ewok_sha256_ctx *h)
{
    static const uint32_t initial[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    memset(h, 0, sizeof(*h));
    memcpy(h->state, initial, sizeof(initial));
}

static void ewok_sha256_update(ewok_sha256_ctx *h, const void *data, size_t size)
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
            ewok_sha256_transform(h, h->block);
            h->used = 0;
        }
    }
}

static void ewok_sha256_final(ewok_sha256_ctx *h, uint8_t out[EWOK_SHA256_SIZE])
{
    uint8_t pad[128] = { 0x80 };
    uint8_t length[8];
    uint64_t bits = h->total * 8u;
    size_t pad_size = h->used < 56 ? 56 - h->used : 120 - h->used;
    unsigned i;

    ewok_sha256_update(h, pad, pad_size);
    for (i = 0; i < 8; i++)
        length[i] = (uint8_t)(bits >> (56 - i * 8));
    ewok_sha256_update(h, length, sizeof(length));
    for (i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(h->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)h->state[i];
    }
}

#ifdef __cplusplus
}
#endif

#endif

#!/usr/bin/env python3
import argparse
import os
import subprocess
import tempfile
from pathlib import Path

HARNESS = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define SND_WRITE_TIMEOUT_MS 2000
#ifndef SND66_WRITE_PROBE
#define SND66_WRITE_PROBE(...) ((void)0)
#endif

typedef void *virtio_dev_t;
typedef struct { int unused; } vdevice_t;
typedef struct { int unused; } fsinfo_t;
struct pcm_config { int bit_depth; int channels; };
static struct {
    virtio_dev_t dev;
    struct pcm_config pcm_cfg;
    int stream_id;
    int open_count;
    int occupied_pid;
    uint32_t occupied_uuid;
    int volume_percent;
    bool configured;
    bool prepared;
    bool started;
} _snd;

static int snd_owner_pid(int pid) { return pid; }
typedef struct { uint32_t uuid; int state; } procinfo_t;
#define UNUSED 0
#define ZOMBIE 1
static int dead_pid = -1;
static __attribute__((unused)) int proc_info(int pid, procinfo_t *info) {
    if (pid == dead_pid)
        return -1;
    info->uuid = 1000U + (uint32_t)pid;
    info->state = 2;
    return 0;
}
static int release_calls;
static void slog(const char *format, ...) { (void)format; }
static int snd_stop_and_release(bool reset_config)
{
    release_calls++;
    _snd.configured = false;
    _snd.prepared = false;
    _snd.started = false;
    (void)reset_config;
    return 0;
}
static int prepare_calls;
static int start_calls;
static int snd_prepare_stream(void)
{
    prepare_calls++;
    _snd.prepared = true;
    return 0;
}
static int snd_start_stream(void)
{
    start_calls++;
    _snd.started = true;
    return 0;
}
static void virtio_snd_clear_error(virtio_dev_t dev) { (void)dev; }

static uint8_t captured[16384];
static size_t captured_size;
static int write_calls;
static int fail_next_write;
static int virtio_snd_tx_write(virtio_dev_t dev, uint32_t stream_id,
                               const void *data, uint32_t size, uint32_t timeout_ms)
{
    (void)dev;
    (void)stream_id;
    (void)timeout_ms;
    write_calls++;
    if (fail_next_write)
    {
        fail_next_write = 0;
        return -32;
    }
    if (captured_size + size > sizeof(captured))
        return -1;
    memcpy(captured + captured_size, data, size);
    captured_size += size;
    return (int)size;
}

static int snd_open(vdevice_t *dev, int fd, int from_pid, fsinfo_t *info,
                    int oflag, void *p);
static int snd_close(vdevice_t *dev, int fd, int from_pid, uint32_t node,
                     fsinfo_t *info, void *p);
static int snd_write(vdevice_t *dev, int fd, int from_pid, fsinfo_t *info,
                     const void *buf, int size, off_t offset, void *p);

static int64_t sample_value(uint32_t index, int bits, uint32_t *state)
{
    int64_t minimum = -(1LL << (bits - 1));
    int64_t maximum = (1LL << (bits - 1)) - 1;
    if (index < 8)
    {
        switch (index)
        {
        case 0: return minimum;
        case 1: return maximum;
        case 2: return -1;
        case 3: return 0;
        case 4: return 1;
        case 5: return maximum / 2;
        case 6: return minimum / 2;
        default: return 123;
        }
    }
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return minimum + (int64_t)(x % (1ULL << bits));
}

static void encode_sample(uint8_t *dst, int64_t value, int bit_depth)
{
    int bits = bit_depth < 0 ? -bit_depth : bit_depth;
    uint64_t encoded = bit_depth == -8 ? (uint64_t)(value + 128) :
                       (uint64_t)value & ((1ULL << bits) - 1);
    for (int byte = 0; byte < bits / 8; byte++)
        dst[byte] = (uint8_t)(encoded >> (byte * 8));
}

static int64_t decode_sample(const uint8_t *src, int bit_depth)
{
    int bits = bit_depth < 0 ? -bit_depth : bit_depth;
    uint64_t encoded = 0;
    for (int byte = 0; byte < bits / 8; byte++)
        encoded |= (uint64_t)src[byte] << (byte * 8);
    if (bit_depth == -8)
        return (int64_t)encoded - 128;
    if (bits < 64 && (encoded & (1ULL << (bits - 1))) != 0)
        encoded |= ~((1ULL << bits) - 1);
    return (int64_t)encoded;
}

static void fill_pcm(uint8_t *buf, int size, int bit_depth)
{
    int bits = bit_depth < 0 ? -bit_depth : bit_depth;
    uint32_t state = 0x39504c4dU;
    for (int offset = 0; offset < size; offset += bits / 8)
    {
        int64_t value = sample_value((uint32_t)(offset / (bits / 8)), bits, &state);
        encode_sample(buf + offset, value, bit_depth);
    }
}

static void reference_volume(uint8_t *buf, int size, int bit_depth, int volume)
{
    int bits = bit_depth < 0 ? -bit_depth : bit_depth;
    for (int offset = 0; offset < size; offset += bits / 8)
    {
        int64_t value = decode_sample(buf + offset, bit_depth);
        value = value * volume / 100;
        encode_sample(buf + offset, value, bit_depth);
    }
}

static void reset_driver(int bit_depth, int volume)
{
    memset(&_snd, 0, sizeof(_snd));
    _snd.configured = true;
    _snd.occupied_pid = 39;
    _snd.volume_percent = volume;
    _snd.pcm_cfg.bit_depth = bit_depth;
    _snd.pcm_cfg.channels = 2;
    captured_size = 0;
    write_calls = 0;
    prepare_calls = 0;
    start_calls = 0;
    fail_next_write = 0;
    release_calls = 0;
}

static int run_case(int bit_depth, int size, int volume)
{
    uint8_t input[8192];
    uint8_t original[8192];
    uint8_t expected[8192];
    fill_pcm(input, size, bit_depth);
    memcpy(original, input, (size_t)size);
    memcpy(expected, input, (size_t)size);
    reference_volume(expected, size, bit_depth, volume);
    reset_driver(bit_depth, volume);
    int ret = snd_write(NULL, 0, 39, NULL, input, size, 0, NULL);
    if (ret != size || captured_size != (size_t)size ||
        memcmp(captured, expected, (size_t)size) != 0 ||
        memcmp(input, original, (size_t)size) != 0 ||
        !_snd.prepared || !_snd.started)
    {
        fprintf(stderr, "case failed: bit=%d size=%d volume=%d ret=%d captured=%zu\n",
                bit_depth, size, volume, ret, captured_size);
        return 1;
    }
    if (volume < 100 && size > 4096 && write_calls < 2)
    {
        fprintf(stderr, "large write was not chunked: bit=%d calls=%d\n", bit_depth, write_calls);
        return 1;
    }
    return 0;
}

static int run_error_recovery(void)
{
    uint8_t input[1536];
    uint8_t expected[1536];
    fill_pcm(input, sizeof(input), 24);
    memcpy(expected, input, sizeof(input));
    reference_volume(expected, sizeof(expected), 24, 50);
    reset_driver(24, 50);
    fail_next_write = 1;
    int ret = snd_write(NULL, 0, 39, NULL, input, sizeof(input), 0, NULL);
    if (ret != -32 || _snd.prepared || _snd.started)
    {
        fprintf(stderr, "injected error did not reset stream: ret=%d\n", ret);
        return 1;
    }
    captured_size = 0;
    ret = snd_write(NULL, 0, 39, NULL, input, sizeof(input), 0, NULL);
    if (ret != (int)sizeof(input) || prepare_calls != 2 || start_calls != 2 ||
        captured_size != sizeof(input) || memcmp(captured, expected, sizeof(input)) != 0)
    {
        fprintf(stderr, "recovery failed: ret=%d prepare=%d start=%d captured=%zu\n",
                ret, prepare_calls, start_calls, captured_size);
        return 1;
    }
    return 0;
}

static int run_ownership_lifecycle(void)
{
    (void)slog;
    memset(&_snd, 0, sizeof(_snd));
    release_calls = 0;
    int first = snd_open(NULL, 3, 39, NULL, 0, NULL);
    _snd.configured = true;
    int releases_after_first = release_calls;
    int second = snd_open(NULL, 4, 39, NULL, 0, NULL);
    int count_after_second = _snd.open_count;
    int releases_after_second = release_calls;
    int contender = snd_open(NULL, 5, 40, NULL, 0, NULL);
    int contender_close = snd_close(NULL, 5, 40, 0, NULL, NULL);
    int owner_after_contender = _snd.occupied_pid;
    int count_after_contender = _snd.open_count;
    int first_close = snd_close(NULL, 3, 39, 0, NULL, NULL);
    int count_after_first_close = _snd.open_count;
    int configured_after_first_close = _snd.configured;
    int second_close = snd_close(NULL, 4, 39, 0, NULL, NULL);
    int count_after_last_close = _snd.open_count;
    int owner_after_last_close = _snd.occupied_pid;
    int configured_after_last_close = _snd.configured;
    int reopened = snd_open(NULL, 6, 40, NULL, 0, NULL);
    int reopened_owner = _snd.occupied_pid;
    printf("SND_OWNER_HOST first=%d second=%d count2=%d releases=%d/%d contender=%d contender_close=%d owner=%d count=%d close=%d/%d count1=%d configured=%d/%d final_owner=%d reopened=%d owner=%d\n",
           first, second, count_after_second, releases_after_first,
           releases_after_second, contender, contender_close,
           owner_after_contender, count_after_contender, first_close,
           second_close, count_after_first_close, configured_after_first_close,
           configured_after_last_close, owner_after_last_close, reopened,
           reopened_owner);
    if (first != 0 || second != 0 || count_after_second != 2 ||
        releases_after_second != releases_after_first || contender >= 0 ||
        contender_close >= 0 || owner_after_contender != 39 ||
        count_after_contender != 2 || first_close != 0 || second_close != 0 ||
        count_after_first_close != 1 || !configured_after_first_close ||
        count_after_last_close != 0 || configured_after_last_close ||
        owner_after_last_close != 0 || reopened != 0 || reopened_owner != 40)
        return 1;
    return 0;
}

static int run_stale_owner_recovery(void)
{
    memset(&_snd, 0, sizeof(_snd));
    release_calls = 0;
    dead_pid = -1;
    if (snd_open(NULL, 3, 39, NULL, 0, NULL) != 0)
        return 1;
    dead_pid = 39;
    int reopened = snd_open(NULL, 4, 40, NULL, 0, NULL);
    int owner = _snd.occupied_pid;
    int count = _snd.open_count;
    int same_owner = snd_open(NULL, 5, 40, NULL, 0, NULL);
    int count_after_same = _snd.open_count;
    if (reopened != 0 || owner != 40 || count != 1 || same_owner != 0 || count_after_same != 2)
    {
        fprintf(stderr, "stale owner was not recovered: reopened=%d owner=%d count=%d same=%d count2=%d\n",
                reopened, owner, count, same_owner, count_after_same);
        return 1;
    }
    _snd.occupied_uuid = 1;
    if (snd_open(NULL, 6, 41, NULL, 0, NULL) != 0 || _snd.occupied_pid != 41 || _snd.open_count != 1)
    {
        fprintf(stderr, "recycled pid owner was not recovered\n");
        return 1;
    }
    dead_pid = -1;
    puts("SND_STALE_OWNER_RECOVERY_PASS");
    return 0;
}

int main(void)
{
    static const int depths[] = {8, -8, 16, 24, 32};
    static const int sizes[] = {1536, 6144};
    static const int volumes[] = {0, 50, 100};
    int cases = 0;
    for (unsigned int d = 0; d < sizeof(depths) / sizeof(depths[0]); d++)
        for (unsigned int s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++)
            for (unsigned int v = 0; v < sizeof(volumes) / sizeof(volumes[0]); v++)
            {
                if (run_case(depths[d], sizes[s], volumes[v]) != 0)
                    return 1;
                cases++;
            }
    if (run_error_recovery() != 0)
        return 1;
    if (run_ownership_lifecycle() != 0)
        return 1;
    if (run_stale_owner_recovery() != 0)
        return 1;
    printf("SND_DRIVER_HOST_PASS cases=%d error_recovery=1 ownership=1 stale_recovery=1\n", cases);
    return 0;
}
'''


def extract_function(source, name):
    start = source.index(f"static ", source.index(name) - 32)
    brace = source.index("{", start)
    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise ValueError(f"unterminated function {name}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    source = args.source.read_text()
    extracted = []
    if "static int snd_owner_alive" in source:
        extracted.append(extract_function(source, "snd_owner_alive"))
    extracted.extend((extract_function(source, "snd_open"),
                      extract_function(source, "snd_close"),
                      extract_function(source, "snd_apply_volume"),
                      extract_function(source, "snd_write")))
    functions = "\n\n".join(extracted)
    with tempfile.TemporaryDirectory(dir=args.output_dir) as temporary:
        temporary = Path(temporary)
        harness = temporary / "snd_driver_host_test.c"
        binary = temporary / "snd_driver_host_test"
        harness.write_text(HARNESS + "\n\n" + functions)
        subprocess.run([
            args.cc, "-std=c99", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
            str(harness), "-o", str(binary),
        ], check=True)
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1")
        subprocess.run([str(binary)], check=True, env=env)


if __name__ == "__main__":
    main()

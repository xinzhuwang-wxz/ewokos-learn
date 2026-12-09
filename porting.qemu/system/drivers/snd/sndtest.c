#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ewoksys/proto.h>
#include <ewoksys/vdevice.h>

#define CTRL_PCM_DEV_HW 0xF0
#define CTRL_PCM_DEV_PRPARE 0xF2
#define CTRL_PCM_BUF_AVAIL 0xF3
#define CTRL_SND_SET_VOLUME 0xF8
#define CTRL_SND_GET_VOLUME 0xF9
#define CTRL_SND_GET_STATS 0xFA

struct pcm_config
{
    int bit_depth;
    int rate;
    int channels;
    int period_size;
    int period_count;
    int start_threshold;
    int stop_threshold;
};

static int snd_control_int(int cmd, int value)
{
    proto_t in;
    proto_t out;
    PF->init(&in)->addi(&in, value);
    PF->init(&out);
    int ret = dev_cntl("/dev/sound0", cmd, &in, &out);
    if (ret == 0)
        ret = proto_read_int(&out);
    PF->clear(&in);
    PF->clear(&out);
    return ret;
}

static int snd_hw_params(const struct pcm_config *cfg)
{
    proto_t in;
    proto_t out;
    PF->init(&in)->add(&in, cfg, sizeof(*cfg));
    PF->init(&out);
    int ret = dev_cntl("/dev/sound0", CTRL_PCM_DEV_HW, &in, &out);
    if (ret == 0)
        ret = proto_read_int(&out);
    PF->clear(&in);
    PF->clear(&out);
    return ret;
}

static int snd_stats(int *xrun_count, int *last_error, int *stream_id)
{
    proto_t in;
    proto_t out;
    PF->init(&in);
    PF->init(&out);
    int ret = dev_cntl("/dev/sound0", CTRL_SND_GET_STATS, &in, &out);
    if (ret == 0)
    {
        *xrun_count = proto_read_int(&out);
        *last_error = proto_read_int(&out);
        *stream_id = proto_read_int(&out);
    }
    PF->clear(&in);
    PF->clear(&out);
    return ret;
}

static int64_t sample_value(uint32_t index, int bits, uint32_t *state)
{
    int64_t minimum = -(1LL << (bits - 1));
    int64_t maximum = (1LL << (bits - 1)) - 1;
    if (index < 8)
    {
        static const uint8_t selectors[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        switch (selectors[index])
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
    uint64_t span = 1ULL << bits;
    return minimum + (int64_t)(x % span);
}

static void fill_pcm(uint8_t *buf, int size, int bit_depth)
{
    int bits = bit_depth < 0 ? -bit_depth : bit_depth;
    int width = bits / 8;
    uint32_t state = 0x39504c4dU;
    for (int offset = 0; offset < size; offset += width)
    {
        int64_t value = sample_value((uint32_t)(offset / width), bits, &state);
        uint64_t encoded;
        if (bit_depth == -8)
            encoded = (uint64_t)(value + 128);
        else
            encoded = (uint64_t)value & ((1ULL << bits) - 1);
        for (int byte = 0; byte < width; byte++)
            buf[offset + byte] = (uint8_t)(encoded >> (byte * 8));
    }
}

static int configure(int bit_depth)
{
    struct pcm_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.bit_depth = bit_depth;
    cfg.rate = 8000;
    cfg.channels = 2;
    cfg.period_size = 256;
    cfg.period_count = 4;
    cfg.start_threshold = 256;
    cfg.stop_threshold = 1024;
    return snd_hw_params(&cfg);
}

static int write_vector(int fd, int size, int bit_depth)
{
    uint8_t *buf = malloc((size_t)size);
    if (buf == NULL)
        return -1;
    fill_pcm(buf, size, bit_depth);
    int ret = write(fd, buf, size);
    free(buf);
    return ret;
}

static int open_sound(void)
{
    for (int attempt = 0; attempt < 100; attempt++)
    {
        int fd = open("/dev/sound0", O_RDWR);
        if (fd >= 0)
        {
            if (attempt > 0)
                printf("SNDTEST_OPEN_ACQUIRED attempt=%d\n", attempt);
            return fd;
        }
        if (attempt == 0)
            printf("SNDTEST_OPEN_BUSY retrying\n");
        usleep(100000);
    }
    printf("SNDTEST_OPEN_FAIL retries=100\n");
    return -1;
}

static int run_case(int bit_depth, int size, int volume)
{
    int fd = open_sound();
    if (fd < 0)
        return 1;
    int ret = snd_control_int(CTRL_SND_SET_VOLUME, volume);
    int volume_ret = ret;
    if (ret == 0)
        ret = configure(bit_depth);
    int config_ret = ret;
    if (ret == 0)
        ret = write_vector(fd, size, bit_depth);
    printf("SNDTEST_CASE bit=%d size=%d volume=%d volume_ret=%d config_ret=%d write=%d\n",
           bit_depth, size, volume, volume_ret, config_ret, ret);
    usleep(1000000);
    close(fd);
    if (ret != size)
        return 1;
    printf("SNDTEST_PASS case\n");
    return 0;
}

static int run_invalid(void)
{
    int fd = open_sound();
    if (fd < 0)
        return 1;

    int unsupported_12 = configure(12);
    int unsupported_u16 = configure(-16);
    int initial_volume = snd_control_int(CTRL_SND_GET_VOLUME, 0);
    int invalid_low = snd_control_int(CTRL_SND_SET_VOLUME, -1);
    int invalid_high = snd_control_int(CTRL_SND_SET_VOLUME, 101);
    int retained_volume = snd_control_int(CTRL_SND_GET_VOLUME, 0);
    printf("SNDTEST_INVALID bit12=%d u16=%d volume=%d low=%d high=%d retained=%d\n",
         unsupported_12, unsupported_u16, initial_volume,
         invalid_low, invalid_high, retained_volume);

    int ret = snd_control_int(CTRL_SND_SET_VOLUME, 50);
    if (ret == 0)
        ret = configure(16);
    if (ret == 0)
        ret = write_vector(fd, 1536, 16);
    printf("SNDTEST_INVALID_RECOVERY write=%d\n", ret);
    usleep(300000);
    close(fd);

    if (unsupported_12 >= 0 || unsupported_u16 >= 0 || initial_volume != 100 ||
        invalid_low >= 0 || invalid_high >= 0 || retained_volume != 100 || ret != 1536)
        return 1;
    printf("SNDTEST_PASS invalid\n");
    return 0;
}

static int run_xrun(void)
{
    usleep(3000000);
    int fd = open_sound();
    if (fd < 0)
        return 1;
    int ret = configure(16);
    printf("SNDTEST_XRUN_CONFIGURE ret=%d avail=%d\n", ret,
           snd_control_int(CTRL_PCM_BUF_AVAIL, 0));
    int xrun_before = 0;
    int last_error = 0;
    int stream_id = -1;
    if (ret == 0)
        ret = snd_stats(&xrun_before, &last_error, &stream_id);
    if (ret == 0)
        ret = write_vector(fd, 1536, 16);
    if (ret != 1536)
    {
        close(fd);
        return 1;
    }

    int xrun_count = 0;
    for (int attempt = 0; attempt < 40 && xrun_count == xrun_before; attempt++)
    {
        usleep(100000);
        int stats_ret = snd_stats(&xrun_count, &last_error, &stream_id);
        if (attempt == 0 || stats_ret != 0 || xrun_count != xrun_before)
            printf("SNDTEST_XRUN_POLL attempt=%d ret=%d count=%d error=%d stream=%d\n",
                   attempt, stats_ret, xrun_count, last_error, stream_id);
        if (stats_ret != 0)
            break;
    }
    int avail_before = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
    printf("SNDTEST_XRUN before=%d count=%d error=%d stream=%d avail=%d\n",
           xrun_before, xrun_count, last_error, stream_id, avail_before);

    ret = write_vector(fd, 1536, 16);
    int first_recovery_ret = ret;
    int avail_after_first = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
    int prepare_ret = snd_control_int(CTRL_PCM_DEV_PRPARE, 0);
    usleep(10000);
    if (prepare_ret == 0)
        ret = write_vector(fd, 6144, 16);
    else
        ret = -1;
    int avail_after_second = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
    usleep(200000);
    printf("SNDTEST_XRUN_RECOVERY first=%d avail1=%d prepare=%d second=%d avail2=%d\n",
           first_recovery_ret, avail_after_first, prepare_ret, ret, avail_after_second);
    close(fd);
    if (xrun_count <= xrun_before || last_error != -32 || stream_id != 0 ||
        prepare_ret != 0 || ret != 6144)
        return 1;
    printf("SNDTEST_PASS xrun\n");
    return 0;
}

static int run_ownership(void)
{
    int failures = 0;
    int first = open_sound();
    if (first < 0)
        return 1;
    int initial_config = configure(16);
    int second = open("/dev/sound0", O_RDWR);
    int first_close = first >= 0 ? close(first) : -1;
    int shared_avail = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
    int shared_write = second >= 0 ? write_vector(second, 1536, 16) : -1;
    usleep(300000);
    if (second >= 0)
        close(second);
    printf("SNDTEST_OWN_REPEAT config=%d second=%d close1=%d avail=%d write=%d\n",
           initial_config, second, first_close, shared_avail, shared_write);
    if (initial_config != 0 || second < 0 || first_close != 0 ||
        shared_avail < 0 || shared_write != 1536)
        failures++;

    int parent = open_sound();
    if (parent < 0)
        return 1;
    int parent_config = configure(16);
    int child = fork();
    if (child == 0)
    {
        int contender = open("/dev/sound0", O_RDWR);
        int contender_avail = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
        int contender_write = contender >= 0 ? write_vector(contender, 1536, 16) : -1;
        printf("SNDTEST_OWN_CONTENDER open=%d avail=%d write=%d\n",
               contender, contender_avail, contender_write);
        fflush(stdout);
        _exit(contender < 0 && contender_avail < 0 && contender_write < 0 ? 0 : 1);
    }
    int contender_status = -1;
    int contender_wait = child > 0 ? waitpid(child, &contender_status, 0) : -1;
    int parent_avail = snd_control_int(CTRL_PCM_BUF_AVAIL, 0);
    int parent_write = write_vector(parent, 1536, 16);
    usleep(300000);
    close(parent);
    printf("SNDTEST_OWN_CONCURRENT config=%d child=%d wait=%d status=%d parent_avail=%d parent_write=%d\n",
           parent_config, child, contender_wait, contender_status, parent_avail, parent_write);
    if (parent_config != 0 || child <= 0 || contender_wait != child ||
        contender_status != 0 || parent_avail < 0 || parent_write != 1536)
        failures++;

    child = fork();
    if (child == 0)
    {
        int departing = open_sound();
        int departing_config = departing >= 0 ? configure(16) : -1;
        int departing_write = departing_config == 0 ? write_vector(departing, 1536, 16) : -1;
        usleep(300000);
        printf("SNDTEST_OWN_DEPART open=%d config=%d write=%d\n",
               departing, departing_config, departing_write);
        fflush(stdout);
        _exit(departing >= 0 && departing_config == 0 && departing_write == 1536 ? 0 : 1);
    }
    int departing_status = -1;
    int departing_wait = child > 0 ? waitpid(child, &departing_status, 0) : -1;

    int reopened = open_sound();
    int invalid_config = reopened >= 0 ? configure(12) : -1;
    int recovery_config = reopened >= 0 ? configure(16) : -1;
    uint8_t empty = 0;
    int invalid_write = recovery_config == 0 ? (int)write(reopened, &empty, 0) : -2;
    int recovery_write = recovery_config == 0 ? write_vector(reopened, 1536, 16) : -1;
    usleep(300000);
    if (reopened >= 0)
        close(reopened);
    printf("SNDTEST_OWN_EXIT child=%d wait=%d status=%d reopened=%d invalid=%d config=%d write0=%d write=%d\n",
           child, departing_wait, departing_status, reopened, invalid_config,
           recovery_config, invalid_write, recovery_write);
    if (child <= 0 || departing_wait != child || departing_status != 0 ||
        reopened < 0 || invalid_config >= 0 || recovery_config != 0 ||
        invalid_write >= 0 || recovery_write != 1536)
        failures++;

    if (failures != 0)
    {
        printf("SNDTEST_OWNERSHIP_FAIL failures=%d\n", failures);
        return 1;
    }
    printf("SNDTEST_PASS ownership\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "invalid") == 0)
        return run_invalid();
    if (argc == 2 && strcmp(argv[1], "xrun") == 0)
        return run_xrun();
    if (argc == 2 && strcmp(argv[1], "ownership") == 0)
        return run_ownership();
    if (argc == 5 && strcmp(argv[1], "case") == 0)
        return run_case(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
    printf("usage: sndtest case BIT_DEPTH SIZE VOLUME | invalid | xrun | ownership\n");
    return 64;
}

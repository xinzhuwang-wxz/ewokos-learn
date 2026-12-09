#include <arch/virt/virtio.h>

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#define EIO 5

#define MIN(x, y) ((x) < (y) ? (x) : (y))

#define VIRTFS_RLERROR 7
#define VIRTFS_TREADDIR 40
#define VIRTFS_TFSYNC 50
#define VIRTFS_TVERSION 100
#define VIRTFS_TAUTH 102
#define VIRTFS_TATTACH 104
#define VIRTFS_TERROR 106
#define VIRTFS_TFLUSH 108
#define VIRTFS_TWALK 110
#define VIRTFS_TOPEN 112
#define VIRTFS_TCREATE 114
#define VIRTFS_TREAD 116
#define VIRTFS_TWRITE 118
#define VIRTFS_TCLUNK 120
#define VIRTFS_TREMOVE 122
#define VIRTFS_TSTAT 124
#define VIRTFS_TWSTAT 126

#define VIRTFS_TRANSPORT_RESPONSE_MAX 3836

#ifndef VIRTFS_MIN_MSIZE
#define VIRTFS_MIN_MSIZE 4096
#endif


#define HAL_DEBUG 0
#if HAL_DEBUG
#define DBG(fmt, ...) slog(fmt, ##__VA_ARGS__)
#else
#define DBG(fmt, ...) \
    do                   \
    {                    \
    } while (0)
#endif


typedef struct
{
    virtio_dev_t virtio;
    uint32_t msize;
} *virtfs_t;

typedef struct virtfs_stat
{
    int16_t size;
    int16_t type;
    int32_t dev;
    uint8_t pad[13];
    int32_t mode;
    int32_t atime;
    int32_t mtime;
    int64_t length;
} __attribute__((packed)) virtfs_stat_t;

struct virtfs_header
{
    uint32_t size;
    uint8_t type;
    uint16_t tag;
} __attribute__((packed));

static uint32_t virtfs_get_u32(const void *data)
{
    uint32_t value;
    memcpy(&value, data, sizeof(value));
    return value;
}

static void virtfs_put_u16(void *data, uint16_t value)
{
    memcpy(data, &value, sizeof(value));
}

static void virtfs_put_u32(void *data, uint32_t value)
{
    memcpy(data, &value, sizeof(value));
}

static void virtfs_put_u64(void *data, uint64_t value)
{
    memcpy(data, &value, sizeof(value));
}

static int virtfs_parse_response(int req, const void *data, int size)
{
    if(data == NULL || size < (int)sizeof(struct virtfs_header))
        return -EIO;

    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t response_size = virtfs_get_u32(bytes);
    uint8_t type = bytes[4];
    if(response_size < sizeof(struct virtfs_header) || response_size > (uint32_t)size)
        return -EIO;

    if(type == VIRTFS_RLERROR)
    {
        if(response_size < sizeof(struct virtfs_header) + sizeof(uint32_t))
            return -EIO;
        uint32_t error = virtfs_get_u32(bytes + sizeof(struct virtfs_header));
        if(error == 0 || error > 4095)
            return -EIO;
        return -(int)error;
    }
    if(type != (uint8_t)(req + 1))
        return -EIO;
    return 0;
}

static int virtfs_response_has_size(const void *data, uint32_t size)
{
    return virtfs_get_u32(data) == size ? 0 : -EIO;
}

static uint32_t virtfs_vfill(void *buf, const char *fmt, va_list ap)
{
    int i;
    uint32_t copied = 0;

    for (i = 0; fmt[i]; i++)
    {
        switch (fmt[i])
        {
        case 'b':
        {
            uint8_t val = va_arg(ap, int);
            *((uint8_t *)(buf + copied)) = val;
            copied += sizeof(val);
            break;
        }
        case 'w':
        {
            uint16_t val = va_arg(ap, int);
            virtfs_put_u16((uint8_t *)buf + copied, val);
            copied += sizeof(val);
            break;
        }
        case 'd':
        {
            uint32_t val = va_arg(ap, uint32_t);
            virtfs_put_u32((uint8_t *)buf + copied, val);
            copied += sizeof(val);
            break;
        }
        case 'q':
        {
            uint64_t val = va_arg(ap, uint64_t);
            virtfs_put_u64((uint8_t *)buf + copied, val);
            copied += sizeof(val);
            break;
        }
        case 's':
        {
            const char *str = va_arg(ap, const char *);
            virtfs_put_u16((uint8_t *)buf + copied, (uint16_t)strlen(str));
            memcpy((uint8_t *)buf + copied + sizeof(uint16_t), str, strlen(str));
            copied += sizeof(uint16_t) + strlen(str);
            break;
        }
        default:
            break;
        }
    }
    return copied;
}

uint32_t virtfs_fill(void *buf, const char *fmt, ...)
{
    uint32_t ret;
    va_list ap;

    va_start(ap, fmt);
    ret = virtfs_vfill(buf, fmt, ap);
    va_end(ap);

    return ret;
}

virtfs_t virtfs_init(void)
{
    virtio_dev_t virtio = virtio_get(VIRTIO_ID_9P);
    if (virtio == NULL)
    {
        //HAL_DBG("virtio_get VIRTIO_ID_9P failed!\n");
        return NULL;
    }
    virtio_init(virtio, 0);
    virtfs_t fs = (virtfs_t)malloc(sizeof(*fs));
    if (fs == NULL)
    {
        return NULL;
    }
    fs->virtio = virtio;
    fs->msize = VIRTFS_MIN_MSIZE;

    return fs;
}

int virtfs_set_version(virtfs_t fs, const char *version, uint32_t msize)
{
    if (msize < VIRTFS_MIN_MSIZE)
    {
        msize = VIRTFS_MIN_MSIZE;
    }

    uint32_t len = strlen(version) + 14;
    uint8_t buf[len];

    struct virtfs_header *hdr = (struct virtfs_header *)buf;
    hdr->type = VIRTFS_TVERSION;
    hdr->tag = 1;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(buf + sizeof(struct virtfs_header), "ds", msize, version);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, buf, len, resp, sizeof(resp));
    if(virtfs_parse_response(VIRTFS_TVERSION, resp, ret) != 0)
        return -EIO;
    if(ret < (int)sizeof(struct virtfs_header) + (int)sizeof(uint32_t) + (int)sizeof(uint16_t))
        return -EIO;

    uint32_t negotiated = virtfs_get_u32(resp + sizeof(struct virtfs_header));
    if(negotiated < VIRTFS_MIN_MSIZE || negotiated > msize)
        return -EIO;
    fs->msize = negotiated;
    return 0;
}

int virtfs_attach(virtfs_t fs, uint16_t tag, uint32_t fid, uint32_t afid, const char *uname, const char *aname)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TATTACH;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "ddssd", fid, afid, uname, aname, 0);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, &resp, sizeof(resp));
    return virtfs_parse_response(VIRTFS_TATTACH, resp, ret);
}

int virtfs_walk(virtfs_t fs, uint16_t tag, uint32_t fid, uint32_t newfid, const char *wname)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TWALK;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "ddws", fid, newfid, 1, wname);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, &resp, sizeof(resp));
    return virtfs_parse_response(VIRTFS_TWALK, resp, ret);
}

int virtfs_open(virtfs_t fs, uint16_t tag, uint32_t fid, uint32_t mode)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TOPEN;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "dd", fid, mode);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, &resp, sizeof(resp));
    return virtfs_parse_response(VIRTFS_TOPEN, resp, ret);
}

int virtfs_read(virtfs_t fs, uint16_t tag, uint32_t fid, void *buf, uint64_t offset, uint32_t size)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    uint32_t total = 0;
    uint32_t readlen = 0;
    uint32_t response_size = 1036;
    uint32_t max_chunk = 1024;
    int result = -EIO;
    if(size > INT32_MAX || (size > 0 && buf == NULL))
        return -EIO;

    if(size >= 4096)
    {
        if(fs == NULL || fs->msize < VIRTFS_MIN_MSIZE)
            return -EIO;
        response_size = MIN(fs->msize, VIRTFS_TRANSPORT_RESPONSE_MAX);
        max_chunk = response_size - sizeof(struct virtfs_header) - sizeof(uint32_t);
    }
    uint8_t *resp = (uint8_t *)malloc(response_size);
    if(resp == NULL)
        return -EIO;

    while(size > 0)
    {
        uint32_t chunk = MIN(size, max_chunk);
        hdr->type = VIRTFS_TREAD;
        hdr->tag = tag;
        hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "dqd", fid, offset, chunk);

        int ret = virtio_send_request(fs->virtio, req, hdr->size, resp, response_size);
        if(virtfs_parse_response(VIRTFS_TREAD, resp, ret) < 0)
            goto out;
        if(ret < (int)sizeof(struct virtfs_header) + (int)sizeof(uint32_t))
            goto out;
        readlen = virtfs_get_u32(resp + sizeof(struct virtfs_header));
        if(readlen > chunk || readlen > size ||
                readlen > (uint32_t)ret - sizeof(struct virtfs_header) - sizeof(uint32_t) ||
                virtfs_response_has_size(resp, sizeof(struct virtfs_header) + sizeof(uint32_t) + readlen) != 0)
            goto out;

        memcpy((uint8_t *)buf + total, resp + sizeof(struct virtfs_header) + sizeof(uint32_t), readlen);
        size -= readlen;
        offset += readlen;
        total += readlen;
        if(readlen == 0)
            break;
    }
    result = (int)total;
out:
    free(resp);
    return result;
}

int virtfs_close(virtfs_t fs, uint16_t tag, uint32_t fid)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TCLUNK;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "d", fid);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, &resp, sizeof(resp));
    return virtfs_parse_response(VIRTFS_TCLUNK, resp, ret);
}

int virtfs_stat(virtfs_t fs, uint16_t tag, uint32_t fid, virtfs_stat_t *stat)
{
    if(stat == NULL)
        return -EIO;

    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TSTAT;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "d", fid);

    uint8_t resp[256];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, resp, sizeof(resp));
    if(virtfs_parse_response(VIRTFS_TSTAT, resp, ret) == 0 &&
            ret >= (int)(sizeof(struct virtfs_header) + sizeof(uint16_t) + sizeof(virtfs_stat_t)) &&
            virtfs_get_u32(resp) >= sizeof(struct virtfs_header) + sizeof(uint16_t) + sizeof(virtfs_stat_t)){
        memcpy(stat, resp + sizeof(struct virtfs_header) + sizeof(uint16_t), sizeof(virtfs_stat_t));
        return 0;
    }
    return -EIO;
}

int virtfs_readdir(virtfs_t fs, uint16_t tag, uint32_t fid, void *buf, uint64_t offset, uint32_t max)
{
    uint8_t req[256];
    uint8_t resp[1036];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    uint32_t chunk = MIN(max, 1024);
    if(chunk == 0)
        return 0;
    if(buf == NULL)
        return -EIO;

    hdr->type = VIRTFS_TREADDIR;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "dqd", fid, offset, chunk);

    int ret = virtio_send_request(fs->virtio, req, hdr->size, resp, sizeof(resp));
    if(virtfs_parse_response(VIRTFS_TREADDIR, resp, ret) < 0)
        return -EIO;
    if(ret < (int)sizeof(struct virtfs_header) + (int)sizeof(uint32_t))
        return -EIO;

    uint32_t len = virtfs_get_u32(resp + sizeof(struct virtfs_header));
    if(len > chunk || len > (uint32_t)ret - sizeof(struct virtfs_header) - sizeof(uint32_t) ||
            virtfs_response_has_size(resp, sizeof(struct virtfs_header) + sizeof(uint32_t) + len) != 0)
        return -EIO;
    memcpy(buf, resp + sizeof(struct virtfs_header) + sizeof(uint32_t), len);
    return (int)len;
}

int virtfs_sync(virtfs_t fs, uint16_t tag, uint32_t fid)
{
    uint8_t req[256];
    struct virtfs_header *hdr = (struct virtfs_header *)req;
    hdr->type = VIRTFS_TFSYNC;
    hdr->tag = tag;
    hdr->size = sizeof(struct virtfs_header) + virtfs_fill(req + sizeof(struct virtfs_header), "dd", fid, 1);

    uint8_t resp[32];
    int ret = virtio_send_request(fs->virtio, req, hdr->size, &resp, sizeof(resp));
    return virtfs_parse_response(VIRTFS_TFSYNC, resp, ret);
}

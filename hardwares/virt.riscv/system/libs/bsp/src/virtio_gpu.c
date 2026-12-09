#include <bsp/bsp_fb.h>
#include <bsp/virtio_gpu.h>
#include <bsp/virtio_mmio.h>
#include <ewoksys/dma.h>
#include <string.h>

#define GPU_DEVICE_ID 16u
#define CMD_GET_DISPLAY_INFO 0x0100u
#define CMD_RESOURCE_CREATE_2D 0x0101u
#define CMD_SET_SCANOUT 0x0103u
#define CMD_RESOURCE_FLUSH 0x0104u
#define CMD_TRANSFER_TO_HOST_2D 0x0105u
#define CMD_ATTACH_BACKING 0x0106u
#define RESP_OK_NODATA 0x1100u
#define RESP_OK_DISPLAY_INFO 0x1101u
#define FORMAT_B8G8R8A8 2u
#define RESOURCE_ID 1u

typedef struct { uint32_t type, flags; uint64_t fence; uint32_t context, padding; } gpu_hdr_t;
typedef struct { uint32_t x, y, w, h; } gpu_rect_t;
typedef struct { gpu_hdr_t hdr; } gpu_cmd_t;
typedef struct { gpu_hdr_t hdr; uint32_t id, format, width, height; } gpu_create_t;
typedef struct { gpu_hdr_t hdr; gpu_rect_t rect; uint32_t scanout, resource; } gpu_scanout_t;
typedef struct { gpu_hdr_t hdr; gpu_rect_t rect; uint32_t resource, padding; } gpu_flush_t;
typedef struct { gpu_hdr_t hdr; gpu_rect_t rect; uint64_t offset; uint32_t resource, padding; } gpu_transfer_t;
typedef struct { gpu_hdr_t hdr; uint32_t resource, entries; } gpu_attach_t;
typedef struct { uint64_t addr; uint32_t length, padding; } gpu_backing_t;
typedef struct { gpu_rect_t rect; uint32_t enabled, flags; } gpu_display_t;
typedef struct { gpu_hdr_t hdr; gpu_display_t displays[16]; } gpu_display_info_t;

static disp_info_t fbinfo;
static virtio_queue_t controlq;
static ewokos_addr_t command;
static ewokos_addr_t response;
static ewokos_addr_t framebuffer;
static uint32_t framebuffer_bytes;

static int32_t gpu_submit(const void* cmd, uint32_t cmd_len, void* out, uint32_t out_len,
        uint32_t expected) {
    if(command == 0 || response == 0 || cmd_len > 4096 || out_len > 4096)
        return -1;
    memset((void*)(uintptr_t)response, 0, 4096);
    memcpy((void*)(uintptr_t)command, cmd, cmd_len);
    if(virtio_queue_chain(&controlq, dma_phy_addr(command), cmd_len,
            dma_phy_addr(response), out_len, 3000) != 0)
        return -1;
    if(((gpu_hdr_t*)(uintptr_t)response)->type != expected)
        return -1;
    if(out != NULL && out_len > 0)
        memcpy(out, (void*)(uintptr_t)response, out_len);
    return 0;
}

disp_info_t* bsp_get_fbinfo(void) {
    return &fbinfo;
}

int32_t bsp_fb_init(uint32_t w, uint32_t h, uint32_t dep) {
    ewokos_addr_t base = 0;
    gpu_cmd_t get_info;
    gpu_display_info_t info;
    gpu_create_t create;
    struct { gpu_attach_t attach; gpu_backing_t backing; } attach;
    gpu_scanout_t scanout;
    (void)w; (void)h;
    if(dep != 32)
        return -1;
    for(uint32_t offset = 0x1000; offset <= 0x8000; offset += 0x1000) {
        base = virtio_mmio_probe(offset, GPU_DEVICE_ID);
        if(base != 0)
            break;
    }
    if(base == 0 || virtio_mmio_start(base) != 0 || virtio_queue_init(base, 0, 8, &controlq) != 0)
        return -1;
    command = dma_alloc(4096);
    response = dma_alloc(4096);
    if(command == 0 || response == 0)
        return -1;
    memset(&get_info, 0, sizeof(get_info));
    get_info.hdr.type = CMD_GET_DISPLAY_INFO;
    memset(&info, 0, sizeof(info));
    if(gpu_submit(&get_info, sizeof(get_info), &info, sizeof(info), RESP_OK_DISPLAY_INFO) != 0 ||
            info.displays[0].enabled == 0 || info.displays[0].rect.w == 0 || info.displays[0].rect.h == 0)
        return -1;
    memset(&fbinfo, 0, sizeof(fbinfo));
    fbinfo.width = info.displays[0].rect.w;
    fbinfo.height = info.displays[0].rect.h;
    fbinfo.vwidth = fbinfo.width;
    fbinfo.vheight = fbinfo.height;
    fbinfo.depth = 32;
    fbinfo.pitch = fbinfo.width * 4;
    fbinfo.dma_id = -1;
    framebuffer_bytes = fbinfo.pitch * fbinfo.height;
    framebuffer = dma_alloc(framebuffer_bytes);
    if(framebuffer == 0)
        return -1;
    memset((void*)(uintptr_t)framebuffer, 0, framebuffer_bytes);
    fbinfo.pointer = framebuffer;
    fbinfo.size = framebuffer_bytes;
    fbinfo.size_max = framebuffer_bytes;
    fbinfo.phy_base = dma_phy_addr(framebuffer);
    fbinfo.bus_base = fbinfo.phy_base;

    memset(&create, 0, sizeof(create));
    create.hdr.type = CMD_RESOURCE_CREATE_2D;
    create.id = RESOURCE_ID;
    create.format = FORMAT_B8G8R8A8;
    create.width = fbinfo.width;
    create.height = fbinfo.height;
    if(gpu_submit(&create, sizeof(create), &create, sizeof(gpu_hdr_t), RESP_OK_NODATA) != 0)
        return -1;
    memset(&attach, 0, sizeof(attach));
    attach.attach.hdr.type = CMD_ATTACH_BACKING;
    attach.attach.resource = RESOURCE_ID;
    attach.attach.entries = 1;
    attach.backing.addr = fbinfo.phy_base;
    attach.backing.length = framebuffer_bytes;
    if(gpu_submit(&attach, sizeof(attach), &attach, sizeof(gpu_hdr_t), RESP_OK_NODATA) != 0)
        return -1;
    memset(&scanout, 0, sizeof(scanout));
    scanout.hdr.type = CMD_SET_SCANOUT;
    scanout.rect.w = fbinfo.width;
    scanout.rect.h = fbinfo.height;
    scanout.resource = RESOURCE_ID;
    if(gpu_submit(&scanout, sizeof(scanout), &scanout, sizeof(gpu_hdr_t), RESP_OK_NODATA) != 0)
        return -1;
    return virtio_gpu_flush();
}

int32_t virtio_gpu_flush(void) {
    gpu_transfer_t transfer;
    gpu_flush_t flush;
    if(framebuffer == 0)
        return -1;
    memset(&transfer, 0, sizeof(transfer));
    transfer.hdr.type = CMD_TRANSFER_TO_HOST_2D;
    transfer.rect.w = fbinfo.width;
    transfer.rect.h = fbinfo.height;
    transfer.resource = RESOURCE_ID;
    if(gpu_submit(&transfer, sizeof(transfer), &transfer, sizeof(gpu_hdr_t), RESP_OK_NODATA) != 0)
        return -1;
    memset(&flush, 0, sizeof(flush));
    flush.hdr.type = CMD_RESOURCE_FLUSH;
    flush.rect.w = fbinfo.width;
    flush.rect.h = fbinfo.height;
    flush.resource = RESOURCE_ID;
    return gpu_submit(&flush, sizeof(flush), &flush, sizeof(gpu_hdr_t), RESP_OK_NODATA);
}

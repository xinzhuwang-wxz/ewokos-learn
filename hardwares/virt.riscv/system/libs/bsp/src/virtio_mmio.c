#include <bsp/virtio_mmio.h>
#include <ewoksys/dma.h>
#include <ewoksys/mmio.h>
#include <string.h>
#include <unistd.h>

#define MAGIC 0x74726976u
#define STATUS_ACK 1u
#define STATUS_DRIVER 2u
#define STATUS_DRIVER_OK 4u
#define STATUS_FEATURES_OK 8u
#define DESC_NEXT 1u
#define DESC_WRITE 2u
#define REG_HOST_FEATURES 0x10
#define REG_HOST_FEATURES_SEL 0x14
#define REG_DRIVER_FEATURES 0x20
#define REG_DRIVER_FEATURES_SEL 0x24
#define REG_GUEST_PAGE_SIZE 0x28
#define REG_QUEUE_SEL 0x30
#define REG_QUEUE_NUM_MAX 0x34
#define REG_QUEUE_NUM 0x38
#define REG_QUEUE_ALIGN 0x3c
#define REG_QUEUE_PFN 0x40
#define REG_QUEUE_READY 0x44
#define REG_QUEUE_NOTIFY 0x50
#define REG_STATUS 0x70
#define REG_QUEUE_DESC 0x80
#define REG_QUEUE_AVAIL 0x90
#define REG_QUEUE_USED 0xa0

typedef struct {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} virtio_desc_t;

static uint32_t read32(ewokos_addr_t base, uint32_t reg) {
    return get32(base + reg);
}

static void write32(ewokos_addr_t base, uint32_t reg, uint32_t value) {
    put32(base + reg, value);
}

static void write64(ewokos_addr_t base, uint32_t reg, ewokos_addr_t value) {
    write32(base, reg, (uint32_t)value);
    write32(base, reg + 4, (uint32_t)(value >> 32));
}

ewokos_addr_t virtio_mmio_probe(uint32_t offset, uint32_t device_id) {
    ewokos_addr_t base = mmio_map_offset(offset, 4096);
    if(base == 0)
        return 0;
    uint32_t magic = read32(base, 0x00);
    uint32_t version = read32(base, 0x04);
    uint32_t id = read32(base, 0x08);
    if(magic != MAGIC || (version != 1 && version != 2) || id != device_id)
        return 0;
    return base;
}

int32_t virtio_mmio_start(ewokos_addr_t base) {
    if(base == 0)
        return -1;
    uint32_t version = read32(base, 0x04);
    write32(base, REG_STATUS, 0);
    for(uint32_t i = 0; i < 1000 && read32(base, REG_STATUS) != 0; i++)
        usleep(1000);
    if(read32(base, REG_STATUS) != 0)
        return -1;
    write32(base, REG_STATUS, STATUS_ACK);
    write32(base, REG_STATUS, STATUS_ACK | STATUS_DRIVER);
    if(version == 1) {
        write32(base, REG_GUEST_PAGE_SIZE, 4096);
        write32(base, REG_HOST_FEATURES_SEL, 0);
        write32(base, REG_DRIVER_FEATURES, 0);
        write32(base, REG_STATUS, STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK);
        return 0;
    }
    if(version != 2)
        return -1;
    write32(base, REG_HOST_FEATURES_SEL, 1);
    if((read32(base, REG_HOST_FEATURES) & 1u) == 0)
        return -1;
    write32(base, REG_DRIVER_FEATURES_SEL, 1);
    write32(base, REG_DRIVER_FEATURES, 1);
    write32(base, REG_DRIVER_FEATURES_SEL, 0);
    write32(base, REG_DRIVER_FEATURES, 0);
    write32(base, REG_STATUS, STATUS_ACK | STATUS_DRIVER | STATUS_FEATURES_OK);
    if((read32(base, REG_STATUS) & STATUS_FEATURES_OK) == 0)
        return -1;
    write32(base, REG_STATUS, STATUS_ACK | STATUS_DRIVER | STATUS_FEATURES_OK | STATUS_DRIVER_OK);
    return 0;
}

int32_t virtio_queue_init(ewokos_addr_t base, uint16_t index, uint16_t num, virtio_queue_t* queue) {
    size_t avail_bytes, used_bytes, total;
    ewokos_addr_t avail_addr, used_addr;
    uint32_t version;
    if(base == 0 || queue == NULL || num == 0)
        return -1;
    version = read32(base, 0x04);
    write32(base, REG_QUEUE_SEL, index);
    if(read32(base, REG_QUEUE_NUM_MAX) < num)
        return -1;
    memset(queue, 0, sizeof(*queue));
    avail_bytes = 6 + (size_t)num * 2;
    used_bytes = 6 + (size_t)num * 8;
    avail_addr = (ewokos_addr_t)num * 16;
    used_addr = avail_addr + ((avail_bytes + 3) & ~3u);
    if(version == 1)
        used_addr = (used_addr + 4095) & ~(ewokos_addr_t)4095;
    total = used_addr + used_bytes;
    queue->mem = dma_alloc(total);
    if(queue->mem == 0)
        return -1;
    memset((void*)(uintptr_t)queue->mem, 0, total);
    queue->desc = (void*)(uintptr_t)queue->mem;
    avail_addr += queue->mem;
    used_addr += queue->mem;
    queue->avail = (void*)(uintptr_t)avail_addr;
    queue->used = (void*)(uintptr_t)used_addr;
    queue->base = (volatile void*)(uintptr_t)base;
    queue->index = index;
    queue->num = num;
    queue->version = version;
    write32(base, REG_QUEUE_NUM, num);
    if(version == 1) {
        write32(base, REG_QUEUE_ALIGN, 4096);
        __sync_synchronize();
        write32(base, REG_QUEUE_PFN, (uint32_t)(dma_phy_addr(queue->mem) >> 12));
    }
    else {
        write64(base, REG_QUEUE_DESC, dma_phy_addr(queue->mem));
        write64(base, REG_QUEUE_AVAIL, dma_phy_addr(avail_addr));
        write64(base, REG_QUEUE_USED, dma_phy_addr(used_addr));
        __sync_synchronize();
        write32(base, REG_QUEUE_READY, 1);
    }
    return 0;
}

int32_t virtio_queue_post(virtio_queue_t* queue, uint16_t desc, ewokos_addr_t addr,
        uint32_t len, int write) {
    virtio_desc_t* d;
    uint16_t slot;
    if(queue == NULL || desc >= queue->num || addr == 0 || len == 0)
        return -1;
    d = &((virtio_desc_t*)queue->desc)[desc];
    d->addr = addr;
    d->len = len;
    d->flags = write ? DESC_WRITE : 0;
    d->next = 0;
    slot = queue->avail->idx % queue->num;
    queue->avail->ring[slot] = desc;
    __sync_synchronize();
    queue->avail->idx++;
    __sync_synchronize();
    write32((ewokos_addr_t)queue->base, REG_QUEUE_NOTIFY, queue->index);
    return 0;
}

int32_t virtio_queue_chain(virtio_queue_t* queue, ewokos_addr_t out, uint32_t out_len,
        ewokos_addr_t in, uint32_t in_len, uint32_t timeout_ms) {
    virtio_desc_t* desc;
    uint16_t slot, old_used;
    if(queue == NULL || queue->num < 2 || out == 0 || in == 0 || out_len == 0 || in_len == 0)
        return -1;
    desc = queue->desc;
    desc[0].addr = out; desc[0].len = out_len; desc[0].flags = DESC_NEXT; desc[0].next = 1;
    desc[1].addr = in; desc[1].len = in_len; desc[1].flags = DESC_WRITE; desc[1].next = 0;
    old_used = queue->used->idx;
    slot = queue->avail->idx % queue->num;
    queue->avail->ring[slot] = 0;
    __sync_synchronize();
    queue->avail->idx++;
    __sync_synchronize();
    write32((ewokos_addr_t)queue->base, REG_QUEUE_NOTIFY, queue->index);
    for(uint32_t waited = 0; waited < timeout_ms; waited++) {
        __sync_synchronize();
        if(queue->used->idx != old_used) {
            queue->last_used = queue->used->idx;
            return 0;
        }
        usleep(1000);
    }
    return -1;
}

int32_t virtio_queue_used(virtio_queue_t* queue, uint16_t* desc, uint32_t* len) {
    virtio_used_elem_t* elem;
    if(queue == NULL || desc == NULL || queue->last_used == queue->used->idx)
        return 0;
    elem = &queue->used->ring[queue->last_used % queue->num];
    *desc = (uint16_t)elem->id;
    if(len != NULL)
        *len = elem->len;
    queue->last_used++;
    return 1;
}

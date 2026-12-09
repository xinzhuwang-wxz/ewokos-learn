#ifndef BSP_VIRTIO_MMIO_H
#define BSP_VIRTIO_MMIO_H

#include <stdint.h>
#include <stddef.h>
#include <ewoksys/ewokdef.h>

typedef struct {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
} virtio_avail_t;

typedef struct {
    uint32_t id;
    uint32_t len;
} virtio_used_elem_t;

typedef struct {
    uint16_t flags;
    uint16_t idx;
    virtio_used_elem_t ring[];
} virtio_used_t;

typedef struct {
    volatile void* base;
    uint16_t index;
    uint16_t num;
    uint16_t last_used;
    uint32_t version;
    void* desc;
    virtio_avail_t* avail;
    virtio_used_t* used;
    ewokos_addr_t mem;
} virtio_queue_t;

ewokos_addr_t virtio_mmio_probe(uint32_t offset, uint32_t device_id);
int32_t virtio_mmio_start(ewokos_addr_t base);
int32_t virtio_queue_init(ewokos_addr_t base, uint16_t index, uint16_t num, virtio_queue_t* queue);
int32_t virtio_queue_post(virtio_queue_t* queue, uint16_t desc, ewokos_addr_t addr,
        uint32_t len, int write);
int32_t virtio_queue_chain(virtio_queue_t* queue, ewokos_addr_t out, uint32_t out_len,
        ewokos_addr_t in, uint32_t in_len, uint32_t timeout_ms);
int32_t virtio_queue_used(virtio_queue_t* queue, uint16_t* desc, uint32_t* len);

#endif

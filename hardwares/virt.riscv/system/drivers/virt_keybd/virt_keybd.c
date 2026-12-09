#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <ewoksys/dma.h>
#include <ewoksys/keydef.h>
#include <ewoksys/mmio.h>
#include <ewoksys/vdevice.h>
#include <ewoksys/vfs.h>
#include <bsp/virtio_mmio.h>

#define INPUT_DEVICE_ID 18u
#define EVENT_QUEUE_SIZE 8
#define RAW_QUEUE_SIZE 32
#define RAW_READER_MAX 8
#define MAX_KEYS 6

typedef struct { uint16_t type, code; uint32_t value; } input_event_t;
typedef struct { uint8_t count; uint8_t keys[MAX_KEYS]; } raw_snapshot_t;
typedef struct {
    int fd;
    int from_pid;
    raw_snapshot_t queue[RAW_QUEUE_SIZE];
    uint8_t head;
    uint8_t count;
} raw_reader_t;

static virtio_queue_t eventq;
static input_event_t* events;
static uint8_t held[MAX_KEYS];
static uint8_t held_count;
static raw_reader_t readers[RAW_READER_MAX];
static bool wakeup;

static uint8_t translate(uint16_t code) {
    static const char digits[] = "1234567890";
    static const char top[] = "qwertyuiop";
    static const char home[] = "asdfghjkl";
    static const char bottom[] = "zxcvbnm";
    if(code >= 2 && code <= 11) return digits[code - 2];
    if(code >= 16 && code <= 25) return top[code - 16];
    if(code >= 30 && code <= 38) return home[code - 30];
    if(code >= 44 && code <= 50) return bottom[code - 44];
    switch(code) {
    case 1: return KEY_ESC;
    case 12: return '-';
    case 13: return '=';
    case 14: return KEY_BACKSPACE;
    case 15: return KEY_TAB;
    case 26: return '[';
    case 27: return ']';
    case 28: return KEY_ENTER;
    case 29: case 97: return KEY_CTRL;
    case 39: return ';';
    case 40: return '\'';
    case 41: return '`';
    case 42: return KEY_LSHIFT;
    case 43: return '\\';
    case 51: return ',';
    case 52: return '.';
    case 53: return '/';
    case 54: return KEY_RSHIFT;
    case 57: return KEY_SPACE;
    case 102: return KEY_HOME;
    case 103: return KEY_UP;
    case 105: return KEY_LEFT;
    case 106: return KEY_RIGHT;
    case 107: return KEY_END;
    case 108: return KEY_DOWN;
    default: return 0;
    }
}

static raw_reader_t* reader_get(int fd, int from_pid, bool create) {
    raw_reader_t* free_slot = NULL;
    for(uint8_t i = 0; i < RAW_READER_MAX; i++) {
        if(readers[i].fd == fd && readers[i].from_pid == from_pid)
            return &readers[i];
        if(readers[i].fd < 0 && free_slot == NULL)
            free_slot = &readers[i];
    }
    if(create && free_slot != NULL) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->fd = fd;
        free_slot->from_pid = from_pid;
        return free_slot;
    }
    return NULL;
}

static void queue_snapshot(void) {
    for(uint8_t i = 0; i < RAW_READER_MAX; i++) {
        raw_reader_t* reader = &readers[i];
        if(reader->fd < 0)
            continue;
        if(reader->count == RAW_QUEUE_SIZE) {
            reader->head = (reader->head + 1) % RAW_QUEUE_SIZE;
            reader->count--;
        }
        uint8_t tail = (reader->head + reader->count) % RAW_QUEUE_SIZE;
        reader->queue[tail].count = held_count;
        memcpy(reader->queue[tail].keys, held, held_count);
        reader->count++;
    }
}

static void press(uint8_t key) {
    for(uint8_t i = 0; i < held_count; i++)
        if(held[i] == key)
            return;
    if(held_count < MAX_KEYS) {
        held[held_count++] = key;
        queue_snapshot();
    }
}

static void release(uint8_t key) {
    for(uint8_t i = 0; i < held_count; i++) {
        if(held[i] != key)
            continue;
        for(uint8_t j = i; j + 1 < held_count; j++)
            held[j] = held[j + 1];
        held_count--;
        break;
    }
    queue_snapshot();
}

static int32_t read_config_name(ewokos_addr_t base, char* name, size_t size) {
    uint8_t len;
    if(size == 0)
        return -1;
    put8(base + 0x100, 1);
    put8(base + 0x101, 0);
    len = get8(base + 0x102);
    if(len == 0 || len >= size)
        return -1;
    for(uint8_t i = 0; i < len; i++)
        name[i] = get8(base + 0x108 + i);
    name[len] = 0;
    return 0;
}

static int32_t keyboard_init(void) {
    ewokos_addr_t base = 0;
    char name[64];
    for(uint32_t offset = 0x1000; offset <= 0x8000; offset += 0x1000) {
        ewokos_addr_t candidate = virtio_mmio_probe(offset, INPUT_DEVICE_ID);
        if(candidate == 0 || virtio_mmio_start(candidate) != 0)
            continue;
        memset(name, 0, sizeof(name));
        int32_t name_rc = read_config_name(candidate, name, sizeof(name));
        if(name_rc == 0 && strstr(name, "Keyboard") != NULL) {
            base = candidate;
            break;
        }
    }
    if(base == 0 || virtio_queue_init(base, 0, EVENT_QUEUE_SIZE, &eventq) != 0)
        return -1;
    events = (input_event_t*)(uintptr_t)dma_alloc(EVENT_QUEUE_SIZE * sizeof(input_event_t));
    if(events == NULL)
        return -1;
    memset(events, 0, EVENT_QUEUE_SIZE * sizeof(input_event_t));
    for(uint16_t i = 0; i < EVENT_QUEUE_SIZE; i++) {
        if(virtio_queue_post(&eventq, i, dma_phy_addr((ewokos_addr_t)(uintptr_t)&events[i]),
                sizeof(input_event_t), 1) != 0)
            return -1;
    }
    return 0;
}

static void poll_events(void) {
    uint16_t desc;
    while(virtio_queue_used(&eventq, &desc, NULL) > 0) {
        input_event_t* event;
        if(desc >= EVENT_QUEUE_SIZE)
            continue;
        event = &events[desc];
        if(event->type == 1 && event->code < 256) {
            uint8_t key = translate(event->code);
            if(key != 0) {
                if(event->value == 0)
                    release(key);
                else
                    press(key);
                wakeup = true;
            }
        }
        virtio_queue_post(&eventq, desc, dma_phy_addr((ewokos_addr_t)(uintptr_t)event),
                sizeof(input_event_t), 1);
    }
}

static int keybd_open(vdevice_t* dev, int fd, int from_pid, fsinfo_t* info, int oflag, void* p) {
    (void)dev; (void)info; (void)oflag; (void)p;
    return reader_get(fd, from_pid, true) != NULL ? 0 : -1;
}

static int keybd_dup(vdevice_t* dev, int from_fd, int from_pid, int dup_fd, int dup_pid,
        ewokos_addr_t node, fsinfo_t* info, void* p) {
    (void)dev; (void)node; (void)info; (void)p;
    raw_reader_t* source = reader_get(from_fd, from_pid, false);
    raw_reader_t* target = reader_get(dup_fd, dup_pid, true);
    if(source == NULL || target == NULL)
        return -1;
    if(source != target) {
        target->head = source->head;
        target->count = source->count;
        memcpy(target->queue, source->queue, sizeof(target->queue));
    }
    return 0;
}

static int keybd_close(vdevice_t* dev, int fd, int from_pid, ewokos_addr_t node,
        fsinfo_t* info, void* p) {
    (void)dev; (void)node; (void)info; (void)p;
    raw_reader_t* reader = reader_get(fd, from_pid, false);
    if(reader != NULL) {
        reader->fd = -1;
        reader->from_pid = -1;
        reader->count = 0;
    }
    return 0;
}

static int keybd_read(vdevice_t* dev, int fd, int from_pid, fsinfo_t* info,
        void* buf, int size, off_t offset, void* p) {
    uint8_t* out = buf;
    (void)dev; (void)info; (void)offset; (void)p;
    raw_reader_t* reader = reader_get(fd, from_pid, true);
    if(reader == NULL || reader->count == 0)
        return VFS_ERR_RETRY;
    raw_snapshot_t* snapshot = &reader->queue[reader->head];
    int count = snapshot->count < size ? snapshot->count : size;
    memcpy(out, snapshot->keys, count);
    reader->head = (reader->head + 1) % RAW_QUEUE_SIZE;
    reader->count--;
    return count;
}

static int keybd_loop(vdevice_t* dev, void* p) {
    (void)p;
    poll_events();
    if(wakeup) {
        vfs_wakeup(dev->mnt_info.node, VFS_EVT_RD);
        wakeup = false;
    }
    usleep(2000);
    return 0;
}

int main(int argc, char** argv) {
    const char* mount = argc > 1 ? argv[1] : "/dev/keyb0";
    vdevice_t dev;
    if(keyboard_init() != 0)
        return -1;
    for(uint8_t i = 0; i < RAW_READER_MAX; i++) {
        readers[i].fd = -1;
        readers[i].from_pid = -1;
    }
    memset(&dev, 0, sizeof(dev));
    strcpy(dev.desc, "virtio keyboard");
    dev.open = keybd_open;
    dev.dup = keybd_dup;
    dev.close = keybd_close;
    dev.read = keybd_read;
    dev.loop_step = keybd_loop;
    device_run(&dev, mount, FS_TYPE_CHAR, 0444, false);
    return 0;
}

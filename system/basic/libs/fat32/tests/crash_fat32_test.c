#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define main usbfat32_program_main
#include "../../../../gui/drivers/usbfat32fsd/fat32fsd.c"
#undef main

#define DISK_SECTORS 69666u
#define PARTITION_LBA 2048u
#define FAT_SECTORS 520u
#define DATA_START 1072u

static uint8_t* disk;
static size_t disk_bytes = (size_t)DISK_SECTORS * SECTOR_SIZE;
static int fail_sector = -1;
static int fail_flush;
static unsigned write_calls;
static unsigned flush_calls;
static unsigned checks;
static const char* case_name;
static char slog_capture[65536];
static size_t slog_capture_len;

static proto_factor_t factors;
static uint8_t proto_storage[4096];
static int32_t memory_write_sector(int32_t sector, const void* buf);

static proto_factor_t* proto_init(proto_t* proto) {
    memset(proto, 0, sizeof(*proto));
    proto->data = proto_storage;
    proto->total_size = sizeof(proto_storage);
    return &factors;
}

static proto_factor_t* proto_clear(proto_t* proto) {
    (void)proto;
    return &factors;
}

static proto_factor_t* proto_add(proto_t* proto, const void* data, uint32_t size) {
    if(proto->size + size <= proto->total_size) {
        memcpy((uint8_t*)proto->data + proto->size, data, size);
        proto->size += size;
    }
    return &factors;
}

static proto_factor_t* proto_addi(proto_t* proto, int32_t value) {
    return proto_add(proto, &value, sizeof(value));
}

proto_factor_t* get_proto_factor(void) {
    memset(&factors, 0, sizeof(factors));
    factors.init = proto_init;
    factors.clear = proto_clear;
    factors.add = proto_add;
    factors.addi = proto_addi;
    return &factors;
}

int dev_cntl_by_pid(int pid, int cmd, proto_t* in, proto_t* out) {
    (void)pid;
    (void)in;
    (void)out;
    if(cmd == USBMSC_CMD_FLUSH) {
        flush_calls++;
        return fail_flush ? -1 : 0;
    }
    if(cmd == USBMSC_CMD_WRITE && in != NULL && in->size >= 2 * sizeof(int32_t)) {
        int32_t* values = (int32_t*)in->data;
        if(values[1] == 1) {
            int ret = memory_write_sector(values[0] - (int32_t)PARTITION_LBA,
                    (uint8_t*)in->data + 2 * sizeof(int32_t));
            if(strcmp(case_name, "hook-error") == 0)
                printf("OBSERVE_USB_WRITE absolute=%d relative=%d ret=%d size=%u\n",
                        values[0], values[0] - (int32_t)PARTITION_LBA, ret, in->size);
            return ret;
        }
    }
    return -1;
}

void device_stop(vdevice_t* dev) {
    (void)dev;
}

int device_run(vdevice_t* dev, const char* point, int type, int mode, bool multi) {
    (void)dev; (void)point; (void)type; (void)mode; (void)multi;
    return 0;
}

int vfs_new_nodes(fsinfo_t* infos, uint32_t num, ewokos_addr_t node) {
    (void)infos; (void)num; (void)node;
    return 0;
}

int vfs_new_node(fsinfo_t* info, ewokos_addr_t node, bool only, bool over) {
    (void)info; (void)node; (void)only; (void)over;
    return 0;
}

int vfs_del_node(ewokos_addr_t node) {
    (void)node;
    return 0;
}

int vfs_get_by_name(const char* name, fsinfo_t* info) {
    (void)name; (void)info;
    return -1;
}

int vfs_umount(ewokos_addr_t node) {
    (void)node;
    return 0;
}

static void capture_vlog(const char* format, va_list args) {
    if(slog_capture_len >= sizeof(slog_capture))
        return;
    int written = vsnprintf(slog_capture + slog_capture_len,
            sizeof(slog_capture) - slog_capture_len, format, args);
    if(written > 0) {
        size_t available = sizeof(slog_capture) - slog_capture_len;
        slog_capture_len += (size_t)written < available ? (size_t)written : available - 1;
    }
}

void slog(const char* format, ...) {
    va_list args;
    va_start(args, format);
    capture_vlog(format, args);
    va_end(args);
}

void klog(const char* format, ...) {
    va_list args;
    va_start(args, format);
    capture_vlog(format, args);
    va_end(args);
}

static void require(int condition, const char* message) {
    if(!condition) {
        printf("FAT32_108_HOST_FAIL case=%s check=%s\n", case_name, message);
        exit(1);
    }
    checks++;
    printf("PASS case=%s %s\n", case_name, message);
}

static void load_image(const char* path) {
    FILE* file = fopen(path, "rb");
    require(file != NULL, "open input image");
    disk = (uint8_t*)malloc(disk_bytes);
    require(disk != NULL, "allocate input image");
    require(fread(disk, 1, disk_bytes, file) == disk_bytes, "read complete input image");
    require(fgetc(file) == EOF, "input image has frozen size");
    fclose(file);
}

static void save_image(const char* path) {
    FILE* file;
    if(path == NULL)
        return;
    file = fopen(path, "wb");
    require(file != NULL, "create output image");
    require(fwrite(disk, 1, disk_bytes, file) == disk_bytes, "write complete output image");
    require(fclose(file) == 0, "close output image");
}

static int32_t read_sector(int32_t sector, void* buf) {
    int64_t absolute = (int64_t)PARTITION_LBA + sector;
    if(sector < 0 || absolute < 0 || absolute >= DISK_SECTORS)
        return -1;
    memcpy(buf, disk + (size_t)absolute * SECTOR_SIZE, SECTOR_SIZE);
    return 0;
}

static int32_t read_sectors(int32_t sector, void* buf, uint32_t count) {
    uint8_t* p = (uint8_t*)buf;
    for(uint32_t i = 0; i < count; i++) {
        if(read_sector(sector + (int32_t)i, p + i * SECTOR_SIZE) != 0)
            return -1;
    }
    return 0;
}

static int32_t memory_write_sector(int32_t sector, const void* buf) {
    int64_t absolute = (int64_t)PARTITION_LBA + sector;
    if(sector < 0 || absolute < 0 || absolute >= DISK_SECTORS)
        return -1;
    write_calls++;
    if(sector == fail_sector) {
        fail_sector = -2;
        return -1;
    }
    memcpy(disk + (size_t)absolute * SECTOR_SIZE, buf, SECTOR_SIZE);
    return 0;
}

static int32_t write_sector(int32_t sector, const void* buf) {
#ifdef FAT32_CRASH_TEST
    return fat_usb_write_sector(sector, buf);
#else
    return memory_write_sector(sector, buf);
#endif
}

static int32_t flush_disk(void) {
    flush_calls++;
    return fail_flush ? -1 : 0;
}

int32_t sd_flush(void) {
    return flush_disk();
}

static int init_fat(int expect_success) {
    int ret;
    memset(&_fat, 0, sizeof(_fat));
#ifdef FAT32_CRASH_TEST
    ret = fat32_init_ex2(&_fat, read_sector, read_sectors, write_sector, fat_flush_device);
#elif defined(FAT32_HOST_TEST_FLUSH)
    ret = fat32_init_ex2(&_fat, read_sector, read_sectors, write_sector, flush_disk);
#else
    ret = fat32_init_ex(&_fat, read_sector, read_sectors, write_sector);
#endif
    if(expect_success)
        require(ret == 0, "real FAT32 mount at frozen partition offset");
    else
        require(ret != 0, "corrupt BPB is rejected");
    if(ret == 0)
        fat32_root_node(&_fat, &_root_node);
    _usb_mode = true;
    _usb_dev_pid = 99;
    _partition_start = PARTITION_LBA;
    _dev = NULL;
#ifdef FAT32_CRASH_TEST
    _crash_phase = 0;
    _crash_target = 0;
#endif
    return ret;
}

static void check_anchor(void) {
    static const char prefix[] = "ticket-108-anchor\n";
    int32_t size = -1;
    uint8_t* data = (uint8_t*)fat32_readfile(&_fat, "ANCHOR.TXT", &size);
    require(data != NULL && size == (int32_t)sizeof(prefix) - 1 + 256,
            "anchor directory entry and size");
    require(memcmp(data, prefix, sizeof(prefix) - 1) == 0, "anchor prefix");
    for(unsigned i = 0; i < 256; i++) {
        if(data[sizeof(prefix) - 1 + i] != i) {
            free(data);
            require(0, "anchor data bytes");
        }
    }
    free(data);
}

static void check_mirrors(void) {
    const uint8_t* first = disk + ((size_t)PARTITION_LBA + _fat.fat_start_sector) * SECTOR_SIZE;
    const uint8_t* second = first + (size_t)_fat.bpb.fat_size32 * SECTOR_SIZE;
    require(_fat.bpb.num_fats == 2 && _fat.bpb.fat_size32 == FAT_SECTORS,
            "frozen two-FAT geometry");
    require(memcmp(first, second, FAT_SECTORS * SECTOR_SIZE) == 0,
            "both FAT copies match after recovery");
}

static int flush_through_driver(void) {
#ifdef FAT32_HOST_TEST_FLUSH
    vdevice_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.flush = fat32fs_flush;
    return dev.flush(&dev, 0, 0, NULL, &_fat);
#else
    return fat32fs_umount(NULL, 0, &_fat);
#endif
}

#ifdef FAT32_CRASH_TEST
static int flush_with_info(fsinfo_t* info) {
#ifdef FAT32_HOST_TEST_FLUSH
    vdevice_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.flush = fat32fs_flush;
    return dev.flush(&dev, 0, 0, info, &_fat);
#else
    return fat32fs_umount(NULL, 0, &_fat);
#endif
}
#endif

static void create_info(fat32_node_t* node, fsinfo_t* info, const char* name) {
    fat32_node_t root;
    fsinfo_t dir_info;
    fat32_root_node(&_fat, &root);
    memset(&dir_info, 0, sizeof(dir_info));
    dir_info.type = FS_TYPE_DIR;
    memset(info, 0, sizeof(*info));
    info->type = FS_TYPE_FILE;
    info->node = 17;
    strncpy(info->name, name, sizeof(info->name) - 1);
    require(fat32fs_create(NULL, 0, &dir_info, info, &_fat) == 0,
            "create target through real driver handler");
    *node = *(fat32_node_t*)(uintptr_t)info->data;
}

static int write_through_driver(fat32_node_t* node, fsinfo_t* info,
        const char* payload, int bytes) {
    (void)node;
    return fat32fs_write(NULL, 0, 0, info, payload, bytes, 0, &_fat);
}

static void fill_payload(char* payload, int bytes) {
    static const char prefix[] = "ticket-108-target\n";
    memcpy(payload, prefix, sizeof(prefix) - 1);
    for(int i = (int)sizeof(prefix) - 1; i < bytes; i++)
        payload[i] = (char)(i * 37 + 11);
}

static void legal_io_after_error(void) {
    fat32_node_t node;
    fsinfo_t info;
    char payload[700];
    char readback[700];
    int32_t size;
    void* whole;
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "RECOVER.TXT");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == (int)sizeof(payload),
            "legal driver write after clearing fault");
    require(flush_through_driver() == 0, "legal driver Flush after clearing fault");
    require(fat32_node_by_fname(&_fat, "MISSING.TXT", &node) != 0,
            "missing path remains an error after recovery");
    check_anchor();
    check_mirrors();
    fat32_quit(&_fat);
    init_fat(1);
    whole = fat32_readfile(&_fat, "RECOVER.TXT", &size);
    require(whole != NULL && size == (int32_t)sizeof(payload), "remounted recovery file size");
    memcpy(readback, whole, sizeof(readback));
    free(whole);
    require(memcmp(readback, payload, sizeof(payload)) == 0, "remounted recovery payload");
    check_anchor();
    check_mirrors();
}

static void run_normal(void) {
    fat32_node_t node;
    fsinfo_t info;
    char payload[700];
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "TARGET.TXT");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == (int)sizeof(payload),
            "normal real driver write");
    require(flush_through_driver() == 0, "normal real driver Flush");
    check_anchor();
    check_mirrors();
}

static void run_write_fault(int kind) {
    fat32_node_t node;
    fsinfo_t info;
    char payload[700];
    int ret;
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "TARGET.TXT");
    if(kind == 0)
        fail_sector = (int)(_fat.data_start_sector + 2);
    else if(kind == 1)
        fail_sector = (int)_fat.fat_start_sector;
    else if(kind == 2)
        fail_sector = (int)(_fat.fat_start_sector + _fat.bpb.fat_size32);
    else
        fail_sector = (int)fat32_cluster_to_sector(&_fat, _fat.bpb.root_cluster);
    ret = write_through_driver(&node, &info, payload, sizeof(payload));
    printf("OBSERVE case=%s write_ret=%d fail_sector=%d\n", case_name, ret, fail_sector);
    require(ret == -1, "write or metadata failure reaches the driver caller");
    fail_sector = -1;
    require(fat32_flush(&_fat) == 0, "retry FAT cache write-back after error");
    require(fat32_update_node(&_fat, &node) == 0, "retry directory metadata after error");
    require(flush_through_driver() == 0, "retry device Flush after write error");
    legal_io_after_error();
}

static void run_flush_fault(void) {
    fat32_node_t node;
    fsinfo_t info;
    char payload[700];
    int ret;
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "TARGET.TXT");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == (int)sizeof(payload),
            "write before device Flush fault");
    fail_flush = 1;
    ret = flush_through_driver();
    printf("OBSERVE case=%s flush_ret=%d flush_calls=%u\n", case_name, ret, flush_calls);
    require(ret == -1, "device Flush failure reaches the caller");
    fail_flush = 0;
    require(flush_through_driver() == 0, "device Flush retry succeeds");
    legal_io_after_error();
}

static void run_hook_error(void) {
#ifdef FAT32_CRASH_TEST
    fat32_node_t node;
    fat32_node_t setup_node;
    fat32_node_t arm_node;
    fsinfo_t info;
    fsinfo_t setup_info;
    fsinfo_t arm_info;
    char payload[700];
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "FAT32TG.TXT");
    info.name[0] = 0;
    ((fat32_node_t*)(uintptr_t)info.data)->name[0] = 0;
    require(_crash_scope == 2 && _crash_target == 1,
            "target create binds target scope");
    create_info(&setup_node, &setup_info, "FAT32RDY.TXT");
    require(_crash_scope == 0, "setup create changes scope to setup");
    create_info(&arm_node, &arm_info, "FAT32E2.TXT");
    require(_crash_target == 0 && _crash_phase == 2 && _crash_error == 1,
            "arm create clears stale target state");
    require(write_through_driver(&arm_node, &arm_info, "ARM", 3) == 3,
            "arm write itself does not trigger target fault");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == -1,
            "target write restores target scope without open and triggers FAT1 error");
    require(_crash_scope == 2 && _crash_target == 1,
            "current target I/O restores target scope after setup and arm");
    require(strstr(slog_capture, "FAT32_108_SCOPE_EVENT event=create") != NULL &&
            strstr(slog_capture, "FAT32_108_SCOPE_EVENT event=write") != NULL &&
            strstr(slog_capture, "FAT32_108_IO_WRITE scope=target") != NULL &&
            strstr(slog_capture, "kind=fat1 ret=-1") != NULL,
            "scope lifecycle trace records current target I/O");
    require(_crash_phase == 0, "one-shot error is disarmed after firing");
    require(fat32_flush(&_fat) == 0, "hook error FAT retry");
    require(fat32_update_node(&_fat, &node) == 0, "hook error metadata retry");
    require(flush_with_info(&info) == 0, "hook error device Flush retry");
    require(_crash_scope == 2 && _crash_target == 1 &&
            strstr(slog_capture, "FAT32_108_SCOPE_EVENT event=flush") != NULL,
            "current target fsync restores target scope without open");
    {
        fat32_node_t legal_node;
        fsinfo_t legal_info;
        create_info(&legal_node, &legal_info, "FAT32RC.TXT");
        legal_info.name[0] = 0;
        ((fat32_node_t*)(uintptr_t)legal_info.data)->name[0] = 0;
        require(write_through_driver(&legal_node, &legal_info, "", 0) == 0,
                "legal write without open");
        require(_crash_scope == 3 && _crash_target == 0,
                "current legal I/O restores legal scope without open");
    }
    legal_io_after_error();
#else
    require(0, "hook-error requires FAT32_CRASH_TEST");
#endif
}

static void run_hook_flush_error(void) {
#ifdef FAT32_CRASH_TEST
    fat32_node_t node;
    fat32_node_t arm_node;
    fsinfo_t info;
    fsinfo_t arm_info;
    char payload[700];
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "FAT32TG.TXT");
    require(fat32fs_open(NULL, 0, 0, &info, 0, &_fat) == 0,
            "phase-5 initial target open");
    create_info(&arm_node, &arm_info, "FAT32E5.TXT");
    require(fat32fs_open(NULL, 0, 0, &arm_info, 0, &_fat) == 0,
            "phase-5 error arm open");
    require(write_through_driver(&arm_node, &arm_info, "ARM", 3) == 3,
            "phase-5 arm write remains successful");
    require(fat32fs_open(NULL, 0, 0, &info, 0, &_fat) == 0,
            "phase-5 target reopen");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == (int)sizeof(payload),
            "phase-5 target write succeeds before Flush");
    slog_capture_len = 0;
    slog_capture[0] = 0;
    printf("OBSERVE case=%s before_flush phase=%d target=%d error=%d scope=%d\n",
            case_name, _crash_phase, _crash_target, _crash_error, _crash_scope);
    require(flush_through_driver() == -1, "phase-5 injected Flush reaches caller");
    require(_crash_phase == 0, "phase-5 one-shot error disarms");
    require(strstr(slog_capture, "FAT32_108_IO_FLUSH scope=target ret=-1") != NULL,
            "phase-5 real early return emits failed IO_FLUSH");
    printf("FAT32_108_SOURCE_ERROR5_LOG %s", slog_capture);
    require(flush_through_driver() == 0, "phase-5 legal Flush retry");
    legal_io_after_error();
    printf("FAT32_108_SOURCE_ERROR5_PASS\n");
#else
    require(0, "hook-flush-error requires FAT32_CRASH_TEST");
#endif
}

static void run_close_observe(void) {
#ifdef FAT32_CRASH_TEST
    fat32_node_t node;
    fsinfo_t info;
    char payload[700];
    fill_payload(payload, sizeof(payload));
    create_info(&node, &info, "FAT32TG.TXT");
    require(write_through_driver(&node, &info, payload, sizeof(payload)) == (int)sizeof(payload),
            "close observation target write");
    require(flush_with_info(&info) == 0, "close observation target fsync");
    slog_capture_len = 0;
    slog_capture[0] = 0;
    require(fat32fs_set(NULL, 0, &info, &_fat) == 0,
            "final-state set emits its own event");
    unsigned writes_after_set = write_calls;
    unsigned flushes_after_set = flush_calls;
    require(fat32fs_close(NULL, 0, 0, info.node, &info, &_fat) == 0,
            "close callback succeeds without durability side effects");
    require(write_calls == writes_after_set && flush_calls == flushes_after_set,
            "close adds no sector write and no device Flush");
    char* set_event = strstr(slog_capture, "FAT32_108_SCOPE_EVENT event=set");
    char* close_event = strstr(slog_capture, "FAT32_108_CLOSE_EVENT");
    require(set_event != NULL && close_event != NULL && set_event < close_event,
            "final-state set precedes close event");
    {
        fat32_node_t legal_node;
        fsinfo_t legal_info;
        char* before_legal_create = slog_capture + slog_capture_len;
        create_info(&legal_node, &legal_info, "FAT32RC.TXT");
        char* first_legal_write = strstr(before_legal_create, "FAT32_108_IO_WRITE");
        require(first_legal_write != NULL &&
                strncmp(first_legal_write, "FAT32_108_IO_WRITE scope=legal",
                        strlen("FAT32_108_IO_WRITE scope=legal")) == 0,
                "recovery create is legal before its own directory write");
    }
    require(fat32fs_umount(NULL, 0, &_fat) == 0, "umount completes existing Flush");
    require(flush_calls == flushes_after_set + 1 &&
            strstr(slog_capture, "FAT32_108_UMOUNT_EVENT") != NULL,
            "umount event is distinct from close and keeps its native Flush");
    check_mirrors();
#else
    require(0, "close-observe requires FAT32_CRASH_TEST");
#endif
}

int main(int argc, char** argv) {
    if(argc < 3 || argc > 4) {
        fprintf(stderr, "usage: %s <image> <normal|data-write|fat-copy1|fat-copy2|metadata-write|flush|reject-bpb|hook-error|hook-flush-error|close-observe> [output]\n", argv[0]);
        return 2;
    }
    case_name = argv[2];
    load_image(argv[1]);
    if(strcmp(case_name, "reject-bpb") == 0) {
        init_fat(0);
    }
    else {
        init_fat(1);
        if(strcmp(case_name, "normal") == 0)
            run_normal();
        else if(strcmp(case_name, "data-write") == 0)
            run_write_fault(0);
        else if(strcmp(case_name, "fat-copy1") == 0)
            run_write_fault(1);
        else if(strcmp(case_name, "fat-copy2") == 0)
            run_write_fault(2);
        else if(strcmp(case_name, "metadata-write") == 0)
            run_write_fault(3);
        else if(strcmp(case_name, "flush") == 0)
            run_flush_fault();
        else if(strcmp(case_name, "hook-error") == 0)
            run_hook_error();
        else if(strcmp(case_name, "hook-flush-error") == 0)
            run_hook_flush_error();
        else if(strcmp(case_name, "close-observe") == 0)
            run_close_observe();
        else {
            fprintf(stderr, "unknown case: %s\n", case_name);
            return 2;
        }
    }
    save_image(argc == 4 ? argv[3] : NULL);
    printf("FAT32_108_HOST_CASE_PASS case=%s checks=%u writes=%u flushes=%u\n",
            case_name, checks, write_calls, flush_calls);
    fat32_quit(&_fat);
    free(disk);
    return 0;
}

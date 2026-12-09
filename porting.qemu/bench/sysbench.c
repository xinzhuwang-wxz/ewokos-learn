#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <ewoksys/ipc.h>
#include <ewoksys/ipc_serv.h>
#include <ewoksys/syscall.h>
#include <ewoksys/sys.h>
#include <sysinfo.h>

#define SAMPLE_REPS 5
#define IPC_WARMUP 100
#define IPC_ITERS 1000
#define IPC_CALL_ID 0x454d
#define IPC_XOR_KEY 0x5aa5c33c
#define FIXTURE_PATH "/etc/edge-bench-1mib.bin"
#define FIXTURE_BLOCK 4096
#define FIXTURE_BYTES (1024 * 1024)
#define VFS_READ_PASSES 8
#define VFS_STAT_ITERS 2000
#define SYSCALL_ITERS 10000
#define COPY_BYTES (1024 * 1024)
#define COPY_PASSES 16

static volatile int _ipc_served;
static int _ipc_total;

static uint64_t timespec_ns(const struct timespec* ts) {
    return (uint64_t)ts->tv_sec * 1000000000ULL + (uint64_t)ts->tv_nsec;
}

static int clock_now(uint64_t* value) {
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return -1;
    *value = timespec_ns(&ts);
    return 0;
}

static void print_sample(const char* metric, int rep, uint64_t iterations,
        uint64_t bytes, uint64_t elapsed_ns) {
    printf("SYSBENCH {\"metric\":\"%s\",\"rep\":%d,\"iterations\":%llu,"
            "\"bytes\":%llu,\"elapsed_ns\":%llu}\n",
            metric, rep, (unsigned long long)iterations,
            (unsigned long long)bytes, (unsigned long long)elapsed_ns);
}

static int fail(const char* metric, int code) {
    printf("SYSBENCH_FAIL {\"metric\":\"%s\",\"code\":%d}\n", metric, code);
    return -1;
}

static void ipc_echo_handler(int from_pid, int cmd, proto_t* in, proto_t* out, void* p) {
    (void)from_pid;
    (void)cmd;
    (void)p;
    int32_t value = proto_read_int(in);
    PF->addi(out, value ^ IPC_XOR_KEY);
    _ipc_served++;
}

static int ipc_exchange(int peer, int32_t sequence) {
    proto_t in;
    proto_t out;
    PF->init(&in)->addi(&in, sequence);
    PF->init(&out);
    int res = ipc_call(peer, IPC_CALL_ID, &in, &out);
    int32_t got = res == 0 ? proto_read_int(&out) : 0;
    PF->clear(&in);
    PF->clear(&out);
    if(res != 0 || got != (sequence ^ IPC_XOR_KEY))
        return -1;
    return 0;
}

static int run_ipc(void) {
    _ipc_total = IPC_WARMUP + SAMPLE_REPS * IPC_ITERS;
    _ipc_served = 0;
    int child = fork();
    if(child < 0)
        return fail("ipc_roundtrip", 10);
    if(child == 0) {
        if(ipc_serv_run(ipc_echo_handler, NULL, NULL, 0) != 0)
            exit(11);
        while(_ipc_served < _ipc_total)
            usleep(1000);
        exit(0);
    }
    if(ipc_wait_ready(child) != 0)
        return fail("ipc_roundtrip", 12);

    int sequence = 0;
    for(int i = 0; i < IPC_WARMUP; i++, sequence++) {
        if(ipc_exchange(child, sequence) != 0)
            return fail("ipc_roundtrip", 13);
    }
    for(int rep = 0; rep < SAMPLE_REPS; rep++) {
        uint64_t start, end;
        if(clock_now(&start) != 0)
            return fail("ipc_roundtrip", 14);
        for(int i = 0; i < IPC_ITERS; i++, sequence++) {
            if(ipc_exchange(child, sequence) != 0)
                return fail("ipc_roundtrip", 15);
        }
        if(clock_now(&end) != 0 || end < start)
            return fail("ipc_roundtrip", 16);
        print_sample("ipc_roundtrip", rep, IPC_ITERS, 0, end - start);
    }
    int status = 0;
    if(waitpid(child, &status, 0) != child || status != 0)
        return fail("ipc_roundtrip", 17);
    return 0;
}

static void fill_fixture_block(uint8_t* block) {
    for(uint32_t i = 0; i < FIXTURE_BLOCK; i++)
        block[i] = (uint8_t)((i * 37u + (i >> 3) * 11u + 23u) & 0xff);
}

static int verify_repeated_block(const uint8_t* data, uint32_t bytes,
        const uint8_t* expected) {
    for(uint32_t offset = 0; offset < bytes; offset += FIXTURE_BLOCK) {
        if(memcmp(data + offset, expected, FIXTURE_BLOCK) != 0)
            return -1;
    }
    return 0;
}

static int read_fixture_pass(int fd, uint8_t* buffer, const uint8_t* expected) {
    if(lseek(fd, 0, SEEK_SET) != 0)
        return -1;
    for(uint32_t offset = 0; offset < FIXTURE_BYTES; offset += FIXTURE_BLOCK) {
        uint32_t done = 0;
        while(done < FIXTURE_BLOCK) {
            int got = read(fd, buffer + done, FIXTURE_BLOCK - done);
            if(got <= 0)
                return -1;
            done += (uint32_t)got;
        }
        if(memcmp(buffer, expected, FIXTURE_BLOCK) != 0)
            return -1;
    }
    return 0;
}

static int run_vfs_read(void) {
    uint8_t expected[FIXTURE_BLOCK];
    uint8_t buffer[FIXTURE_BLOCK];
    fill_fixture_block(expected);
    int fd = open(FIXTURE_PATH, O_RDONLY);
    if(fd < 0)
        return fail("vfs_seq_read_warm", 20);
    if(read_fixture_pass(fd, buffer, expected) != 0) {
        close(fd);
        return fail("vfs_seq_read_warm", 21);
    }
    for(int rep = 0; rep < SAMPLE_REPS; rep++) {
        uint64_t start, end;
        if(clock_now(&start) != 0) {
            close(fd);
            return fail("vfs_seq_read_warm", 22);
        }
        for(int pass = 0; pass < VFS_READ_PASSES; pass++) {
            if(read_fixture_pass(fd, buffer, expected) != 0) {
                close(fd);
                return fail("vfs_seq_read_warm", 23);
            }
        }
        if(clock_now(&end) != 0 || end < start) {
            close(fd);
            return fail("vfs_seq_read_warm", 24);
        }
        print_sample("vfs_seq_read_warm", rep, VFS_READ_PASSES,
                (uint64_t)FIXTURE_BYTES * VFS_READ_PASSES, end - start);
    }
    close(fd);
    return 0;
}

static int run_vfs_stat(void) {
    struct stat st;
    if(stat("/etc/passwd", &st) != 0 || st.st_size <= 0 || !S_ISREG(st.st_mode))
        return fail("vfs_stat_passwd", 30);
    off_t expected_size = st.st_size;
    for(int rep = 0; rep < SAMPLE_REPS; rep++) {
        uint64_t start, end;
        if(clock_now(&start) != 0)
            return fail("vfs_stat_passwd", 31);
        for(int i = 0; i < VFS_STAT_ITERS; i++) {
            if(stat("/etc/passwd", &st) != 0 || st.st_size != expected_size ||
                    st.st_uid != 0 || !S_ISREG(st.st_mode))
                return fail("vfs_stat_passwd", 32);
        }
        if(clock_now(&end) != 0 || end < start)
            return fail("vfs_stat_passwd", 33);
        print_sample("vfs_stat_passwd", rep, VFS_STAT_ITERS, 0, end - start);
    }
    return 0;
}

static int run_syscall(void) {
    int expected = getpid();
    for(int rep = 0; rep < SAMPLE_REPS; rep++) {
        uint64_t start, end;
        if(clock_now(&start) != 0)
            return fail("syscall_getpid", 40);
        for(int i = 0; i < SYSCALL_ITERS; i++) {
            if((int)syscall1(SYS_GET_PID, (ewokos_addr_t)-1) != expected)
                return fail("syscall_getpid", 41);
        }
        if(clock_now(&end) != 0 || end < start)
            return fail("syscall_getpid", 42);
        print_sample("syscall_getpid", rep, SYSCALL_ITERS, 0, end - start);
    }
    return 0;
}

static int run_memcpy(void) {
    uint8_t expected[FIXTURE_BLOCK];
    fill_fixture_block(expected);
    uint8_t* source = malloc(COPY_BYTES);
    uint8_t* dest = malloc(COPY_BYTES);
    if(source == NULL || dest == NULL) {
        free(source);
        free(dest);
        return fail("memcpy_1mib", 50);
    }
    for(uint32_t offset = 0; offset < COPY_BYTES; offset += FIXTURE_BLOCK)
        memcpy(source + offset, expected, FIXTURE_BLOCK);
    memcpy(dest, source, COPY_BYTES);
    for(int rep = 0; rep < SAMPLE_REPS; rep++) {
        uint64_t start, end;
        if(clock_now(&start) != 0) {
            free(source);
            free(dest);
            return fail("memcpy_1mib", 51);
        }
        for(int pass = 0; pass < COPY_PASSES; pass++)
            memcpy(dest, source, COPY_BYTES);
        if(clock_now(&end) != 0 || end < start) {
            free(source);
            free(dest);
            return fail("memcpy_1mib", 52);
        }
        if(verify_repeated_block(dest, COPY_BYTES, expected) != 0) {
            free(source);
            free(dest);
            return fail("memcpy_1mib", 53);
        }
        print_sample("memcpy_1mib", rep, COPY_PASSES,
                (uint64_t)COPY_BYTES * COPY_PASSES, end - start);
    }
    free(source);
    free(dest);
    return 0;
}

static int print_memory(void) {
    sys_info_t info;
    sys_state_t state;
    if(sys_get_sys_info(&info) != 0)
        return fail("memory", 60);
    syscall1(SYS_GET_SYS_STATE, (ewokos_addr_t)&state);
    ewokos_addr_t kernel_span = info.allocable_phy_mem_base - info.phy_offset;
    ewokos_addr_t core = state.kernel_ram ? state.kernel_ram : kernel_span;
    ewokos_addr_t allocable_span = info.allocable_phy_mem_base < info.allocable_phy_mem_top ?
        info.allocable_phy_mem_top - info.allocable_phy_mem_base : 0;
    ewokos_addr_t heap_ram = state.allocable_ram;
    if(heap_ram == 0 || heap_ram > allocable_span)
        heap_ram = allocable_span;
    ewokos_addr_t managed = core + heap_ram;
    ewokos_addr_t kmalloc_used = info.kmalloc_size > state.mem.kfree ?
        info.kmalloc_size - state.mem.kfree : 0;
    ewokos_addr_t free_allocable = state.mem.free + state.free_1k;
    ewokos_addr_t used_allocable = heap_ram > free_allocable ? heap_ram - free_allocable : 0;
    ewokos_addr_t free_total = free_allocable + state.mem.kfree;
    ewokos_addr_t used_total = managed > free_total ? managed - free_total : 0;
    printf("SYSBENCH {\"metric\":\"memory\",\"total_usable_bytes\":%llu,"
            "\"managed_bytes\":%llu,\"used_bytes\":%llu,\"core_bytes\":%llu,"
            "\"heap_ram_bytes\":%llu,\"allocable_used_bytes\":%llu,"
            "\"allocable_free_bytes\":%llu,\"kmalloc_used_bytes\":%llu,"
            "\"kmalloc_capacity_bytes\":%u,\"dma_used_bytes\":%llu,"
            "\"shm_used_bytes\":%llu}\n",
            (unsigned long long)info.total_usable_mem_size,
            (unsigned long long)managed, (unsigned long long)used_total,
            (unsigned long long)core, (unsigned long long)heap_ram,
            (unsigned long long)used_allocable, (unsigned long long)free_allocable,
            (unsigned long long)kmalloc_used, info.kmalloc_size,
            (unsigned long long)state.dma_used, (unsigned long long)state.mem.shared);
    return 0;
}

int main(int argc, char** argv) {
    setbuf(stdout, NULL);
    if(argc != 2)
        return 64;
    if(strcmp(argv[1], "mem") == 0)
        return print_memory() == 0 ? 0 : 1;
    if(strcmp(argv[1], "all") != 0)
        return 64;

    printf("SYSBENCH_CONFIG {\"sample_reps\":%d,\"ipc_warmup\":%d,"
            "\"ipc_iterations\":%d,\"vfs_fixture_bytes\":%d,"
            "\"vfs_read_passes\":%d,\"vfs_stat_iterations\":%d,"
            "\"syscall_iterations\":%d,\"memcpy_bytes_per_pass\":%d,"
            "\"memcpy_passes\":%d,\"clock\":\"CLOCK_MONOTONIC\"}\n",
            SAMPLE_REPS, IPC_WARMUP, IPC_ITERS, FIXTURE_BYTES,
            VFS_READ_PASSES, VFS_STAT_ITERS, SYSCALL_ITERS,
            COPY_BYTES, COPY_PASSES);
    if(run_ipc() != 0 || run_vfs_read() != 0 || run_vfs_stat() != 0 ||
            run_syscall() != 0 || run_memcpy() != 0) {
        printf("SYSBENCH_RESULT FAIL\n");
        return 1;
    }
    printf("SYSBENCH_RESULT PASS\n");
    return 0;
}

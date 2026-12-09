#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define main virt_powerd_main
#define open mock_open
#define fsync mock_fsync
#define close mock_close
#define usleep mock_usleep
#include "../powerd.c"
#undef usleep
#undef close
#undef fsync
#undef open
#undef main

typedef enum {
    EVENT_OPEN,
    EVENT_FSYNC,
    EVENT_CLOSE,
    EVENT_PSCI
} event_t;

static event_t events[64];
static int event_count;
static int open_error;
static int fsync_error;
static int close_error;
static uint64_t psci_result;
static uint32_t pl061_regs[PL061_MMIO_SIZE / sizeof(uint32_t)];
static int sleep_calls;
static int checks;
static int failures;
static ewokos_addr_t last_op;
static ewokos_addr_t last_arg;
static ewokos_addr_t last_size;

int mock_open(const char* path, int flags, ...) {
    (void)flags;
    if(strcmp(path, "/") != 0)
        return -1;
    events[event_count++] = EVENT_OPEN;
    if(open_error != 0) {
        errno = open_error;
        return -1;
    }
    return 47;
}

int mock_fsync(int fd) {
    if(fd != 47)
        return -1;
    events[event_count++] = EVENT_FSYNC;
    if(fsync_error != 0) {
        errno = fsync_error;
        return -1;
    }
    return 0;
}

int mock_close(int fd) {
    if(fd != 47)
        return -1;
    events[event_count++] = EVENT_CLOSE;
    if(close_error != 0) {
        errno = close_error;
        return -1;
    }
    return 0;
}

int mock_usleep(unsigned int usec) {
    if(usec != POWER_POLL_US)
        return -1;
    sleep_calls++;
    return 0;
}

uint64_t syscall3(ewokos_addr_t code, ewokos_addr_t op, ewokos_addr_t arg,
        ewokos_addr_t size) {
    if(code != SYS_PLATFORM_CTL)
        return (uint64_t)-1;
    events[event_count++] = EVENT_PSCI;
    last_op = op;
    last_arg = arg;
    last_size = size;
    return psci_result;
}

int proc_info(int pid, procinfo_t* info) {
    if(pid != 7 && pid != 42)
        return -1;
    info->uid = pid == 7 ? 0 : 1000;
    return 0;
}

void slog(const char* format, ...) {
    (void)format;
}

int device_run(vdevice_t* dev, const char* mnt, int type, int mode, bool multi) {
    (void)dev;
    (void)mnt;
    (void)type;
    (void)mode;
    (void)multi;
    return 0;
}

ewokos_addr_t mmio_map_offset(uint32_t offset, uint32_t size) {
    if(offset != PL061_MMIO_OFFSET || size != PL061_MMIO_SIZE)
        return 0;
    return (ewokos_addr_t)(uintptr_t)pl061_regs;
}

#define CHECK(condition) do { \
    checks++; \
    if(!(condition)) { \
        failures++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    } \
} while(0)

static void reset_case(void) {
    event_count = 0;
    open_error = 0;
    fsync_error = 0;
    close_error = 0;
    psci_result = (uint64_t)-1;
    memset(pl061_regs, 0, sizeof(pl061_regs));
    sleep_calls = 0;
    last_op = 99;
    last_arg = 99;
    last_size = 99;
    _pl061 = (ewokos_addr_t)(uintptr_t)pl061_regs;
    _power_key_down = false;
}

static char* request_shutdown(int pid) {
    char* argv[] = { (char*)"shutdown", NULL };
    return power_dev_cmd(NULL, pid, 1, argv, NULL);
}

static void check_event_order(int count, event_t a, event_t b, event_t c,
        event_t d) {
    CHECK(event_count == count);
    if(count >= 1) CHECK(events[0] == a);
    if(count >= 2) CHECK(events[1] == b);
    if(count >= 3) CHECK(events[2] == c);
    if(count >= 4) CHECK(events[3] == d);
}

static void test_battery_protocol(void) {
    for(int expected = 10; expected <= 100; expected++) {
        uint8_t data[4] = { 0xaa, 0xaa, 0xaa, 0xaa };
        CHECK(power_read(NULL, 0, 0, NULL, data, 3, 0, NULL) == 3);
        CHECK(data[0] == 1 && data[1] == 1 && data[2] == expected);
        CHECK(data[3] == 0xaa);
    }
    uint8_t wrapped[3] = { 0, 0, 0 };
    CHECK(power_read(NULL, 0, 0, NULL, wrapped, 3, 0, NULL) == 3);
    CHECK(wrapped[0] == 1 && wrapped[1] == 1 && wrapped[2] == 10);
}

static void test_non_root_denied(void) {
    reset_case();
    char* ret = request_shutdown(42);
    CHECK(ret != NULL && strcmp(ret, "shutdown: permission denied\n") == 0);
    CHECK(event_count == 0);
    free(ret);
}

static void test_open_failure(void) {
    reset_case();
    open_error = 13;
    char* ret = request_shutdown(7);
    CHECK(ret != NULL && strstr(ret, "open / failed") != NULL);
    CHECK(ret != NULL && strstr(ret, "PSCI not called") != NULL);
    check_event_order(1, EVENT_OPEN, EVENT_OPEN, EVENT_OPEN, EVENT_OPEN);
    free(ret);
}

static void test_fsync_failure(void) {
    reset_case();
    fsync_error = 5;
    char* ret = request_shutdown(7);
    CHECK(ret != NULL && strstr(ret, "fsync / failed") != NULL);
    CHECK(ret != NULL && strstr(ret, "PSCI not called") != NULL);
    check_event_order(3, EVENT_OPEN, EVENT_FSYNC, EVENT_CLOSE, EVENT_CLOSE);
    free(ret);
}

static void test_close_failure(void) {
    reset_case();
    close_error = 6;
    char* ret = request_shutdown(7);
    CHECK(ret != NULL && strstr(ret, "close / failed") != NULL);
    CHECK(ret != NULL && strstr(ret, "PSCI not called") != NULL);
    check_event_order(3, EVENT_OPEN, EVENT_FSYNC, EVENT_CLOSE, EVENT_CLOSE);
    free(ret);
}

static void test_success_order_and_psci_return(void) {
    reset_case();
    psci_result = (uint64_t)-2;
    char* ret = request_shutdown(7);
    check_event_order(4, EVENT_OPEN, EVENT_FSYNC, EVENT_CLOSE, EVENT_PSCI);
    CHECK(last_op == VIRT_PLATFORM_SYS_OFF);
    CHECK(last_arg == 0 && last_size == 0);
    CHECK(ret != NULL && strstr(ret, "PSCI SYSTEM_OFF returned -2") != NULL);
    CHECK(ret != NULL && strstr(ret, "shutdown failed") != NULL);
    free(ret);
}

static void test_pl061_single_shot(void) {
    reset_case();
    pl061_regs[PL061_DATA_ALL / sizeof(uint32_t)] = 1U << POWER_GPIO;
    for(int i = 0; i < 6; i++)
        CHECK(power_loop_step(NULL, NULL) == 0);
    check_event_order(4, EVENT_OPEN, EVENT_FSYNC, EVENT_CLOSE, EVENT_PSCI);
    CHECK(sleep_calls == 6);
    CHECK(_power_key_down);

    memset(pl061_regs, 0, sizeof(pl061_regs));
    CHECK(power_loop_step(NULL, NULL) == 0);
    CHECK(event_count == 4);
    CHECK(!_power_key_down);

    pl061_regs[PL061_DATA_ALL / sizeof(uint32_t)] = 1U << POWER_GPIO;
    CHECK(power_loop_step(NULL, NULL) == 0);
    CHECK(event_count == 8);
    CHECK(events[7] == EVENT_PSCI);
    CHECK(sleep_calls == 8);
}

static void test_status_is_unprivileged(void) {
    reset_case();
    char* argv[] = { (char*)"status", NULL };
    char* ret = power_dev_cmd(NULL, 42, 1, argv, NULL);
    CHECK(ret != NULL && strstr(ret, "PL061 GPIO3=mapped") != NULL);
    CHECK(event_count == 0);
    free(ret);
}

int main(void) {
    CHECK(PL061_MMIO_OFFSET == 0x01030000U);
    CHECK(PL061_MMIO_OFFSET + PL061_MMIO_SIZE <= 0x04000000U);
    test_battery_protocol();
    test_non_root_denied();
    test_open_failure();
    test_fsync_failure();
    test_close_failure();
    test_success_order_and_psci_return();
    test_pl061_single_shot();
    test_status_is_unprivileged();

    if(failures != 0) {
        fprintf(stderr, "POWERD_HOST_FAIL checks=%d failures=%d\n",
                checks, failures);
        return 1;
    }
    printf("POWERD_HOST_PASS checks=%d battery=unchanged order=open,fsync,close,psci pl061=single-shot\n",
            checks);
    return 0;
}

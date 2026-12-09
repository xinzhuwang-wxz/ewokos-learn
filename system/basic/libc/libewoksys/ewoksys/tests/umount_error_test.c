#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define handle vdevice_ipc_handle
#include "../src/vdevice.c"
#undef handle
#define vfs_get_file vfs_client_get_file
#include "../src/vfs.c"
#undef vfs_get_file
#include "../src/mstr.c"
#include "../src/proto.c"

static vdevice_t test_dev;
static int finalize_result;
static int finalize_errno;
static int finalize_sets_errno;
static int server_initial_errno;
static int finalize_calls;
static int namespace_result;
static int namespace_calls;
static int namespace_mounted = 1;
static int command_ipc_result;

static void fail(const char* case_name, const char* check) {
    fprintf(stderr, "UMOUNT113_FAIL case=%s check=%s\n", case_name, check);
    exit(1);
}

static void check(int condition, const char* case_name, const char* check_name) {
    if(!condition)
        fail(case_name, check_name);
}

static int finalize(vdevice_t* dev, ewokos_addr_t node, void* p) {
    (void)p;
    finalize_calls++;
    check(dev == &test_dev, "callback", "device identity");
    check(node == 41, "callback", "mount node identity");
    if(finalize_sets_errno)
        errno = finalize_errno;
    return finalize_result;
}

int get_vfsd_pid(void) {
    return 1;
}

int dev_create(int dev_pid, fsinfo_t* info_to, fsinfo_t* info) {
    (void)dev_pid;
    (void)info_to;
    (void)info;
    return -1;
}

int dev_stat(int dev_pid, fsinfo_t* info, node_stat_t* stat) {
    (void)dev_pid;
    (void)info;
    (void)stat;
    return 0;
}

bool _proc_global_need_lock;

map_t hashmap_new(uint32_t init_size) {
    (void)init_size;
    return &test_dev;
}

signal_handler_t sys_signal(int sig_no, signal_handler_t handler, void* p) {
    (void)sig_no;
    (void)handler;
    (void)p;
    return NULL;
}

int ipc_serv_run(ipc_serv_handle_t handler, ipc_handled_t handled, void* p, int flags) {
    (void)handler;
    (void)handled;
    (void)p;
    (void)flags;
    return 0;
}

int ipc_disable(void) {
    return 0;
}

void proc_malloc_lock_prepare(void) {
}

int ipc_call(int to_pid, int call_id, const proto_t* ipkg, proto_t* opkg) {
    (void)to_pid;
    if(call_id == FS_CMD_DEV_CNTL) {
        if(command_ipc_result != 0)
            return command_ipc_result;
        errno = server_initial_errno;
        do_dev_cntl(&test_dev, 99, (proto_t*)ipkg, opkg, test_dev.extra_data);
        errno = 0;
        return 0;
    }
    if(call_id == VFS_UMOUNT) {
        ewokos_addr_t node = (ewokos_addr_t)proto_read_int((proto_t*)ipkg);
        check(node == 41, "namespace", "mount node identity");
        namespace_calls++;
        if(namespace_result == 0)
            namespace_mounted = 0;
        PF->clear(opkg)->addi(opkg, namespace_result);
        return 0;
    }
    if(call_id == VFS_GET_BY_NAME || call_id == VFS_NEW_NODE) {
        fsinfo_t info;
        memset(&info, 0, sizeof(info));
        info.node = 41;
        info.mount_pid = getpid();
        PF->clear(opkg)->addi(opkg, call_id == VFS_GET_BY_NAME ? 41 : 0)->
                add(opkg, &info, sizeof(info));
        return 0;
    }
    if(call_id == VFS_MOUNT) {
        PF->clear(opkg)->addi(opkg, 0);
        return 0;
    }
    return -1;
}

void slog(const char* fmt, ...) {
    (void)fmt;
}

static int request_umount(int* error) {
    proto_t out;
    PF->init(&out);
    errno = 0;
    int ret = dev_cntl_by_pid(77, DEV_CMD_UMOUNT, NULL, &out);
    *error = errno;
    PF->clear(&out);
    return ret;
}

static void reset_dev(void) {
    memset(&test_dev, 0, sizeof(test_dev));
    test_dev.mnt_info.node = 41;
    test_dev.umount = finalize;
    finalize_result = -1;
    finalize_errno = EIO;
    finalize_sets_errno = 1;
    server_initial_errno = 0;
    finalize_calls = 0;
    namespace_result = 0;
    namespace_calls = 0;
    namespace_mounted = 1;
    command_ipc_result = 0;
}

static void flush_failure_case(void) {
    const char* case_name = "flush-failure-retry";
    reset_dev();

    int error = 0;
    int ret = request_umount(&error);
    printf("OBSERVE case=%s stage=failed ret=%d errno=%d finalize=%d "
            "namespace=%d mounted=%d terminated=%d hook=%d\n",
            case_name, ret, error, finalize_calls, namespace_calls,
            namespace_mounted, test_dev.terminated, test_dev.umount != NULL);
    check(ret == -1, case_name, "driver failure reaches caller");
    check(error == EIO, case_name, "driver errno crosses IPC");
    check(finalize_calls == 1, case_name, "one failed finalize attempt");
    check(namespace_calls == 0, case_name, "namespace untouched after flush failure");
    check(namespace_mounted, case_name, "mount retained after flush failure");
    check(!test_dev.terminated, case_name, "service retained after flush failure");
    check(test_dev.umount == finalize, case_name, "finalize retry remains armed");

    finalize_result = 0;
    finalize_errno = 0;
    ret = request_umount(&error);
    printf("OBSERVE case=%s stage=retry ret=%d errno=%d finalize=%d "
            "namespace=%d mounted=%d terminated=%d hook=%d\n",
            case_name, ret, error, finalize_calls, namespace_calls,
            namespace_mounted, test_dev.terminated, test_dev.umount != NULL);
    check(ret == 0, case_name, "retry succeeds");
    check(finalize_calls == 2, case_name, "retry finalizes once");
    check(namespace_calls == 1, case_name, "retry detaches once");
    check(!namespace_mounted && test_dev.terminated, case_name, "retry releases mount and service");
    check(test_dev.umount == NULL, case_name, "successful finalize is disarmed");

    if(test_dev.umount != NULL)
        test_dev.umount(&test_dev, test_dev.mnt_info.node, test_dev.extra_data);
    check(finalize_calls == 2, case_name, "teardown does not finalize twice");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

static void flush_default_errno_case(void) {
    const char* case_name = "flush-default-errno";
    reset_dev();
    finalize_sets_errno = 0;
    server_initial_errno = EBUSY;

    int error = 0;
    int ret = request_umount(&error);
    printf("OBSERVE case=%s ret=%d errno=%d residual=%d finalize=%d namespace=%d "
            "mounted=%d terminated=%d hook=%d\n", case_name, ret, error,
            server_initial_errno, finalize_calls, namespace_calls, namespace_mounted,
            test_dev.terminated, test_dev.umount != NULL);
    check(ret == -1, case_name, "errno-less driver failure reaches caller");
    check(error == EIO, case_name, "errno-less flush failure falls back to EIO");
    check(error != EBUSY, case_name, "stale server errno is not propagated");
    check(namespace_calls == 0 && namespace_mounted && !test_dev.terminated,
            case_name, "errno-less failure remains retryable");
    check(test_dev.umount == finalize, case_name, "errno-less failure keeps finalize armed");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

static void namespace_failure_case(void) {
    const char* case_name = "namespace-failure-retry";
    reset_dev();
    finalize_result = 0;
    finalize_errno = 0;
    namespace_result = EBUSY;

    int error = 0;
    int ret = request_umount(&error);
    printf("OBSERVE case=%s stage=failed ret=%d errno=%d finalize=%d "
            "namespace=%d mounted=%d terminated=%d hook=%d\n",
            case_name, ret, error, finalize_calls, namespace_calls,
            namespace_mounted, test_dev.terminated, test_dev.umount != NULL);
    check(ret == -EBUSY, case_name, "namespace failure reaches caller");
    check(error == EBUSY, case_name, "namespace errno crosses IPC");
    check(finalize_calls == 1, case_name, "finalize completed before namespace failure");
    check(namespace_calls == 1 && namespace_mounted, case_name, "busy mount retained");
    check(!test_dev.terminated, case_name, "service retained for namespace retry");
    check(test_dev.umount == NULL, case_name, "completed finalize stays disarmed");

    namespace_result = 0;
    ret = request_umount(&error);
    printf("OBSERVE case=%s stage=retry ret=%d errno=%d finalize=%d "
            "namespace=%d mounted=%d terminated=%d hook=%d\n",
            case_name, ret, error, finalize_calls, namespace_calls,
            namespace_mounted, test_dev.terminated, test_dev.umount != NULL);
    check(ret == 0, case_name, "namespace retry succeeds");
    check(finalize_calls == 1, case_name, "namespace retry does not finalize again");
    check(namespace_calls == 2, case_name, "namespace retry detaches");
    check(!namespace_mounted && test_dev.terminated, case_name, "retry releases mount and service");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

static void ipc_unavailable_case(void) {
    const char* case_name = "ipc-unavailable";
    reset_dev();
    command_ipc_result = -1;

    int error = 0;
    int ret = request_umount(&error);
    printf("OBSERVE case=%s ret=%d errno=%d finalize=%d namespace=%d "
            "mounted=%d terminated=%d\n", case_name, ret, error, finalize_calls,
            namespace_calls, namespace_mounted, test_dev.terminated);
    check(ret == -1, case_name, "IPC failure reaches caller");
    check(error == EIO, case_name, "IPC failure has diagnostic errno");
    check(finalize_calls == 0 && namespace_calls == 0, case_name, "unreachable daemon has no local side effects");
    check(namespace_mounted && !test_dev.terminated, case_name, "local state is unchanged");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

static void ramfs_no_hook_case(void) {
    const char* case_name = "ramfs-no-hook";
    reset_dev();
    test_dev.umount = NULL;

    int error = 0;
    int ret = request_umount(&error);
    printf("OBSERVE case=%s ret=%d errno=%d finalize=%d namespace=%d "
            "mounted=%d terminated=%d\n", case_name, ret, error, finalize_calls,
            namespace_calls, namespace_mounted, test_dev.terminated);
    check(ret == 0, case_name, "driver without finalize hook unmounts");
    check(finalize_calls == 0 && namespace_calls == 1, case_name, "only namespace detach runs");
    check(!namespace_mounted && test_dev.terminated, case_name, "mount and service stop");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

static void removed_force_cleanup_case(void) {
    const char* case_name = "removed-force-cleanup";
    reset_dev();
    test_dev.terminated = true;

    int ret = device_run(&test_dev, "/mnt/test", FS_TYPE_DIR, 0755, false);
    printf("OBSERVE case=%s ret=%d errno=%d finalize=%d namespace=%d "
            "mounted=%d terminated=%d\n", case_name, ret, errno, finalize_calls,
            namespace_calls, namespace_mounted, test_dev.terminated);
    check(ret == 0, case_name, "stopped device teardown returns");
    check(finalize_calls == 1, case_name, "removed device finalizes once");
    check(namespace_calls == 1, case_name, "failed finalize does not skip namespace cleanup");
    check(!namespace_mounted && test_dev.terminated, case_name, "removed device remains stopped and detached");
    printf("UMOUNT113_CASE_PASS case=%s\n", case_name);
}

int main(int argc, char** argv) {
    if(argc != 2) {
        fprintf(stderr, "usage: %s flush-failure-retry|flush-default-errno|namespace-failure-retry|ipc-unavailable|ramfs-no-hook|removed-force-cleanup\n", argv[0]);
        return 2;
    }
    if(strcmp(argv[1], "flush-failure-retry") == 0)
        flush_failure_case();
    else if(strcmp(argv[1], "flush-default-errno") == 0)
        flush_default_errno_case();
    else if(strcmp(argv[1], "namespace-failure-retry") == 0)
        namespace_failure_case();
    else if(strcmp(argv[1], "ipc-unavailable") == 0)
        ipc_unavailable_case();
    else if(strcmp(argv[1], "ramfs-no-hook") == 0)
        ramfs_no_hook_case();
    else if(strcmp(argv[1], "removed-force-cleanup") == 0)
        removed_force_cleanup_case();
    else {
        fprintf(stderr, "unknown case: %s\n", argv[1]);
        return 2;
    }
    return 0;
}

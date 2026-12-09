#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef PRODUCT_SOURCE
#error PRODUCT_SOURCE must name the real driver source
#endif

#ifdef TEST_SDFSD
#include <pthread.h>
static int test_pthread_rwlock_wrlock(pthread_rwlock_t* lock);
static int test_pthread_rwlock_unlock(pthread_rwlock_t* lock);
#define pthread_rwlock_wrlock test_pthread_rwlock_wrlock
#define pthread_rwlock_unlock test_pthread_rwlock_unlock
#define DRIVER_NAME "sdfsd"
#define HANDLER sdext_unlink
#define PRODUCT_MAIN sdfsd_product_main
#elif defined(TEST_NVMEFSD)
#define DRIVER_NAME "nvmefsd"
#define HANDLER nvmeext3_unlink
#define PRODUCT_MAIN nvmefsd_product_main
#else
#define DRIVER_NAME "atafsd"
#define HANDLER ataext3_unlink
#define PRODUCT_MAIN atafsd_product_main
#endif

#define main PRODUCT_MAIN
#define ext3_rmdir test_ext3_rmdir
#define ext3_unlink test_ext3_unlink
#define ext3_commit test_ext3_commit
#define vfs_del_node test_vfs_del_node
#include PRODUCT_SOURCE
#undef main
#undef ext3_rmdir
#undef ext3_unlink
#undef ext3_commit
#undef vfs_del_node
#undef pthread_rwlock_wrlock
#undef pthread_rwlock_unlock

_Static_assert(__builtin_types_compatible_p(__typeof__(&HANDLER),
        __typeof__(((vdevice_t*)0)->unlink)),
        DRIVER_NAME " unlink callback must match vdevice_t.unlink");

static int remove_result;
static int commit_result;
static int remove_calls;
static int commit_calls;
static int vfs_del_calls;
static int backend_present;
static int node_present;
static int lock_depth;
static vdevice_t callback_dev;

static void check_lock(int expected) {
#ifdef TEST_SDFSD
    assert(lock_depth == expected);
#else
    (void)expected;
#endif
}

static int32_t remove_entry(ext3_t* ext3, const char* fname) {
    check_lock(1);
    assert(strcmp(fname, "victim") == 0);
    assert(ext3->error == 0);
    assert(backend_present);
    remove_calls++;
    if(remove_result == 0)
        backend_present = 0;
    return remove_result;
}

int32_t test_ext3_rmdir(ext3_t* ext3, const char* fname) {
    return remove_entry(ext3, fname);
}

int32_t test_ext3_unlink(ext3_t* ext3, const char* fname) {
    return remove_entry(ext3, fname);
}

int32_t test_ext3_commit(ext3_t* ext3) {
    check_lock(1);
    assert(remove_calls == 1);
    assert(remove_result == 0);
    commit_calls++;
    if(commit_result != 0)
        ext3->error = 1;
    return commit_result;
}

int test_vfs_del_node(ewokos_addr_t node) {
    (void)node;
    check_lock(0);
    vfs_del_calls++;
    node_present = 0;
    return 0;
}

#ifdef TEST_SDFSD
int32_t kernel_tic_nsec(uint64_t* nsec) {
    static uint64_t now;
    now += 1000;
    *nsec = now;
    return 0;
}

static int test_pthread_rwlock_wrlock(pthread_rwlock_t* lock) {
    int ret = pthread_rwlock_wrlock(lock);
    assert(ret == 0);
    lock_depth++;
    return ret;
}

static int test_pthread_rwlock_unlock(pthread_rwlock_t* lock) {
    assert(lock_depth == 1);
    lock_depth--;
    return pthread_rwlock_unlock(lock);
}
#endif

static int call_handler(fsinfo_t* info, ext3_t* ext3) {
    return callback_dev.unlink(&callback_dev, info, "victim", ext3);
}

static void reset_case(void) {
    remove_result = 0;
    commit_result = 0;
    remove_calls = 0;
    commit_calls = 0;
    vfs_del_calls = 0;
    backend_present = 1;
    node_present = 1;
    assert(lock_depth == 0);
}

static void check_unlocked(void) {
    assert(lock_depth == 0);
#ifdef TEST_SDFSD
    assert(pthread_rwlock_trywrlock(&_fs_lock) == 0);
    assert(pthread_rwlock_unlock(&_fs_lock) == 0);
#endif
}

static void exercise_type(fsinfo_t* info, ext3_t* ext3, const char* type) {
    int ret;

    reset_case();
    remove_result = -1;
    ret = call_handler(info, ext3);
    printf("REMOVE_FAILURE driver=%s type=%s handler_ret=%d "
            "remove_calls=%d commit_calls=%d vfs_del_calls=%d node_present=%d\n",
            DRIVER_NAME, type, ret, remove_calls, commit_calls,
            vfs_del_calls, node_present);
    assert(ret == -1);
    assert(remove_calls == 1 && commit_calls == 0 && vfs_del_calls == 0);
    assert(backend_present && node_present);
    check_unlocked();

    reset_case();
    commit_result = -1;
    ret = call_handler(info, ext3);
    printf("COMMIT_FAILURE driver=%s type=%s handler_ret=%d "
            "remove_calls=%d commit_calls=%d vfs_del_calls=%d "
            "backend_present=%d node_present=%d\n",
            DRIVER_NAME, type, ret, remove_calls, commit_calls,
            vfs_del_calls, backend_present, node_present);
    assert(!backend_present);
    assert(ret == -1);
    assert(remove_calls == 1 && commit_calls == 1 && vfs_del_calls == 0);
    assert(node_present);
    check_unlocked();

    backend_present = 1;
    ext3->error = 0;
    remove_calls = 0;
    commit_result = 0;
    ret = call_handler(info, ext3);
    printf("RECOVERY_RETRY_SUCCESS driver=%s type=%s handler_ret=%d "
            "remove_calls=%d commit_calls=%d vfs_del_calls=%d node_present=%d\n",
            DRIVER_NAME, type, ret, remove_calls, commit_calls,
            vfs_del_calls, node_present);
    assert(ret == 0);
    assert(remove_calls == 1 && commit_calls == 2 && vfs_del_calls == 1);
    assert(!backend_present && !node_present);
    check_unlocked();

    reset_case();
    ret = call_handler(info, ext3);
    printf("SUCCESS driver=%s type=%s handler_ret=%d "
            "remove_calls=%d commit_calls=%d vfs_del_calls=%d node_present=%d\n",
            DRIVER_NAME, type, ret, remove_calls, commit_calls,
            vfs_del_calls, node_present);
    assert(ret == 0);
    assert(remove_calls == 1 && commit_calls == 1 && vfs_del_calls == 1);
    assert(!backend_present && !node_present);
    check_unlocked();
}

int main(void) {
    ext3_t ext3;
    fsinfo_t info;

    memset(&ext3, 0, sizeof(ext3));
    memset(&info, 0, sizeof(info));
    memset(&callback_dev, 0, sizeof(callback_dev));
#ifdef TEST_SDFSD
    assert(pthread_rwlock_init(&_fs_lock, NULL) == 0);
#endif
    info.node = 109;
    callback_dev.unlink = HANDLER;
    printf("SIGNATURE driver=%s callback=int compatible=yes\n", DRIVER_NAME);

    info.type = FS_TYPE_FILE;
    exercise_type(&info, &ext3, "file");
    info.type = FS_TYPE_DIR;
    exercise_type(&info, &ext3, "directory");
    printf("UNLINK_COMMIT_GUARD driver=%s PASS cases=8\n", DRIVER_NAME);
    return 0;
}

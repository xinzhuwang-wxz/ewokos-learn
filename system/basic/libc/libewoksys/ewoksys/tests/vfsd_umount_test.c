#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../../sys/vfsd/mount.c"

pthread_rwlock_t _vfs_lock;
vfs_node_t* _vfs_root;
map_t _nodes_hash;
proc_fds_t* _proc_fds_table;
uint32_t _max_proc_table_num;
driver_async_worker_t _driver_async_worker;

static vfs_node_t father;
static vfs_node_t org;
static vfs_node_t mounted;
static int caller_uid;
static int delete_calls;

uint32_t vfs_get_node_id(vfs_node_t* node) {
    return node == NULL ? 0 : node->node_id;
}

vfs_node_t* vfs_get_node_by_id(uint32_t node_id) {
    if(node_id == father.node_id)
        return &father;
    if(node_id == org.node_id)
        return &org;
    if(node_id == mounted.node_id)
        return &mounted;
    return NULL;
}

int32_t vfs_add_node(int32_t pid, vfs_node_t* parent, vfs_node_t* node) {
    (void)pid;
    node->father = parent;
    return 0;
}

void vfs_remove(int32_t pid, vfs_node_t* node) {
    (void)pid;
    node->father = NULL;
}

int32_t vfsd_del_node(vfs_node_t* node) {
    (void)node;
    delete_calls++;
    return 0;
}

int proc_info(int pid, procinfo_t* info) {
    (void)pid;
    memset(info, 0, sizeof(*info));
    info->uid = caller_uid;
    return 0;
}

static void check(int condition, const char* case_name, const char* check_name) {
    if(!condition) {
        fprintf(stderr, "UMOUNT113_VFSD_FAIL case=%s check=%s\n", case_name, check_name);
        exit(1);
    }
}

static void reset_mount(void) {
    memset(&father, 0, sizeof(father));
    memset(&org, 0, sizeof(org));
    memset(&mounted, 0, sizeof(mounted));
    memset(_vfs_mounts, 0, sizeof(_vfs_mounts));
    father.node_id = 1;
    father.mount_id = -1;
    org.node_id = 2;
    org.mount_id = -1;
    mounted.node_id = 41;
    mounted.mount_id = 0;
    mounted.father = &father;
    _vfs_root = &father;
    _vfs_mounts[0].pid = 55;
    _vfs_mounts[0].org_node = org.node_id;
    _vfs_mount_node[0] = mounted.node_id;
    caller_uid = 100;
    delete_calls = 0;
}

static void busy_close_retry_case(void) {
    const char* case_name = "vfsd-busy-close-retry";
    reset_mount();
    mounted.refs = 1;
    int ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s stage=busy ret=%d pending=%d mounted=%d\n",
            case_name, ret, mounted.pending_umount, mounted.mount_id == 0);
    check(ret == EBUSY, case_name, "busy is explicit");
    check(mounted.pending_umount == 1 && mounted.mount_id == 0, case_name, "busy mount is pending");

    mounted.refs = 0;
    vfs_try_finish_umount(&mounted);
    check(mounted.mount_id == -1 && _vfs_mounts[0].org_node == 0,
            case_name, "last close finishes pending detach");
    ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s stage=retry ret=%d pending=%d mounted=%d\n",
            case_name, ret, mounted.pending_umount, mounted.mount_id == 0);
    check(ret == 0, case_name, "already detached retry is idempotent");
    printf("UMOUNT113_VFSD_CASE_PASS case=%s\n", case_name);
}

static void permission_retry_case(void) {
    const char* case_name = "vfsd-permission-retry";
    reset_mount();
    int ret = vfsd_umount(77, &mounted);
    printf("OBSERVE case=%s stage=denied ret=%d mounted=%d\n",
            case_name, ret, mounted.mount_id == 0);
    check(ret == EPERM, case_name, "unauthorized detach is explicit");
    check(mounted.mount_id == 0 && mounted.pending_umount == 0,
            case_name, "denied detach does not change state");

    ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s stage=owner-retry ret=%d mounted=%d\n",
            case_name, ret, mounted.mount_id == 0);
    check(ret == 0 && mounted.mount_id == -1, case_name, "owner retry detaches");
    printf("UMOUNT113_VFSD_CASE_PASS case=%s\n", case_name);
}

static void missing_org_retry_case(void) {
    const char* case_name = "vfsd-missing-org-retry";
    reset_mount();
    _vfs_mounts[0].org_node = 999;
    int ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s stage=missing ret=%d mounted=%d\n",
            case_name, ret, mounted.mount_id == 0);
    check(ret == ENOENT, case_name, "missing covered node is explicit");
    check(mounted.mount_id == 0 && _vfs_mounts[0].org_node == 999,
            case_name, "failed detach retains mount state");

    _vfs_mounts[0].org_node = org.node_id;
    ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s stage=retry ret=%d mounted=%d\n",
            case_name, ret, mounted.mount_id == 0);
    check(ret == 0 && mounted.mount_id == -1, case_name, "restored namespace retry detaches");
    printf("UMOUNT113_VFSD_CASE_PASS case=%s\n", case_name);
}

static void normal_case(void) {
    const char* case_name = "vfsd-normal-detach";
    reset_mount();
    int ret = vfsd_umount(55, &mounted);
    printf("OBSERVE case=%s ret=%d mounted=%d delete=%d\n",
            case_name, ret, mounted.mount_id == 0, delete_calls);
    check(ret == 0 && mounted.mount_id == -1, case_name, "normal detach succeeds");
    check(_vfs_mounts[0].org_node == 0 && _vfs_mount_node[0] == 0,
            case_name, "mount slot is released");
    check(delete_calls == 1, case_name, "covered placeholder cleanup runs once");
    check(vfsd_umount(55, NULL) == ENOENT, case_name, "missing mounted node is explicit");
    printf("UMOUNT113_VFSD_CASE_PASS case=%s\n", case_name);
}

int main(void) {
    busy_close_retry_case();
    permission_retry_case();
    missing_org_retry_case();
    normal_case();
    puts("UMOUNT113_VFSD_HOST_PASS cases=4");
    return 0;
}

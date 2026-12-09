#include "vfsd.h"
#include <sys/stat.h>

typedef struct {
    int used;
    char path[FS_FULL_NAME_MAX + 1];
    uint32_t node;
    uint64_t size;
    uint8_t digest[32];
    int32_t owner_pid;
} cache_identity_slot;

static cache_identity_slot cache_slots[4];

static int cache_unlink_parent(const char* path, char* parent, size_t parent_size,
        const char** name) {
    const char* slash;
    size_t len;

    if(path == NULL || path[0] != '/' || path[1] == 0)
        return -1;
    for(len = 0; len <= FS_FULL_NAME_MAX && path[len] != 0; len++) { }
    if(len == 0 || len > FS_FULL_NAME_MAX || path[len - 1] == '/')
        return -1;
    slash = strrchr(path, '/');
    if(slash == NULL || slash[1] == 0)
        return -1;
    *name = slash + 1;
    if(strcmp(*name, ".") == 0 || strcmp(*name, "..") == 0 ||
            strlen(*name) >= FS_NODE_NAME_MAX)
        return -1;
    if(slash == path) {
        if(parent_size < 2)
            return -1;
        strcpy(parent, "/");
        return 0;
    }
    if((size_t)(slash - path) >= parent_size)
        return -1;
    memcpy(parent, path, (size_t)(slash - path));
    parent[slash - path] = 0;
    return 0;
}

static int cache_access(int32_t pid, vfs_node_t* parent, vfs_node_t* node) {
    procinfo_t proc;
    if(get_mount_pid(node) == vfs_fd_owner_pid(pid))
        return 0;
    if(proc_info(pid, &proc) != 0)
        return EPERM;
    if(vfsd_check_access(pid, &parent->fsinfo, W_OK) != 0 ||
            vfsd_check_access(pid, &parent->fsinfo, X_OK) != 0)
        return EPERM;
    if((parent->fsinfo.stat.mode & S_ISVTX) != 0 && proc.uid > 0 &&
            proc.uid != parent->fsinfo.stat.uid &&
            proc.uid != node->fsinfo.stat.uid)
        return EPERM;
    return 0;
}

static int cache_resolve(int32_t pid, const char* path, uint32_t expected_node,
        vfs_node_t** node_out, vfs_node_t** parent_out) {
    char parent_path[FS_FULL_NAME_MAX + 1];
    const char* name;
    uint32_t parent_id = 0, node_id = 0;
    int res;

    if(expected_node == 0)
        return ESTALE;
    if(cache_unlink_parent(path, parent_path, sizeof(parent_path), &name) != 0)
        return EINVAL;
    if(!vfs_resolve_path(path, &node_id) || node_id == 0 ||
            !vfs_resolve_path(parent_path, &parent_id) || parent_id == 0)
        return ENOENT;
    if(node_id != expected_node)
        return ESTALE;
    pthread_rwlock_wrlock(&_vfs_lock);
    vfs_node_t* node = vfs_get_node_by_id(node_id);
    vfs_node_t* parent = vfs_get_node_by_id(parent_id);
    if(node == NULL || parent == NULL || node->father != parent ||
            strcmp(node->fsinfo.name, name) != 0) {
        res = ESTALE;
        goto out;
    }
    if(!FS_IS_TYPE(node->fsinfo.type, FS_TYPE_FILE) || !vfsd_is_ramfs(node)) {
        res = ENOSYS;
        goto out;
    }
    res = cache_access(pid, parent, node);
    if(res == 0) {
        *node_out = node;
        *parent_out = parent;
        return 0;
    }

out:
    pthread_rwlock_unlock(&_vfs_lock);
    return res;
}

int32_t vfsd_cache_register(int32_t pid, const char* path, uint32_t node,
        uint64_t size, const uint8_t* digest) {
    vfs_node_t* file_node;
    vfs_node_t* parent;
    uint32_t i, free_slot = 4;
    int32_t res = cache_resolve(pid, path, node, &file_node, &parent);
    (void)parent;
    if(res != 0)
        return res;

    for(i = 0; i < 4; i++) {
        if(cache_slots[i].used && strcmp(cache_slots[i].path, path) == 0) {
            if(cache_slots[i].node == node && cache_slots[i].size == size &&
                    memcmp(cache_slots[i].digest, digest, 32) == 0)
                res = 0;
            else
                res = EEXIST;
            goto out;
        }
        if(!cache_slots[i].used && free_slot == 4)
            free_slot = i;
    }
    if(free_slot == 4) {
        res = ENOSPC;
        goto out;
    }
    cache_slots[free_slot].used = 1;
    strcpy(cache_slots[free_slot].path, path);
    cache_slots[free_slot].node = node;
    cache_slots[free_slot].size = size;
    memcpy(cache_slots[free_slot].digest, digest, 32);
    cache_slots[free_slot].owner_pid = pid;
    res = 0;

out:
    pthread_rwlock_unlock(&_vfs_lock);
    return res;
}

int32_t vfsd_cache_forget(int32_t pid, const char* path, uint32_t node) {
    uint32_t i;
    size_t len;
    if(path == NULL)
        return EINVAL;
    for(len = 0; len <= FS_FULL_NAME_MAX && path[len] != 0; len++) { }
    if(len > FS_FULL_NAME_MAX)
        return EINVAL;
    pthread_rwlock_wrlock(&_vfs_lock);
    for(i = 0; i < 4; i++) {
        if(cache_slots[i].used && cache_slots[i].node == node &&
                strcmp(cache_slots[i].path, path) == 0) {
            if(cache_slots[i].owner_pid != pid) {
                pthread_rwlock_unlock(&_vfs_lock);
                return EPERM;
            }
            cache_slots[i].used = 0;
        }
    }
    pthread_rwlock_unlock(&_vfs_lock);
    return 0;
}

int32_t vfsd_cache_unlink(int32_t pid, const char* path, uint32_t expected_node,
        uint64_t size, const uint8_t* digest) {
    vfs_node_t* node;
    vfs_node_t* parent;
    uint32_t i;
    int32_t res = cache_resolve(pid, path, expected_node, &node, &parent);
    if(res != 0)
        return res;

    for(i = 0; i < 4; i++) {
        if(cache_slots[i].used && strcmp(cache_slots[i].path, path) == 0)
            break;
    }
    if(i == 4 || cache_slots[i].node != expected_node ||
            cache_slots[i].size != size ||
            memcmp(cache_slots[i].digest, digest, 32) != 0) {
        res = ESTALE;
        goto out;
    }
    if(node->refs != 0) {
        res = EBUSY;
        goto out;
    }
    res = vfsd_del_node(node) == 0 ? 0 : EBUSY;
    if(res == 0)
        cache_slots[i].used = 0;

out:
    pthread_rwlock_unlock(&_vfs_lock);
    return res;
}

void do_vfs_cache_register(int32_t pid, proto_t* in, proto_t* out) {
    const char* path = proto_read_str(in);
    uint32_t node = (uint32_t)proto_read_int(in);
    uint64_t size = (uint64_t)proto_read_int64(in);
    uint8_t digest[32];
    if(proto_read_to(in, digest, sizeof(digest)) != (int32_t)sizeof(digest)) {
        PF->addi(out, EINVAL);
        return;
    }
    PF->addi(out, vfsd_cache_register(pid, path, node, size, digest));
}

void do_vfs_cache_forget(int32_t pid, proto_t* in, proto_t* out) {
    const char* path = proto_read_str(in);
    uint32_t node = (uint32_t)proto_read_int(in);
    PF->addi(out, vfsd_cache_forget(pid, path, node));
}

void do_vfs_cache_unlink(int32_t pid, proto_t* in, proto_t* out) {
    (void)pid;
    const char* path = proto_read_str(in);
    uint32_t expected_node = (uint32_t)proto_read_int(in);
    uint64_t size = (uint64_t)proto_read_int64(in);
    int32_t owner_pid = proto_read_int(in);
    uint8_t digest[32];
    (void)owner_pid; /* informational only; never an authorization input */
    if(proto_read_to(in, digest, sizeof(digest)) != (int32_t)sizeof(digest)) {
        PF->addi(out, EINVAL);
        return;
    }
    PF->addi(out, vfsd_cache_unlink(pid, path, expected_node, size, digest));
}

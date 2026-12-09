#include "vfsd.h"
#include <sys/stat.h>

static int split_parent(const char* path, char* parent, size_t parent_size,
        const char** name) {
    const char* slash;
    size_t len;

    if(path == NULL || path[0] != '/' || path[1] == 0)
        return -1;
    len = strlen(path);
    if(len == 0 || path[len - 1] == '/')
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

static int sticky_publish_allowed(const procinfo_t* proc, vfs_node_t* parent,
        vfs_node_t* source) {
    return (parent->fsinfo.stat.mode & S_ISVTX) == 0 || proc->uid <= 0 ||
            proc->uid == parent->fsinfo.stat.uid ||
            proc->uid == source->fsinfo.stat.uid ? 0 : -1;
}

int32_t vfsd_cache_publish(int32_t pid, const char* oldpath, const char* newpath) {
    char old_parent_path[FS_FULL_NAME_MAX + 1];
    char new_parent_path[FS_FULL_NAME_MAX + 1];
    const char* old_name;
    const char* new_name;
    uint32_t old_parent_id = 0, new_parent_id = 0;
    uint32_t source_id = 0, dest_id = 0;
    procinfo_t proc;
    int32_t res = 0;

    if(split_parent(oldpath, old_parent_path, sizeof(old_parent_path), &old_name) != 0 ||
            split_parent(newpath, new_parent_path, sizeof(new_parent_path), &new_name) != 0)
        return ENOSYS;
    if(!vfs_resolve_path(oldpath, &source_id) || source_id == 0 ||
            !vfs_resolve_path(old_parent_path, &old_parent_id) || old_parent_id == 0)
        return ENOENT;
    if(!vfs_resolve_path(newpath, &dest_id) ||
            !vfs_resolve_path(new_parent_path, &new_parent_id) || new_parent_id == 0)
        return ENOENT;
    if(dest_id != 0)
        return EEXIST;
    if(old_parent_id != new_parent_id)
        return ENOSYS;
    if(proc_info(pid, &proc) != 0)
        return EPERM;

    pthread_rwlock_wrlock(&_vfs_lock);
    vfs_node_t* source = vfs_get_node_by_id(source_id);
    vfs_node_t* parent = vfs_get_node_by_id(old_parent_id);
    if(source == NULL || parent == NULL || source->father != parent ||
            strcmp(source->fsinfo.name, old_name) != 0) {
        res = ENOENT;
        goto out;
    }
    if(!FS_IS_TYPE(source->fsinfo.type, FS_TYPE_FILE) || !vfsd_is_ramfs(source)) {
        res = ENOSYS;
        goto out;
    }
    if(vfsd_check_access(pid, &parent->fsinfo, W_OK) != 0 ||
            vfsd_check_access(pid, &parent->fsinfo, X_OK) != 0 ||
            sticky_publish_allowed(&proc, parent, source) != 0) {
        res = EPERM;
        goto out;
    }
    if(vfs_find_kid_raw(parent, new_name) != NULL) {
        res = EEXIST;
        goto out;
    }
    strcpy(source->fsinfo.name, new_name);

out:
    pthread_rwlock_unlock(&_vfs_lock);
    return res;
}

void do_vfs_cache_publish(int32_t pid, proto_t* in, proto_t* out) {
    const char* oldpath = proto_read_str(in);
    const char* newpath = proto_read_str(in);
    PF->addi(out, vfsd_cache_publish(pid, oldpath, newpath));
}

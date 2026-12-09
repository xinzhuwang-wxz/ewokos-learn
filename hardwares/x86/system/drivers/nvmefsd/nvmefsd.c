#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <ewoksys/vfs.h>
#include <ewoksys/vdevice.h>
#include <ewoksys/klog.h>
#include <sd/sd.h>
#include <ext3/ext3fs.h>
#include <bsp/bsp_nvme.h>
#if defined(EXT3_CRASH_TEST) || defined(EXT2_CRASH_TEST)
#include <unistd.h>
#endif

#define NVME_FS_BUFFER_SIZE (64 * 1024 * 1024)

#ifdef EXT3_CRASH_TEST
static uint32_t crash_phase;

void ext3_crash_test_hook(uint32_t phase) {
    if(phase == 0 || phase != crash_phase)
        return;
    klog("EXT3_CRASH_READY phase=%u\n", phase);
    for(;;)
        usleep(1000000);
}

static void ext3_crash_arm(const char *name) {
    const char prefix[] = "crash-arm-";
    if(strlen(name) == sizeof(prefix) &&
            memcmp(name, prefix, sizeof(prefix) - 1) == 0 &&
            name[sizeof(prefix) - 1] >= '1' &&
            name[sizeof(prefix) - 1] <= '8') {
        crash_phase = (uint32_t)(name[sizeof(prefix) - 1] - '0');
        klog("EXT3_CRASH_ARMED phase=%u\n", crash_phase);
    }
}
#endif

static int32_t nvme_read_blocks(int32_t block, void *buf, uint32_t count) {
    return sd_read_blocks(block, buf, count);
}

static int32_t nvme_write_blocks(int32_t block, const void *buf, uint32_t count) {
    return sd_write_blocks(block, buf, count);
}

#ifdef EXT3_CRASH_TEST
static int32_t nvme_write_block_logged(int32_t block, const void *buf) {
    int32_t ret = sd_write(block, buf);
    klog("EXT3_CRASH_DISK_WRITE block=%d count=1 ret=%d\n", block, ret);
    return ret;
}

static int32_t nvme_write_blocks_logged(int32_t block, const void *buf, uint32_t count) {
    int32_t ret = nvme_write_blocks(block, buf, count);
    klog("EXT3_CRASH_DISK_WRITE block=%d count=%u ret=%d\n", block, count, ret);
    return ret;
}

static int32_t nvme_flush_logged(void) {
    int32_t ret = sd_flush();
    klog("EXT3_CRASH_DISK_FLUSH ret=%d\n", ret);
    return ret;
}
#endif

#ifdef EXT2_CRASH_TEST
static uint32_t ext2_crash_phase;
static int ext2_crash_armed;
static int ext2_crash_data_seen;
static int ext2_crash_meta_seen;
static int ext2_crash_stopped;

static void ext2_crash_ready(uint32_t phase) {
    if(ext2_crash_stopped || phase == 0 || phase != ext2_crash_phase)
        return;
    ext2_crash_stopped = 1;
    klog("EXT2_CRASH_READY phase=%u\n", phase);
    for(;;)
        usleep(1000000);
}

static int ext2_crash_is_data(const void *buf) {
    static const char payload[] = "EXT2CRASH_NEW_PAYLOAD_107";
    static const char recovered[] = "EXT2CRASH_RECOVERED_PAYLOAD_107";
    static const char postrepair[] = "EXT2CRASH_POSTREPAIR_PAYLOAD_107";
    if(memcmp(buf, payload, sizeof(payload) - 1) == 0)
        return 1;
    if(ext2_crash_armed)
        return 0;
    return memcmp(buf, recovered, sizeof(recovered) - 1) == 0 ||
            memcmp(buf, postrepair, sizeof(postrepair) - 1) == 0;
}

static void ext2_crash_window_failed(void) {
    klog("EXT2CRASH_WINDOW_FAILED reason=metadata-before-data\n");
    for(;;)
        usleep(1000000);
}

static void ext2_crash_before_write(const void *buf) {
    if(!ext2_crash_armed || ext2_crash_stopped)
        return;
    if(ext2_crash_is_data(buf)) {
        if(!ext2_crash_data_seen)
            ext2_crash_ready(1);
    }
    else if(!ext2_crash_data_seen)
        ext2_crash_window_failed();
    else if(!ext2_crash_meta_seen)
        ext2_crash_ready(3);
}

static void ext2_crash_after_write(const void *buf, int32_t ret) {
    if(!ext2_crash_armed || ext2_crash_stopped || ret != 0)
        return;
    if(ext2_crash_is_data(buf)) {
        if(!ext2_crash_data_seen) {
            ext2_crash_data_seen = 1;
            ext2_crash_ready(2);
        }
    }
    else if(!ext2_crash_meta_seen) {
        ext2_crash_meta_seen = 1;
        ext2_crash_ready(4);
    }
}

static void ext2_crash_arm(const char *name) {
    const char prefix[] = "ext2crash-arm-";
    if(strlen(name) == sizeof(prefix) &&
            memcmp(name, prefix, sizeof(prefix) - 1) == 0 &&
            name[sizeof(prefix) - 1] >= '1' &&
            name[sizeof(prefix) - 1] <= '6') {
        ext2_crash_phase = (uint32_t)(name[sizeof(prefix) - 1] - '0');
        ext2_crash_armed = 1;
        ext2_crash_data_seen = 0;
        ext2_crash_meta_seen = 0;
        ext2_crash_stopped = 0;
        klog("EXT2_CRASH_ARMED phase=%u\n", ext2_crash_phase);
    }
}

static int32_t ext2_nvme_write_block_logged(int32_t block, const void *buf) {
    int data = ext2_crash_is_data(buf);
    ext2_crash_before_write(buf);
    int32_t ret = sd_write(block, buf);
    klog("EXT2_CRASH_DISK_WRITE block=%d count=1 kind=%s ret=%d\n",
            block, data ? "data" : "meta", ret);
    ext2_crash_after_write(buf, ret);
    return ret;
}

static int32_t ext2_nvme_write_blocks_logged(int32_t block, const void *buf, uint32_t count) {
    int data = count > 0 && ext2_crash_is_data(buf);
    if(count > 0)
        ext2_crash_before_write(buf);
    int32_t ret = nvme_write_blocks(block, buf, count);
    klog("EXT2_CRASH_DISK_WRITE block=%d count=%u kind=%s ret=%d\n",
            block, count, data ? "data" : "meta", ret);
    if(count > 0)
        ext2_crash_after_write(buf, ret);
    return ret;
}

static int32_t ext2_nvme_flush_logged(void) {
    if(ext2_crash_armed && ext2_crash_data_seen)
        ext2_crash_ready(5);
    int32_t ret = sd_flush();
    klog("EXT2_CRASH_DISK_FLUSH ret=%d\n", ret);
    if(ext2_crash_armed && ext2_crash_data_seen && ret == 0)
        ext2_crash_ready(6);
    return ret;
}
#endif

static uint32_t dir_block_count(ext3_t *ext3, const EXT3_INODE *inode) {
    uint32_t block_size = ext3_block_size(ext3);
    if(inode->i_size == 0)
        return 0;
    return (inode->i_size + block_size - 1) / block_size;
}

static int dirent_name_equals(const EXT3_DIR_T *entry, const char *name) {
    size_t len = strlen(name);
    return entry->name_len == len && memcmp(entry->name, name, len) == 0;
}

static int dirent_type(const EXT3_DIR_T *entry, const EXT3_INODE *inode) {
    if(entry->file_type == EXT3_FT_DIR ||
            (inode->i_mode & 0xf000) == EXT3_S_IFDIR)
        return FS_TYPE_DIR;
    if(entry->file_type == EXT3_FT_FILE ||
            (inode->i_mode & 0xf000) == EXT3_S_IFREG)
        return FS_TYPE_FILE;
    return FS_TYPE_UNKNOWN;
}

static void inode_to_stat(node_stat_t *stat, const EXT3_INODE *inode) {
    stat->atime = inode->i_atime;
    stat->ctime = inode->i_ctime;
    stat->mtime = inode->i_mtime;
    stat->gid = inode->i_gid;
    stat->uid = inode->i_uid;
    stat->links_count = inode->i_links_count;
    stat->mode = inode->i_mode;
    stat->size = ext3_inode_file_size(inode);
}

static void stat_to_inode(const node_stat_t *stat, EXT3_INODE *inode) {
    inode->i_atime = stat->atime;
    inode->i_ctime = stat->ctime;
    inode->i_mtime = stat->mtime;
    inode->i_gid = stat->gid;
    inode->i_uid = stat->uid;
    inode->i_links_count = stat->links_count;
    /* chmod must preserve the on-disk directory/regular-file type bits. */
    inode->i_mode = (inode->i_mode & 0xf000) | (stat->mode & 0x0fff);
    ext3_inode_set_file_size(inode, stat->size);
}

static int append_dirent(ext3_t *ext3, const EXT3_DIR_T *entry,
        fsinfo_t **infos, uint32_t *count, uint32_t *capacity) {
    EXT3_INODE inode;
    int type;
    uint32_t name_len;

    if(entry->inode == 0 || dirent_name_equals(entry, ".") ||
            dirent_name_equals(entry, ".."))
        return 0;
    if(ext3_node_by_ino(ext3, entry->inode, &inode) != 0)
        return 0;
    type = dirent_type(entry, &inode);
    if(type != FS_TYPE_DIR && type != FS_TYPE_FILE)
        return 0;

    if(*count == *capacity) {
        uint32_t new_capacity = *capacity == 0 ? 16 : *capacity * 2;
        fsinfo_t *new_infos = realloc(*infos,
                sizeof(fsinfo_t) * new_capacity);
        if(new_infos == NULL)
            return -1;
        *infos = new_infos;
        *capacity = new_capacity;
    }

    fsinfo_t *info = &(*infos)[*count];
    memset(info, 0, sizeof(*info));
    name_len = entry->name_len;
    if(name_len >= FS_NODE_NAME_MAX)
        name_len = FS_NODE_NAME_MAX - 1;
    memcpy(info->name, entry->name, name_len);
    info->name[name_len] = 0;
    info->type = type;
    info->data = entry->inode;
    inode_to_stat(&info->stat, &inode);
    (*count)++;
    return 0;
}

static fsinfo_t *list_directory(ext3_t *ext3, const EXT3_INODE *dir,
        uint32_t *count) {
    uint32_t block_size = ext3_block_size(ext3);
    uint32_t blocks = dir_block_count(ext3, dir);
    uint32_t capacity = 0;
    fsinfo_t *infos = NULL;
    char buf[EXT3_MAX_BLOCK_SIZE];

    *count = 0;
    for(uint32_t lbk = 0; lbk < blocks; lbk++) {
        int32_t read_size;
        uint32_t offset = 0;

        memset(buf, 0, sizeof(buf));
        read_size = ext3_read_block(ext3, (EXT3_INODE *)dir, buf,
                (int32_t)block_size, (off_t)(lbk * block_size));
        if(read_size <= 0)
            continue;

        while(offset + 8 <= block_size) {
            EXT3_DIR_T *entry = (EXT3_DIR_T *)(buf + offset);
            uint32_t min_rec_len;

            if(entry->name_len == 0 || entry->rec_len < 12 ||
                    offset + entry->rec_len > block_size)
                break;
            min_rec_len = 4 * ((8 + entry->name_len + 3) / 4);
            if(entry->rec_len < min_rec_len)
                break;
            if(append_dirent(ext3, entry, &infos, count, &capacity) != 0) {
                free(infos);
                *count = 0;
                return NULL;
            }
            offset += entry->rec_len;
        }
    }
    /* empty directory: non-NULL buffer with *count == 0 (NULL = failure,
     * see vdevice.h) */
    if(infos == NULL)
        infos = malloc(sizeof(fsinfo_t));
    return infos;
}

static int nvmeext3_mount(vdevice_t *dev, fsinfo_t *info, void *p) {
    (void)dev;
    ext3_t *ext3 = (ext3_t *)p;
    EXT3_INODE root;
    uint32_t count;
    fsinfo_t *kids;

    if(ext3_node_by_fname(ext3, "/", &root) != 0)
        return -1;
    info->data = 2;
    inode_to_stat(&info->stat, &root);
    kids = list_directory(ext3, &root, &count);
    if(kids == NULL && count != 0)
        return -1;

    for(uint32_t offset = 0; offset < count; offset += 64) {
        uint32_t n = count - offset;
        if(n > 64)
            n = 64;
        if(vfs_new_nodes(&kids[offset], n, info->node) != 0) {
            for(uint32_t i = 0; i < n; i++)
                vfs_new_node(&kids[offset + i], info->node, false, false);
        }
    }
    free(kids);
    info->state |= FS_STATE_KIDS_LOADED;
    return 0;
}

static int nvmeext3_create(vdevice_t *dev, int pid, fsinfo_t *parent,
        fsinfo_t *info, void *p) {
    (void)dev;
    (void)pid;
    ext3_t *ext3 = (ext3_t *)p;
    int32_t parent_ino = parent->data == 0 ? 2 : (int32_t)parent->data;
    EXT3_INODE parent_inode;
    int ino;

    if(ext3_node_by_ino(ext3, parent_ino, &parent_inode) != 0)
        return -1;
    if(FS_IS_TYPE(info->type, FS_TYPE_DIR)) {
        info->stat.size = ext3_block_size(ext3);
        ino = ext3_create_dir(ext3, parent_ino, &parent_inode, info->name,
                info->stat.uid, info->stat.gid, info->stat.mode);
    }
    else {
        info->stat.size = 0;
        ino = ext3_create_file(ext3, parent_ino, &parent_inode, info->name,
                info->stat.uid, info->stat.gid, info->stat.mode);
    }
    if(ino < 0)
        return -1;
    /* journal the new dirent + inode + bitmap updates now: a crash before
     * the next commit must not lose the just-created entry */
    if(ext3_commit(ext3) != 0)
        return -1;
    info->data = (uint32_t)ino;
    if(FS_IS_TYPE(info->type, FS_TYPE_DIR))
        info->state |= FS_STATE_KIDS_LOADED;
    return 0;
}

static int nvmeext3_open(vdevice_t *dev, int fd, int from_pid,
        fsinfo_t *info, int oflag, void *p) {
    (void)dev;
    (void)fd;
    (void)from_pid;
    if((oflag & O_TRUNC) == 0)
        return 0;

    ext3_t *ext3 = (ext3_t *)p;
    EXT3_INODE inode;
    if(info->data == 0 || ext3_node_by_ino(ext3, info->data, &inode) != 0)
        return -1;
    if(ext3_truncate(ext3, info->data, &inode) != 0)
        return -1;
    /* the truncated state (freed blocks, zeroed size) must be journaled
     * before the file is handed out again */
    if(ext3_commit(ext3) != 0)
        return -1;
    inode_to_stat(&info->stat, &inode);
    return 0;
}

static int nvmeext3_stat(vdevice_t *dev, int from_pid, fsinfo_t *info,
        node_stat_t *stat, void *p) {
    (void)dev;
    (void)from_pid;
    ext3_t *ext3 = (ext3_t *)p;
    uint32_t ino = info->data == 0 ? 2 : info->data;
    EXT3_INODE inode;

    if(ext3_node_by_ino(ext3, ino, &inode) != 0)
        return -1;
    inode_to_stat(stat, &inode);
    return 0;
}

static int nvmeext3_set(vdevice_t *dev, int from_pid, fsinfo_t *info, void *p) {
    (void)dev;
    (void)from_pid;
    ext3_t *ext3 = (ext3_t *)p;
    EXT3_INODE inode;

    if(info->data == 0 || ext3_node_by_ino(ext3, info->data, &inode) != 0)
        return -1;
    stat_to_inode(&info->stat, &inode);
    if(ext3_put_node(ext3, info->data, &inode) != 0)
        return -1;
    return ext3_commit(ext3) == 0 ? 0 : -1;
}

static int nvmeext3_get(vdevice_t *dev, int from_pid, const char *fname,
        fsinfo_t *info, void *p) {
    (void)dev;
    (void)from_pid;
    ext3_t *ext3 = (ext3_t *)p;
    EXT3_DIR_T entry;
    EXT3_INODE inode;
    uint32_t ino = ext3_ino_by_fname(ext3, fname, &entry);
    uint32_t name_len;

    if(ino == 0 || ext3_node_by_ino(ext3, ino, &inode) != 0)
        return -1;
    memset(info, 0, sizeof(*info));
    name_len = entry.name_len;
    if(name_len >= FS_NODE_NAME_MAX)
        name_len = FS_NODE_NAME_MAX - 1;
    memcpy(info->name, entry.name, name_len);
    info->name[name_len] = 0;
    info->type = dirent_type(&entry, &inode);
    info->data = ino;
    inode_to_stat(&info->stat, &inode);
    return 0;
}

static fsinfo_t *nvmeext3_kids(vdevice_t *dev, fsinfo_t *info,
        uint32_t *count, void *p) {
    (void)dev;
    *count = 0;
    if(!FS_IS_TYPE(info->type, FS_TYPE_DIR))
        return NULL;

    ext3_t *ext3 = (ext3_t *)p;
    uint32_t ino = info->data == 0 ? 2 : info->data;
    EXT3_INODE inode;
    if(ext3_node_by_ino(ext3, ino, &inode) != 0)
        return NULL;
    return list_directory(ext3, &inode, count);
}

static int nvmeext3_read(vdevice_t *dev, int fd, int from_pid,
        fsinfo_t *info, void *buf, int size, off_t offset, void *p) {
    (void)dev;
    (void)fd;
    (void)from_pid;
    ext3_t *ext3 = (ext3_t *)p;
    uint32_t ino = info->data == 0 ? 2 : info->data;
    EXT3_INODE inode;
    uint64_t fsize;

    if(size < 0 || offset < 0 || ext3_node_by_ino(ext3, ino, &inode) != 0)
        return -1;
    fsize = ext3_inode_file_size(&inode);
    if((uint64_t)offset >= fsize)
        return 0;
    if((uint64_t)size > fsize - (uint64_t)offset)
        size = (int)(fsize - (uint64_t)offset);
    return size == 0 ? 0 : ext3_read(ext3, &inode, buf, size, offset);
}

static int nvmeext3_write(vdevice_t *dev, int fd, int from_pid,
        fsinfo_t *info, const void *buf, int size, off_t offset, void *p) {
    (void)dev;
    (void)fd;
    (void)from_pid;
    ext3_t *ext3 = (ext3_t *)p;
    EXT3_INODE inode;
    int written;

    if(info->data == 0 || size < 0 || offset < 0 ||
            ext3_node_by_ino(ext3, info->data, &inode) != 0)
        return -1;
    /* ordered mode: file data reaches the device before the metadata that
     * references it. This driver is single-task and registers no close
     * handler, so commit here to make the inode + indirect/bitmap updates
     * durable. fsync separately supplies the ext2 device barrier; ext3
     * journal commits already contain their own barriers. */
    written = ext3_write(ext3, &inode, buf, size, offset);
    if(written >= 0) {
        inode_to_stat(&info->stat, &inode);
        if(ext3_put_node(ext3, info->data, &inode) != 0)
            return -1;
        if(ext3_commit(ext3) != 0)
            return -1;
    }
#ifdef EXT3_CRASH_TEST
    if(written > 0)
        ext3_crash_arm(info->name);
#endif
#ifdef EXT2_CRASH_TEST
    if(written > 0)
        ext2_crash_arm(info->name);
#endif
    return written;
}

static int nvmeext3_flush(vdevice_t *dev, int fd, int from_pid,
        fsinfo_t *info, void *p) {
    (void)dev;
    (void)fd;
    (void)from_pid;
    (void)info;
    ext3_t *ext3 = (ext3_t *)p;
    if(ext3_commit(ext3) != 0)
        return -1;
    if(ext3_has_journal(ext3))
        return 0;
#if defined(EXT2_CRASH_TEST)
    return ext2_nvme_flush_logged();
#elif defined(EXT3_CRASH_TEST)
    return nvme_flush_logged();
#else
    return sd_flush();
#endif
}

static int nvmeext3_unlink(vdevice_t *dev, fsinfo_t *info,
        const char *fname, void *p) {
    (void)dev;
    ext3_t *ext3 = (ext3_t *)p;
    int ret = FS_IS_TYPE(info->type, FS_TYPE_DIR) ?
        ext3_rmdir(ext3, fname) : ext3_unlink(ext3, fname);
    if(ret != 0)
        return -1;
    /* the removal is durable only after the journal commits */
    if(ext3_commit(ext3) != 0)
        return -1;
    return vfs_del_node(info->node);
}

static void nvmefsd_log_fs_info(const ext3_t *ext3) {
    char volume[sizeof(ext3->super.s_volume_name) + 1];
    uint32_t block_size = ext3_block_size(ext3);
    uint64_t nvme_blocks = bsp_nvme_get_block_count();
    uint32_t nvme_block_size = bsp_nvme_get_block_size();
    uint64_t total_mib =
        ((uint64_t)ext3->super.s_blocks_count * block_size) >> 20;
    uint64_t free_mib =
        ((uint64_t)ext3->super.s_free_blocks_count * block_size) >> 20;

    memcpy(volume, ext3->super.s_volume_name,
            sizeof(ext3->super.s_volume_name));
    volume[sizeof(ext3->super.s_volume_name)] = 0;
    for(int i = (int)sizeof(ext3->super.s_volume_name) - 1;
            i >= 0 && (volume[i] == 0 || volume[i] == ' '); i--)
        volume[i] = 0;

    slog("nvmefsd: NVMe blocks=%llu block_size=%u capacity=%llu MiB\n",
        (unsigned long long)nvme_blocks, nvme_block_size,
        (unsigned long long)((nvme_blocks * nvme_block_size) >> 20));
    slog("nvmefsd: %s volume='%s' block_size=%u blocks=%u free=%u "
        "capacity=%llu MiB free=%llu MiB\n",
        ext3_has_journal(ext3) ? "ext3" : "ext2",
        volume[0] != 0 ? volume : "<none>", block_size,
        ext3->super.s_blocks_count, ext3->super.s_free_blocks_count,
        (unsigned long long)total_mib, (unsigned long long)free_mib);
    slog("nvmefsd: inodes=%u free_inodes=%u groups=%d "
        "state=0x%04x revision=%u\n",
        ext3->super.s_inodes_count, ext3->super.s_free_inodes_count,
        ext3->group_num, ext3->super.s_state, ext3->super.s_rev_level);
}

int main(int argc, char **argv) {
    const char *mount_point = argc > 1 ? argv[1] : "/mnt";
    ext3_t ext3;
    vdevice_t dev;
    int ret;

    ret = bsp_nvme_init();
    if(ret != 0) {
        slog("nvmefsd: NVMe init failed (err=%d)\n", ret);
        return ret;
    }
#if defined(EXT2_CRASH_TEST)
    ret = ext3_init_ex2(&ext3, sd_read, nvme_read_blocks, ext2_nvme_write_block_logged,
            ext2_nvme_write_blocks_logged, ext2_nvme_flush_logged, NVME_FS_BUFFER_SIZE);
#elif defined(EXT3_CRASH_TEST)
    ret = ext3_init_ex2(&ext3, sd_read, nvme_read_blocks, nvme_write_block_logged,
            nvme_write_blocks_logged, nvme_flush_logged, NVME_FS_BUFFER_SIZE);
#else
    ret = ext3_init_ex2(&ext3, sd_read, nvme_read_blocks, sd_write,
            nvme_write_blocks, sd_flush, NVME_FS_BUFFER_SIZE);
#endif
    if(ret != 0) {
        if(ret == EXT3_ERR_JOURNAL) {
            slog("nvmefsd: ext3 journal unusable, run e2fsck! (err=%d)\n", ret);
#ifdef EXT3_CRASH_TEST
            klog("EXT3_CRASH_JOURNAL_REJECT ret=%d jbd=%d\n", ret, ext3.journal_error);
#endif
        }
        else
            slog("nvmefsd: no supported ext2/ext3 filesystem (err=%d)\n", ret);
        sd_quit();
        return ret;
    }
    nvmefsd_log_fs_info(&ext3);
#ifdef EXT3_CRASH_TEST
    klog("EXT3_CRASH_MOUNT journal=%u recovered=%u blocks=%u\n",
            ext3_has_journal(&ext3) ? 1U : 0U,
            ext3.recovered_txns, ext3.recovered_blocks);
#endif
#ifdef EXT2_CRASH_TEST
    klog("EXT2_CRASH_MOUNT journal=%u recovered=%u blocks=%u\n",
            ext3_has_journal(&ext3) ? 1U : 0U,
            ext3.recovered_txns, ext3.recovered_blocks);
#endif

    memset(&dev, 0, sizeof(dev));
    strcpy(dev.desc, ext3_has_journal(&ext3) ? "nvmefs(ext3)" : "nvmefs(ext2)");
    dev.mount = nvmeext3_mount;
    dev.read = nvmeext3_read;
    dev.write = nvmeext3_write;
    dev.create = nvmeext3_create;
    dev.open = nvmeext3_open;
    dev.stat = nvmeext3_stat;
    dev.set = nvmeext3_set;
    dev.get = nvmeext3_get;
    dev.kids = nvmeext3_kids;
    dev.flush = nvmeext3_flush;
    dev.unlink = nvmeext3_unlink;
    dev.extra_data = &ext3;

    ret = device_run(&dev, mount_point, FS_TYPE_DIR, 0777, false);
    if(ret != 0)
        slog("nvmefsd: mount at %s failed (err=%d)\n", mount_point, ret);
    ext3_quit(&ext3);
    sd_quit();
    return ret;
}

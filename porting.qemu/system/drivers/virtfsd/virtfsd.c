#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <ewoksys/wait.h>
#include <string.h>
#include <ewoksys/ipc.h>
#include <ewoksys/vfs.h>
#include <ewoksys/vdevice.h>
#include <ewoksys/syscall.h>
#include <ewoksys/klog.h>
#include <ewoksys/mmio.h>
#include <sysinfo.h>
#include <fcntl.h>
#include <stdio.h>
#include <arch/virt/virtfs.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))

#define VIRTFS_DEBUG 0
#if VIRTFS_DEBUG
#define FS_DBG(fmt, ...) slog(fmt, ##__VA_ARGS__)
#else
#define FS_DBG(fmt, ...) \
    do                   \
    {                    \
    } while (0)
#endif

typedef struct{
    uint32_t fid;
    uint32_t pfid;
    uint64_t qid_path;
    char name[FS_NODE_NAME_MAX];
    uint8_t active;
    uint8_t valid;
    uint8_t opened;
    uint8_t published;
}virtfs_node_t;

static virtfs_node_t *nodes = NULL;
static uint32_t virtfs_node_count = 0;
static uint32_t virtfs_node_used = 0;

#define NEW_NODES_BATCH 64
#define VIRTFS_MAX_DIR_ENTRIES 4096
#define VIRTFS_MAX_READDIR_REQUESTS 1024

static int alloc_node(uint32_t pfid, const char *name)
{
    uint32_t fid;
    for(fid = 0; fid < virtfs_node_used; fid++) {
        if(!nodes[fid].active)
            break;
    }
    if(fid == virtfs_node_used) {
        if(virtfs_node_used == virtfs_node_count) {
            uint32_t new_count = virtfs_node_count + NEW_NODES_BATCH;
            if(new_count < virtfs_node_count)
                return -1;
            virtfs_node_t* new_nodes =
                (virtfs_node_t *)realloc(nodes, sizeof(virtfs_node_t) * new_count);
            if(new_nodes == NULL)
                return -1;
            memset(new_nodes + virtfs_node_count, 0,
                    sizeof(virtfs_node_t) * (new_count - virtfs_node_count));
            nodes = new_nodes;
            virtfs_node_count = new_count;
        }
        virtfs_node_used++;
    }

    memset(&nodes[fid], 0, sizeof(virtfs_node_t));
    nodes[fid].fid = fid;
    nodes[fid].pfid = pfid;
    nodes[fid].active = 1;
    if(name != NULL)
        strcpy(nodes[fid].name, name);
    return (int)fid;
}

static void free_node(virtfs_t fs, uint32_t fid, int clunk)
{
    if(fid >= virtfs_node_used || !nodes[fid].active)
        return;
    if(clunk && nodes[fid].valid)
        (void)virtfs_close(fs, 1, fid);
    memset(&nodes[fid], 0, sizeof(virtfs_node_t));
    while(virtfs_node_used > 0 && !nodes[virtfs_node_used - 1].active)
        virtfs_node_used--;
}

static int find_node(uint32_t pfid, const char *name, uint64_t qid_path)
{
    for(uint32_t fid = 0; fid < virtfs_node_used; fid++) {
        if(nodes[fid].active && nodes[fid].valid && nodes[fid].pfid == pfid &&
                strcmp(nodes[fid].name, name) == 0)
            return nodes[fid].qid_path == qid_path ? (int)fid : -2;
    }
    return -1;
}

static int virtfs_ensure_open(virtfs_t fs, uint32_t fid, int oflag)
{
    if(fid >= virtfs_node_used || !nodes[fid].active || !nodes[fid].valid)
        return -1;
    if(nodes[fid].opened)
        return 0;
    int ret = virtfs_open(fs, 1, fid, oflag & 0xFF);
    if(ret == 0)
        nodes[fid].opened = 1;
    return ret;
}

static int virtfs_dirent_is_dots(const struct virtfs_dir_entry *entry)
{
    if(entry->nlen == 1 && entry->name[0] == '.')
        return 1;
    if(entry->nlen == 2 && entry->name[0] == '.' && entry->name[1] == '.')
        return 1;
    return 0;
}

static int virtfs_fill_info(fsinfo_t *info, const struct virtfs_dir_entry *entry,
        uint32_t fid, virtfs_t fs)
{
    virtfs_stat_t stat;

    if(entry->type != VIRTFS_TYPE_DIR && entry->type != VIRTFS_TYPE_FILE)
        return -1;
    if(virtfs_stat(fs, 1, fid, &stat) != 0)
        return -1;

    memset(info, 0, sizeof(fsinfo_t));
    memcpy(info->name, entry->name, entry->nlen);
    info->name[entry->nlen] = '\0';
    info->type = (entry->type == VIRTFS_TYPE_DIR) ? FS_TYPE_DIR : FS_TYPE_FILE;
    info->data = fid;
    info->stat.size = stat.length;
    info->stat.mode = stat.mode | 0444;
    info->stat.atime = stat.atime;
    info->stat.mtime = stat.mtime;
    info->stat.gid = 100;
    info->stat.uid = 100;
    return 0;
}

static void debug_entry(struct virtfs_dir_entry *entry)
{
    FS_DBG("type:%d name:", entry->type, entry->nlen);
    for (int i = 0; i < entry->nlen; i++)
    {
        FS_DBG("%c", entry->name[i]);
    }
    FS_DBG("\n");
}

static void free_unpublished_infos(virtfs_t fs, fsinfo_t *infos, uint32_t count)
{
    for(uint32_t i = 0; i < count; i++) {
        uint32_t fid = (uint32_t)infos[i].data;
        if(fid < virtfs_node_used && nodes[fid].active && !nodes[fid].published)
            free_node(fs, fid, 1);
    }
    free(infos);
}

static fsinfo_t* virtfsd_list_directory(virtfs_t fs, uint32_t fid, uint32_t* num)
{
    char dir[1024];
    char name[FS_NODE_NAME_MAX];
    fsinfo_t* infos = NULL;
    uint32_t count = 0;
    uint32_t requests = 0;
    uint64_t offset = 0;

    *num = 0;
    if(virtfs_ensure_open(fs, fid, O_RDONLY) != 0)
        return NULL;

    while(requests++ < VIRTFS_MAX_READDIR_REQUESTS) {
        int ret = virtfs_readdir(fs, 1, fid, dir, offset, sizeof(dir));
        if(ret < 0)
            goto fail;
        if(ret == 0)
            break;

        int pos = 0;
        uint32_t records = 0;
        uint64_t next_offset = offset;
        while(pos < ret) {
            if(ret - pos < (int)sizeof(struct virtfs_dir_entry))
                goto fail;
            struct virtfs_dir_entry *entry = (struct virtfs_dir_entry *)&dir[pos];
            uint32_t rec_len = sizeof(struct virtfs_dir_entry) + entry->nlen;
            if(entry->nlen == 0 || rec_len > (uint32_t)(ret - pos))
                goto fail;

            pos += (int)rec_len;
            records++;
            next_offset = entry->offset;
            if(virtfs_dirent_is_dots(entry) || entry->nlen >= sizeof(name))
                continue;
            if(entry->type != VIRTFS_TYPE_DIR && entry->type != VIRTFS_TYPE_FILE)
                continue;

            memcpy(name, entry->name, entry->nlen);
            name[entry->nlen] = '\0';
            debug_entry(entry);
            int new_fid = find_node(fid, name, entry->qid_path);
            if(new_fid == -2)
                goto fail;
            if(new_fid < 0) {
                new_fid = alloc_node(fid, name);
                if(new_fid < 0)
                    goto fail;
                if(virtfs_walk(fs, 1, fid, (uint32_t)new_fid, name) != 0) {
                    free_node(fs, (uint32_t)new_fid, 0);
                    goto fail;
                }
                nodes[new_fid].valid = 1;
                nodes[new_fid].qid_path = entry->qid_path;
            }

            fsinfo_t finfo;
            if(virtfs_fill_info(&finfo, entry, (uint32_t)new_fid, fs) != 0) {
                if(!nodes[new_fid].published)
                    free_node(fs, (uint32_t)new_fid, 1);
                goto fail;
            }

            fsinfo_t* new_infos = realloc(infos, sizeof(fsinfo_t) * (count + 1));
            if(new_infos == NULL) {
                if(!nodes[new_fid].published)
                    free_node(fs, (uint32_t)new_fid, 1);
                goto fail;
            }
            infos = new_infos;
            memcpy(&infos[count], &finfo, sizeof(fsinfo_t));
            count++;
            if(count > VIRTFS_MAX_DIR_ENTRIES)
                goto fail;
        }

        if(pos != ret)
            goto fail;
        if(ret < (int)sizeof(dir))
            break;
        if(records == 0 || next_offset == offset)
            goto fail;
        offset = next_offset;
    }
    if(requests > VIRTFS_MAX_READDIR_REQUESTS)
        goto fail;

    for(uint32_t i = 0; i < count; i++)
        nodes[infos[i].data].published = 1;
    if(infos == NULL) {
        infos = (fsinfo_t *)calloc(1, 1);
        if(infos == NULL)
            return NULL;
    }
    *num = count;
    return infos;

fail:
    free_unpublished_infos(fs, infos, count);
    return NULL;
}

static int _mount(vdevice_t *dev, fsinfo_t *info, void *p)
{
    (void)dev;
    virtfs_t fs = (virtfs_t)p;
    int root = alloc_node(0, NULL);
    if(root < 0)
        return -1;
    FS_DBG("fid:%d mount_node:%llu\n", root, (unsigned long long)info->node);
    if(virtfs_attach(fs, 2, root, 0xffffffff, "root", "/") != 0) {
        free_node(fs, (uint32_t)root, 0);
        return -1;
    }
    nodes[root].valid = 1;
    nodes[root].published = 1;
    info->data = (uint32_t)root;
    return 0;
}

static int virtfs_readonly_error(void)
{
    errno = EROFS;
    return -1;
}

static int _create(vdevice_t *dev, int pid, fsinfo_t *info_to, fsinfo_t *info, void *p)
{
    (void)dev;
    (void)pid;
    (void)info_to;
    (void)info;
    (void)p;
    FS_DBG("virtfsd create %s\n", info->name);
    return virtfs_readonly_error();
}

static int _open(vdevice_t *dev, int fd, int from_pid, fsinfo_t *info, int oflag, void *p)
{
    (void)dev;
    (void)fd;
    (void)from_pid;
    FS_DBG("virtfsd open %s %d flag:%08x\n", info->name, info->data, oflag);
    if((oflag & O_ACCMODE) != O_RDONLY || (oflag & (O_CREAT | O_TRUNC | O_APPEND)) != 0)
        return virtfs_readonly_error();
    virtfs_t fs = (virtfs_t)p;
    int ret = virtfs_ensure_open(fs, (uint32_t)info->data, oflag);
    if(ret != 0) {
        errno = EIO;
        return -1;
    }
    return 0;
}

static int _stat(vdevice_t *dev, int from_pid, fsinfo_t *info, node_stat_t *stat, void *p)
{
    (void)dev;
    (void)from_pid;
    FS_DBG("virtfsd stat %s %d\n", info->name, info->data);
    virtfs_t fs = (virtfs_t)p;
    virtfs_stat_t st;
    if (FS_IS_TYPE(info->type, FS_TYPE_DIR))
        return 0;
    if (virtfs_stat(fs, 1, info->data, &st) != 0) {
        errno = EIO;
        return -1;
    }
    stat->size = st.length;
    stat->mode = st.mode | 0444;
    stat->atime = st.atime;
    stat->mtime = st.mtime;
    stat->gid = 100;
    stat->uid = 100;
    return 0;
}

static int _set(vdevice_t *dev, int from_pid, fsinfo_t *info, void *p)
{
    (void)dev;
    (void)from_pid;
    (void)info;
    (void)p;
    FS_DBG("virtfsd set %s\n", info->name);
    return virtfs_readonly_error();
}

static fsinfo_t* _kids(vdevice_t *dev, fsinfo_t *info_dir, uint32_t *num, void *p)
{
    (void)dev;
    if(!FS_IS_TYPE(info_dir->type, FS_TYPE_DIR)) {
        *num = 0;
        return NULL;
    }
    return virtfsd_list_directory((virtfs_t)p, (uint32_t)info_dir->data, num);
}

static int _read(vdevice_t *dev, int fd, int from_pid, fsinfo_t *info,
                 void *buf, int size, off_t offset, void *p)
{
    (void)dev;
    (void)fd;
    (void)from_pid;
    FS_DBG("virtfsd read %s %d offset:%lld size:%d\n", info->name, info->data, (long long)offset, size);
    virtfs_t fs = (virtfs_t)p;
    if (virtfs_ensure_open(fs, (uint32_t)info->data, O_RDONLY) != 0)
    {
        errno = EIO;
        return -1;
    }
    int ret = virtfs_read(fs, 1, info->data, buf, offset, size);
    if(ret < 0) {
        errno = EIO;
        return -1;
    }
    return ret;
}

static int _write(vdevice_t *dev, int fd, int from_pid, fsinfo_t *info,
                  const void *buf, int size, off_t offset, void *p)
{
    (void)dev;
    (void)fd;
    (void)from_pid;
    (void)info;
    (void)buf;
    (void)size;
    (void)offset;
    (void)p;
    FS_DBG("virtfsd write %s %d\n", info->name, info->data);
    return virtfs_readonly_error();
}

static int _unlink(vdevice_t *dev, fsinfo_t *info, const char *fname, void *p)
{
    (void)dev;
    (void)info;
    (void)fname;
    (void)p;
    FS_DBG("virtfsd unlink %s %d\n", fname, info->data);
    return virtfs_readonly_error();
}

static int _umount(vdevice_t *dev, ewokos_addr_t node, void *p)
{
    (void)dev;
    (void)node;
    virtfs_t fs = (virtfs_t)p;
    for(uint32_t fid = 0; fid < virtfs_node_used; fid++) {
        if(nodes[fid].active && nodes[fid].valid)
            (void)virtfs_close(fs, 1, fid);
    }
    free(nodes);
    nodes = NULL;
    virtfs_node_count = 0;
    virtfs_node_used = 0;
    return 0;
}

static int _close(vdevice_t *dev, int fd, int from_pid, ewokos_addr_t node, fsinfo_t* info, void* p)
{
    (void)dev;
    (void)fd;
    (void)from_pid;
    (void)node;
    FS_DBG("virtfsd close %s %d\n", info->name, info->data);
    virtfs_t fs = (virtfs_t)p;
    return virtfs_sync(fs, 1, info->data);
}

int main(int argc, char **argv)
{
    const char *mount_point = argc > 1 ? argv[1] : "/mnt/share";
    if(mount_point[0] == 0)
        return -1;

    /* virtfs_init() maps the virtio-mmio region itself (narrowed) */
    virtfs_t fs = virtfs_init();
    if (fs == NULL)
    {
        FS_DBG("virtfs_init failed!\n");
        return -1;
    }
    if(virtfs_set_version(fs, "9P2000.L", VIRTFS_DEFAULT_MSIZE) != 0)
        return -1;

    vdevice_t dev;
    memset(&dev, 0, sizeof(vdevice_t));
    strcpy(dev.desc, "sharedfs(virtfs)");

    dev.mount = _mount;
    dev.umount = _umount;
    dev.read = _read;
    dev.stat = _stat;
    dev.write = _write;
    dev.create = _create;
    dev.open = _open;
    dev.close = _close;
    dev.set = _set;
    dev.kids = _kids;
    dev.unlink = _unlink;

    dev.extra_data = fs;
    int ret = device_run(&dev, mount_point, FS_TYPE_DIR, 0777, false);
    FS_DBG("virtfsd device_run ret:%d\n", ret);
    if(ret != 0)
        _umount(&dev, dev.mnt_info.node, fs);
    return ret;
}

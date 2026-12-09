#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <ewoksys/vdevice.h>
#include <ewoksys/syscall.h>
#include <ewoksys/mmio.h>
#include <ewoksys/dma.h>
#include <ewoksys/proc.h>
#include <ewoksys/klog.h>
#include <arch/virt/platform_ctl.h>

#define PL061_MMIO_OFFSET 0x01030000U
#define PL061_MMIO_SIZE 0x1000U
#define PL061_DATA_ALL 0x3fcU
#define POWER_GPIO 3U
#define POWER_POLL_US 50000U

static ewokos_addr_t _pl061 = 0;
static bool _power_key_down = false;

static int power_read(vdevice_t* dev, int fd, int from_pid, fsinfo_t* info,
        void* buf, int size, off_t offset, void* p) {
    (void)dev;
    (void)fd;
    (void)from_pid;
    (void)info;
    (void)offset;
    (void)p;
    (void)size;
    static int r = 10;

    uint8_t* data = (uint8_t *)buf;
    data[0] = 1;
    data[1] = 1;
    data[2] = r++;
    if(r > 100)
        r = 10;
    return 3;
}

static char* dup_text(const char* text) {
    char* ret = (char*)malloc(strlen(text) + 1);
    if(ret != NULL)
        strcpy(ret, text);
    return ret;
}

static char* power_help(void) {
    return dup_text(
        "usage: devcmd /dev/power0 <cmd>\n"
        "  help      show this help\n"
        "  status    show daemon state\n"
        "  shutdown  flush rootfs and request PSCI SYSTEM_OFF (root only)\n");
}

static char* power_status(void) {
    char buf[160];
    snprintf(buf, sizeof(buf),
            "powerd: virt; PL061 GPIO3=%s; key=%s; cmds: help status shutdown\n",
            _pl061 != 0 ? "mapped" : "unavailable",
            _power_key_down ? "down" : "up");
    return dup_text(buf);
}

static char* power_errno_failure(const char* operation, int error) {
    char buf[160];
    snprintf(buf, sizeof(buf), "shutdown: %s / failed (errno=%d); PSCI not called\n",
            operation, error);
    slog("virt powerd: %s", buf);
    return dup_text(buf);
}

static char* power_shutdown(void) {
    int fd = open("/", O_RDONLY);
    if(fd < 0)
        return power_errno_failure("open", errno);

    if(fsync(fd) != 0) {
        int error = errno;
        (void)close(fd);
        return power_errno_failure("fsync", error);
    }
    if(close(fd) != 0)
        return power_errno_failure("close", errno);

    slog("virt powerd: rootfs flush OK; requesting PSCI SYSTEM_OFF\n");
    uint64_t ret = syscall3(SYS_PLATFORM_CTL, VIRT_PLATFORM_SYS_OFF, 0, 0);
    char buf[160];
    snprintf(buf, sizeof(buf),
            "shutdown: PSCI SYSTEM_OFF returned %lld; shutdown failed\n",
            (long long)(int64_t)ret);
    slog("virt powerd: %s", buf);
    return dup_text(buf);
}

static bool power_caller_is_root(int from_pid) {
    procinfo_t pinfo;
    if(proc_info(from_pid, &pinfo) != 0)
        return false;
    return pinfo.uid == 0;
}

static char* power_dev_cmd(vdevice_t* dev, int from_pid, int argc,
        char** argv, void* p) {
    (void)dev;
    (void)p;

    if(argc <= 0 || argv == NULL || argv[0] == NULL)
        return NULL;
    if(strcmp(argv[0], "help") == 0)
        return power_help();
    if(strcmp(argv[0], "status") == 0)
        return power_status();
    if(strcmp(argv[0], "shutdown") == 0) {
        if(!power_caller_is_root(from_pid))
            return dup_text("shutdown: permission denied\n");
        return power_shutdown();
    }
    return NULL;
}

static int power_loop_step(vdevice_t* dev, void* p) {
    (void)dev;
    (void)p;

    if(_pl061 != 0) {
        bool down = (get32(_pl061 + PL061_DATA_ALL) & (1U << POWER_GPIO)) != 0;
        if(down && !_power_key_down) {
            _power_key_down = true;
            slog("virt powerd: PL061 GPIO3 power button\n");
            char* ret = power_shutdown();
            if(ret != NULL) {
                printf("virt powerd: %s", ret);
                free(ret);
            }
        }
        else if(!down) {
            _power_key_down = false;
        }
    }
    usleep(POWER_POLL_US);
    return 0;
}

int main(int argc, char** argv) {
    const char* mnt_point = argc > 1 ? argv[1]: "/dev/power0";

    _pl061 = mmio_map_offset(PL061_MMIO_OFFSET, PL061_MMIO_SIZE);
    if(_pl061 == 0)
        slog("virt powerd: PL061 GPIO3 unavailable; Power Down disabled\n");

    vdevice_t dev;
    memset(&dev, 0, sizeof(vdevice_t));
    strcpy(dev.desc, "powerd");
    dev.read = power_read;
    dev.cmd = power_dev_cmd;
    dev.loop_step = power_loop_step;
    device_run(&dev, mnt_point, FS_TYPE_CHAR, 0444, false);
    return 0;
}

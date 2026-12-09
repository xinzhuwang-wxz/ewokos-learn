#ifndef MOCK_VDEVICE_H
#define MOCK_VDEVICE_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>
#include <ewoksys/ewokdef.h>
#define DESC_MAX 64
#define FS_TYPE_CHAR 1
typedef struct { int unused; } fsinfo_t;
typedef struct st_vdevice {
    char desc[DESC_MAX];
    int (*read)(struct st_vdevice*, int, int, fsinfo_t*, void*, int, off_t, void*);
    char* (*cmd)(struct st_vdevice*, int, int, char**, void*);
    int (*loop_step)(struct st_vdevice*, void*);
} vdevice_t;
int device_run(vdevice_t*, const char*, int, int, bool);
char* dev_cmd(const char*, const char*);
#endif

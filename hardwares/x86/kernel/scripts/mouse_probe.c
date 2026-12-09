#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

typedef struct {
    uint8_t type;
    uint8_t state;
    uint8_t button;
    uint8_t scroll;
    int16_t x;
    int16_t y;
} __attribute__((packed)) mouse_evt_t;

int main(int argc, char** argv) {
    bool click = argc == 2 && argv[1][0] == 'c' && argv[1][1] == 0;
    mouse_evt_t evt;
    int fd = open("/dev/mouse0", O_RDONLY);
    if (fd < 0) {
        return 2;
    }
    int n = read(fd, &evt, sizeof(evt));
    close(fd);
    if (n != (int)sizeof(evt)) {
        return 3;
    }
    if (click) {
        if (evt.type == 1 && (evt.state == 3 || evt.state == 4) &&
                evt.button == 1) {
            printf("MOUSE_CLICK type=%u state=%u button=%u\n",
                    evt.type, evt.state, evt.button);
            return 0;
        }
        printf("MOUSE_CLICK_BAD type=%u state=%u button=%u\n",
                evt.type, evt.state, evt.button);
        return 4;
    }
    if (evt.type == 1 && evt.state == 1 && (evt.x != 0 || evt.y != 0)) {
        printf("MOUSE_EVT type=%u state=%u button=%u x=%d y=%d\n",
                evt.type, evt.state, evt.button, evt.x, evt.y);
        return 0;
    }
    printf("MOUSE_EVT_BAD type=%u state=%u button=%u x=%d y=%d\n",
            evt.type, evt.state, evt.button, evt.x, evt.y);
    return 4;
}

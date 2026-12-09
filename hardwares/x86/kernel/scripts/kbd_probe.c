#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc != 2 || argv[1][0] == 0 || argv[1][1] != 0) {
        return 2;
    }
    int fd = open("/dev/keyb0", O_RDONLY);
    if (fd < 0) {
        return 3;
    }
    char c = 0;
    int n = read(fd, &c, 1);
    close(fd);
    if (n == 1 && c == argv[1][0]) {
        printf("KEYB_EVT %c\n", c);
        return 0;
    }
    return 4;
}

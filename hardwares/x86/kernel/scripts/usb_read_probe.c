#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc != 3) {
        return 2;
    }
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) {
        printf("USB_READ_ERROR open\n");
        return 1;
    }
    char buf[96];
    int n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        printf("USB_READ_ERROR read\n");
        return 1;
    }
    buf[n] = 0;
    char* nl = strchr(buf, '\n');
    if (nl != NULL) {
        *nl = 0;
    }
    if (strcmp(buf, argv[2]) != 0) {
        printf("USB_READ_ERROR mismatch %s\n", buf);
        return 1;
    }
    printf("USB_READ_OK %s\n", buf);
    return 0;
}

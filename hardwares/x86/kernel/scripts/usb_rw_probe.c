#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc != 3) {
        return 2;
    }
    const char* path = argv[1];
    const char* payload = argv[2];
    int fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 3;
    }
    char expected[96];
    int len = snprintf(expected, sizeof(expected), "%s\n", payload);
    if (len <= 0 || write(fd, expected, len) != len) {
        close(fd);
        return 4;
    }
    if (fsync(fd) != 0) {
        close(fd);
        return 5;
    }
    sync();
    close(fd);

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return 6;
    }
    char actual[96];
    int n = read(fd, actual, sizeof(actual) - 1);
    close(fd);
    if (n != len || memcmp(actual, expected, len) != 0) {
        return 7;
    }
    printf("USB_RW_OK %s\n", payload);
    return 0;
}

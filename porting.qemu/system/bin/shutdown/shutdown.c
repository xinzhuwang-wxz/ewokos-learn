#include <stdio.h>
#include <stdlib.h>
#include <ewoksys/vdevice.h>

int main(void) {
    printf("virt shutdown: flushing rootfs and requesting PSCI SYSTEM_OFF\n");
    char* ret = dev_cmd("/dev/power0", "shutdown");
    if(ret == NULL) {
        printf("virt shutdown: no reply from powerd\n");
        return 1;
    }
    printf("%s", ret);
    free(ret);
    return 1;
}

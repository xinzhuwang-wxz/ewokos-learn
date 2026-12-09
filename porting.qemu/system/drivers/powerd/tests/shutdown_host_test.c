#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define main virt_shutdown_main
#define dev_cmd mock_dev_cmd
#include "../../../bin/shutdown/shutdown.c"
#undef dev_cmd
#undef main

static const char* reply;
static int calls;

char* mock_dev_cmd(const char* device, const char* cmd) {
    if(strcmp(device, "/dev/power0") != 0 || strcmp(cmd, "shutdown") != 0)
        return NULL;
    calls++;
    if(reply == NULL)
        return NULL;
    char* ret = malloc(strlen(reply) + 1);
    if(ret != NULL)
        strcpy(ret, reply);
    return ret;
}

int main(void) {
    int failures = 0;
    reply = NULL;
    if(virt_shutdown_main() != 1 || calls != 1)
        failures++;
    reply = "shutdown: fsync / failed; PSCI not called\n";
    if(virt_shutdown_main() != 1 || calls != 2)
        failures++;
    if(failures != 0) {
        fprintf(stderr, "SHUTDOWN_HOST_FAIL failures=%d\n", failures);
        return 1;
    }
    printf("SHUTDOWN_HOST_PASS no_reply=nonzero error_reply=nonzero\n");
    return 0;
}

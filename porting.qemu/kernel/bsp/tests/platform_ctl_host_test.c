#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int checks;
static int failures;
static uint32_t hvc_calls;
static uint32_t hvc_function;
static int64_t hvc_result;

int64_t virt_psci_hvc(uint32_t function_id) {
    hvc_calls++;
    hvc_function = function_id;
    return hvc_result;
}

#include "../platform_ctl.c"

#define CHECK(condition) do { \
    checks++; \
    if(!(condition)) { \
        failures++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    } \
} while(0)

int main(void) {
    hvc_result = 0;
    CHECK(platform_control_arch(VIRT_PLATFORM_SYS_OFF + 1, 0, 0) ==
            (ewokos_addr_t)-1);
    CHECK(platform_control_arch(VIRT_PLATFORM_SYS_OFF, 1, 0) ==
            (ewokos_addr_t)-1);
    CHECK(platform_control_arch(VIRT_PLATFORM_SYS_OFF, 0, 1) ==
            (ewokos_addr_t)-1);
    CHECK(hvc_calls == 0);

    hvc_result = -1;
    CHECK(platform_control_arch(VIRT_PLATFORM_SYS_OFF, 0, 0) ==
            (ewokos_addr_t)-1);
    CHECK(hvc_calls == 1);
    CHECK(hvc_function == 0x84000008U);

    hvc_result = -2;
    CHECK(platform_control_arch(VIRT_PLATFORM_SYS_OFF, 0, 0) ==
            (ewokos_addr_t)(int64_t)-2);
    CHECK(hvc_calls == 2);
    CHECK(hvc_function == 0x84000008U);

    if(failures != 0) {
        fprintf(stderr, "PLATFORM_CTL_HOST_FAIL checks=%d failures=%d\n",
                checks, failures);
        return 1;
    }
    printf("PLATFORM_CTL_HOST_PASS checks=%d hvc_id=0x%08x unknown_op=reject\n",
            checks, hvc_function);
    return 0;
}

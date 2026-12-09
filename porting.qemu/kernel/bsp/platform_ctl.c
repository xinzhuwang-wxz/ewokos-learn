#include <kernel/kernel.h>
#include <stdint.h>
#include <arch/virt/platform_ctl.h>

#define PSCI_SYSTEM_OFF 0x84000008U

#ifdef VIRT_PLATFORM_CTL_HOST_TEST
extern int64_t virt_psci_hvc(uint32_t function_id);
#else
static int64_t virt_psci_hvc(uint32_t function_id) {
#if defined(__aarch64__)
    uint64_t ret;
    __asm__ volatile(
        "mov x0, %1\n"
        "mov x1, xzr\n"
        "mov x2, xzr\n"
        "mov x3, xzr\n"
        "hvc #0\n"
        "mov %0, x0\n"
        : "=r"(ret)
        : "r"((uint64_t)function_id)
        : "x0", "x1", "x2", "x3", "memory");
    return (int64_t)ret;
#elif defined(__arm__)
    uint32_t ret;
    __asm__ volatile(
        "mov r0, %1\n"
        "mov r1, #0\n"
        "mov r2, #0\n"
        "mov r3, #0\n"
        "hvc #0\n"
        "mov %0, r0\n"
        : "=r"(ret)
        : "r"(function_id)
        : "r0", "r1", "r2", "r3", "memory");
    return (int32_t)ret;
#else
#error "virt PSCI SYSTEM_OFF requires ARM or AArch64"
#endif
}
#endif

ewokos_addr_t platform_control_arch(ewokos_addr_t op, ewokos_addr_t arg,
        ewokos_addr_t size) {
    if(op != VIRT_PLATFORM_SYS_OFF || arg != 0 || size != 0)
        return (ewokos_addr_t)-1;

    printf("virt: PSCI SYSTEM_OFF\n");
    return (ewokos_addr_t)virt_psci_hvc(PSCI_SYSTEM_OFF);
}

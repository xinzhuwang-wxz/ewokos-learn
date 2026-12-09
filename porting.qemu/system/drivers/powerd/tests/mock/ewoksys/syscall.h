#ifndef MOCK_SYSCALL_H
#define MOCK_SYSCALL_H
#include <stdint.h>
#include <ewoksys/ewokdef.h>
#define SYS_PLATFORM_CTL 47U
uint64_t syscall3(ewokos_addr_t, ewokos_addr_t, ewokos_addr_t, ewokos_addr_t);
#endif

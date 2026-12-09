#ifndef MOCK_MMIO_H
#define MOCK_MMIO_H
#include <ewoksys/ewokdef.h>
#define get32(addr) (*((volatile uint32_t*)(uintptr_t)(addr)))
ewokos_addr_t mmio_map_offset(uint32_t, uint32_t);
#endif

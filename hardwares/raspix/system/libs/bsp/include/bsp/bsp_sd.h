#ifndef BSP_SD_H
#define BSP_SD_H

#include <stdint.h>

int bsp_sd_init(void);
static inline int32_t bsp_sd_flush(void) {
	return 0;
}

#endif

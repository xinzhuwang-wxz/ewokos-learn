#include <kernel/core.h>
#include <kernel/system.h>

#ifdef KERNEL_SMP

#ifdef __aarch64__
extern void gic_v3_core_init(uint32_t core);
#else
#include <gic.h>
extern uint8_t *gic_v2_gicc_get_address(void);

static void gic_v2_core_init(void) {
    uint8_t *gicc = gic_v2_gicc_get_address();
    *(volatile uint32_t*)(gicc + GICC_PMR) = GICC_PMR_DEFAULT;
    *(volatile uint32_t*)(gicc + GICC_CTLR) = GICC_CTLR_GRPEN1;
    __asm__ volatile("dsb ishst; isb" ::: "memory");
}
#endif

void cpu_core_ready(uint32_t core_id) {
#ifdef __aarch64__
    gic_v3_core_init(core_id);
#else
    gic_v2_core_init();
#endif
    set_vector_table(&interrupt_table_start);
    ipi_enable(core_id);
    __irq_enable();
}

inline uint32_t get_cpu_cores(void) {
    return 4;
}

#endif
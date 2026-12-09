#include <kernel/smp/ipi.h>
#include <kernel/hw_info.h>

#ifdef __aarch64__
extern void gic_v3_irq_enable(int core, int irq);
extern void gic_v3_send_sgi(int core, int irq);
#else
#include <gic.h>
#endif

void ipi_enable(uint32_t core_id) {
#ifdef __aarch64__
    gic_v3_irq_enable(core_id, 0);
#else
    gic_irq_enable(core_id, 0);
#endif
}

void ipi_send(uint32_t core_id) {
#ifdef __aarch64__
    gic_v3_send_sgi(core_id, 0);
#else
    __asm__ volatile("dsb ishst" ::: "memory");
    gic_gen_soft_irq(core_id, 0);
#endif
}

void ipi_clear(uint32_t core_id) {
    (void)core_id;
}
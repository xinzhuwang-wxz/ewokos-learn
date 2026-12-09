#include <kernel/irq.h>
#include <kernel/hw_info.h>
#include <mm/mmu.h>
#include "arch.h"

#ifdef __aarch64__
extern void gic_v3_init(void);
extern void gic_v3_core_init(uint32_t core);
extern void gic_v3_irq_enable(int core, int irq);
extern void gic_v3_irq_disable(int core, int irq);
extern uint32_t gic_v3_get_irq(void);
extern void gic_v3_eoi(uint32_t irq);
#else
#include <gic.h>
extern void gic_irq_disable(int core_id, int irqno);
extern void gic_v2_irq_disable(unsigned int irqn);
#endif

extern uint64_t interrupt_table_start[];
void irq_init_arch(void) {
    /* Install real vectors BEFORE touching the GIC so the first exception
     * lands in the exception handler instead of the VBAR=0 loop. */
    set_vector_table(&interrupt_table_start);
#ifdef __aarch64__
    gic_v3_init();
    /* Start from a clean slate for SPIs; SGI0/PPI27 are set up by the driver. */
    for (int i = 32; i < 1020; i++)
        gic_v3_irq_disable(0, i);
    gic_v3_core_init(0);
#else
    gic_init((void*)MMIO_BASE, (void*)(MMIO_BASE + 0x10000));
    for (int i = 32; i < 1020; i++)
        gic_v2_irq_disable(i);
    gic_irq_enable(0, 0);
    gic_irq_enable(0, 27);
#endif
}

void irq_enable_arch(uint32_t irq) {
    if(irq == IRQ_TIMER0)
        irq = 27;
#ifdef __aarch64__
    gic_v3_irq_enable(0, irq);
#else
    gic_irq_enable(0, irq);
#endif
}

void irq_enable_core_arch(uint32_t core, uint32_t irq) {
    if(irq == IRQ_TIMER0)
        irq = 27;
#ifdef __aarch64__
    gic_v3_irq_enable(core, irq);
#else
    gic_irq_enable(core, irq);
#endif
}

inline void irq_clear_core_arch(uint32_t core, uint32_t irq) {

}

inline void irq_clear_arch(uint32_t irq) {

}

void irq_disable_arch(uint32_t irq) {
    if(irq == IRQ_TIMER0)
        irq = 27;
#ifdef __aarch64__
    gic_v3_irq_disable(0, irq);
#else
    gic_irq_disable(0, irq);
#endif
}

inline uint32_t irq_get_arch(void) {
#ifdef __aarch64__
    uint32_t irqno = gic_v3_get_irq() & 0x3FF;
#else
    uint32_t irqno = gic_get_irq() & 0x3FF;
#endif
    return irqno;
}

inline uint32_t irq_get_unified_arch(uint32_t irqno) {
    if(irqno == 27){
        irqno = IRQ_TIMER0;
    }else if(irqno == 0){
        irqno = IRQ_IPI;
    }
    return irqno;
}

inline void irq_eoi_arch(uint32_t irq_raw) {
#ifdef __aarch64__
    gic_v3_eoi(irq_raw);
#else
    gic_eoi(irq_raw);
#endif
}

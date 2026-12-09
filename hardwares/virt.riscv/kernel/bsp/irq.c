#include <kernel/irq.h>
#include <kernel/hw_info.h>
#include <mm/mmu.h>
#include <csr.h>
#include <arch_context.h>

void irq_init_arch(void) {
}

void irq_enable_arch(uint32_t irq) {
       switch(irq){
              case IRQ_TIMER0:
                    csr_set((CSR_SIE), 0x20);
                    break;
              default:
                     break; 
       }
}

void irq_disable_arch(uint32_t irq) {

}

void irq_enable_core_arch(uint32_t core, uint32_t irq) {
	if(core == 0)
		irq_enable_arch(irq);
}

inline uint32_t irq_get_arch(void) {
    return IRQ_TIMER0;
}

inline uint32_t irq_get_unified_arch(uint32_t irqno) {
    return irqno;
}

inline void irq_eoi_arch(uint32_t irq_raw) {
       (void)irq_raw;
}

/* ARM-state AAPCS context switch, soft-float ABI. No VFP instructions or TLS.
   Called only at explicit safe yields; never from arbitrary BREW interrupts. */
#include "re4_context.h"
#if !defined(__arm__) || defined(__thumb__)
#error RE4 Zeebo fibers require ARM state (-marm)
#endif
__attribute__((naked)) void Re4Context_Swap(Re4Context *old_context __attribute__((unused)), Re4Context *new_context __attribute__((unused))) {
    __asm__ volatile("stmia r0, {r4-r11, sp, lr}\n"
                     "ldmia r1, {r4-r11, sp, lr}\n"
                     "bx lr\n");
}
__attribute__((naked)) void Re4Fiber_Trampoline(void) {
    __asm__ volatile("mov r0, r4\n" "b Re4Fiber_Enter\n");
}

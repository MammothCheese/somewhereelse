/* The CPU itself.
 *   fm1_idle()   the core sleeps until the next interrupt (the timer, the audio DMA, ...): for a main loop with
 *                nothing to do until then. Saves power on the FM-1, and an emulator skips the time. */
#ifndef FM1_CPU_H
#define FM1_CPU_H
static inline void fm1_idle(void) { __asm__ volatile ("idle"); }
#endif

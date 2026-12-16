/* Transient recorder: the few things that differ between target and PC. */
#ifndef SCOPE_PORT_H
#define SCOPE_PORT_H

#include <stdint.h>

#ifdef __TMS320C28XX__

/* Returns the previous interrupt state, so critical sections can nest. */
#define SCOPE_ENTER_CRITICAL()     __disable_interrupts()
#define SCOPE_EXIT_CRITICAL(saved) __restore_interrupts(saved)

/* IPCCOUNTERL: free-running at SYSCLK, common to both cores. */
#define SCOPE_COUNTER              (*(volatile uint32_t *)0x0005000CUL)
#define SCOPE_TICK()               (SCOPE_COUNTER >> 8)

#else

#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t scopeHostTick;       /* set by the test or the simulation */
#ifdef __cplusplus
}
#endif

#define SCOPE_ENTER_CRITICAL()     0U
#define SCOPE_EXIT_CRITICAL(saved) ((void)(saved))
#define SCOPE_TICK()               (scopeHostTick)

#endif

#endif

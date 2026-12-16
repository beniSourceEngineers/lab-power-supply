/* Simulation and host tests only: replaces the IPC counter. */
#include "scope_port.h"

#ifndef __TMS320C28XX__
uint32_t scopeHostTick = 0U;
#endif

/* Transient recorder: IPC side of the scope (CPU2). */
#ifndef SCOPE_IPC_H
#define SCOPE_IPC_H

#include "ScopeShared.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Once at start-up */
void SCOPE_init(void);

/* Every 1 ms: status comes from CPU1, cmd goes to CPU1. */
void SCOPE_step(const Scope_status *status, Scope_command *cmd);

#ifdef __cplusplus
}
#endif

#endif

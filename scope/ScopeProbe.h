/* Transient recorder: probes and their manager (CPU1). */
#ifndef SCOPE_PROBE_H
#define SCOPE_PROBE_H

#include "ScopeShared.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Called from the context to be recorded, e.g. a control ISR. id is the
 * channel number 1..SCOPE_NUM_CHANNELS and must be used by one probe only. */
void SCOPE_probeSampleF32(uint16_t id, float value);
void SCOPE_probeSampleU32(uint16_t id, uint32_t value);

/* Once at start-up, before the first probe runs. */
void SCOPE_probeManagerInit(void);

/* Every 1 ms, from a task the probe ISRs can interrupt, never the other way
 * round: takes commands from the scope and reports the state. */
void SCOPE_probeManagerStep(const Scope_command *cmd, Scope_status *status);

#ifdef __cplusplus
}
#endif

#endif

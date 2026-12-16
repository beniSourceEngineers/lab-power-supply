/* Transient recorder: the writing mechanism (CPU1).
 *
 * One linear buffer, shared by all probes. Every enabled probe may store the
 * same number of records. A pre-trigger would only change this module. */
#ifndef SCOPE_BUFFER_H
#define SCOPE_BUFFER_H

#include "scope_shared.h"

#ifdef __cplusplus
extern "C" {
#endif

extern volatile ScopeRecord scopeRam[SCOPE_NUM_RECORDS];

/* Clears the buffer and divides it among the enabled channels. No probe may
 * write during the call. */
void scope_buffer_start(uint32_t enableMask);

/* Stores one record, or nothing if the share of this channel is used up.
 * Returns 1 when all shares are used up. id must be 1..SCOPE_NUM_CHANNELS. */
uint16_t scope_buffer_put(uint16_t id, uint32_t data);

#ifdef __cplusplus
}
#endif

#endif

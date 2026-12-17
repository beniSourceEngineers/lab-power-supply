/* Transient recorder: the writing mechanism (CPU1).
 *
 * One linear buffer, filled by all probes together. When it is full, the
 * recording ends for all of them, so they all cover the same time span. A
 * pre-trigger would only change this module. */
#ifndef SCOPE_BUFFER_H
#define SCOPE_BUFFER_H

#include "ScopeShared.h"

#ifdef __cplusplus
extern "C" {
#endif

extern volatile ScopeRecord scopeRam[SCOPE_NUM_RECORDS];

/* Clears the buffer. No probe may write during the call. */
void SCOPE_bufferStart(void);

/* Stores one record, or nothing if the buffer is full. Returns 1 when it is
 * full. id must be 1..SCOPE_NUM_CHANNELS. */
uint16_t SCOPE_bufferPut(uint16_t id, uint32_t data);

#ifdef __cplusplus
}
#endif

#endif

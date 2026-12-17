/* Transient recorder: communication side of the scope (CPU2).
 *
 * One function per access to a member of the ScopeServer object. sub is the
 * sub-index of the member. The communication (SCI, later CANopen) selects the
 * function. Call them from the same task as SCOPE_step(). */
#ifndef SCOPE_SERVER_H
#define SCOPE_SERVER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Return values, equal to the NACK codes in doc/sci_protocol.md */
#define SCOPE_OK              0U
#define SCOPE_ERR_UNKNOWN     2U         /* no such sub */
#define SCOPE_ERR_RANGE       4U
#define SCOPE_ERR_NOT_ALLOWED 5U         /* not in the current state */

/* 1 = disarm, 2 = arm, 3 = force */
uint16_t SCOPE_writeTrigger(uint32_t value);
uint16_t SCOPE_readTrigger(uint32_t *value);

/* Writes all trigger settings at once, as often as needed and in any state. They
 * are applied by the next SCOPE_writeTrigger(). level is the raw bits in the type
 * of the channel. If a value is out of range, nothing is written. */
uint16_t SCOPE_writeTriggerSettings(uint32_t channel, uint32_t level, uint32_t edge);

/* sub: 1 = channel, 2 = level, 3 = edge */
uint16_t SCOPE_readTriggerSettings(uint16_t sub, uint32_t *value);

uint16_t SCOPE_readTriggerState(uint32_t *value);

/* Writes all settings of one channel at once, like the trigger settings.
 * downsampleValue is 0 to 65535, 0 = 1. */
uint16_t SCOPE_writeChannelSettings(uint32_t channel, uint32_t enable, uint32_t downsampleValue);

/* Last channel written. sub: 1 = channel, 2 = enable, 3 = downsampleValue */
uint16_t SCOPE_readChannelSettings(uint16_t sub, uint32_t *value);

/* Writing loads this slice. */
uint16_t SCOPE_writeDataIndex(uint32_t value);
uint16_t SCOPE_readDataIndex(uint32_t *value);

/* sub: 0..15 = element */
uint16_t SCOPE_readDataSlice(uint16_t sub, uint32_t *value);

#ifdef __cplusplus
}
#endif

#endif

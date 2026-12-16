/* Transient recorder: communication side of the scope (CPU2).
 *
 * Addressed like the ScopeServer object. SCI and later CANopen only call
 * these two functions. Call them from the same task as SCOPE_step(). */
#ifndef SCOPE_SERVER_H
#define SCOPE_SERVER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* IdxOffset of the members */
#define SCOPE_OBJ_TRIGGER          0x00U
#define SCOPE_OBJ_TRIGGER_SETTINGS 0x01U /* sub 1 channel, 2 level, 3 edge */
#define SCOPE_OBJ_TRIGGER_STATE    0x02U
#define SCOPE_OBJ_CHANNEL_SETTINGS 0x03U /* sub 1 channel, 2 enable, 3 downsampleFactor */
#define SCOPE_OBJ_DATA_INDEX       0x04U
#define SCOPE_OBJ_DATA_SLICE       0x05U /* sub 0..15 = element */

/* Return values, equal to the NACK codes in doc/sci_protocol.md */
#define SCOPE_OK              0U
#define SCOPE_ERR_UNKNOWN     2U
#define SCOPE_ERR_READ_ONLY   3U
#define SCOPE_ERR_RANGE       4U
#define SCOPE_ERR_NOT_ALLOWED 5U         /* not in the current state */

uint16_t SCOPE_write(uint16_t idxOffset, uint16_t sub, uint32_t value);
uint16_t SCOPE_read(uint16_t idxOffset, uint16_t sub, uint32_t *value);

#ifdef __cplusplus
}
#endif

#endif

/* Transient recorder: definitions used by both cores and by the host tests.
 *
 * Probes on CPU1 write ID + data records into one fixed section of GS RAM.
 * The scope on CPU2 controls them over IPC and reads the records directly. */
#ifndef SCOPE_SHARED_H
#define SCOPE_SHARED_H

#include <stdint.h>

/* GS7 and GS8, owned by CPU1 (MW_F2837xD_MemoryMap.h). Keep the address equal
 * to ScopeRam.cmd. Sizes are in 16-bit words. SCOPE_RAM_WORDS is a multiple of
 * 32 (one slice) and can be reduced. Build both cores after a change. */
#define SCOPE_RAM_ADDR       0x013000UL
#define SCOPE_RAM_WORDS      0x2000U
#define SCOPE_NUM_RECORDS    (SCOPE_RAM_WORDS / 4U)

#define SCOPE_NUM_CHANNELS   16U     /* IDs 1..16, ID 0 marks an empty record */
#define SCOPE_SLICE_WORDS    16U     /* uint32 words in one data slice */
#define SCOPE_SLICE_RECORDS  (SCOPE_SLICE_WORDS / 2U)
#define SCOPE_NUM_SLICES     (SCOPE_NUM_RECORDS / SCOPE_SLICE_RECORDS)

#define SCOPE_CHANNEL_BIT(id) ((uint32_t)1U << ((id) - 1U))

/* ScopeServer object values */
#define SCOPE_CMD_DISARM     1U
#define SCOPE_CMD_ARM        2U
#define SCOPE_CMD_FORCE      3U

#define SCOPE_STATE_IDLE      1U
#define SCOPE_STATE_ARMED     2U
#define SCOPE_STATE_TRIGGERED 3U

#define SCOPE_EDGE_RISING    0U
#define SCOPE_EDGE_FALLING   1U
#define SCOPE_EDGE_BOTH      2U

typedef struct
{
    uint32_t head;                   /* 31..24 ID, 23..0 time stamp (1.28 us) */
    uint32_t data;                   /* raw bits of a single or uint32 */
} ScopeRecord;

/* CPU2 to CPU1. All settings go together, CPU1 acts when seq changes. */
typedef struct
{
    uint32_t level;                  /* raw bits, type of the trigger channel */
    uint32_t enableMask;             /* bit 0 = channel 1 */
    uint16_t seq;
    uint16_t command;
    uint16_t trigChannel;
    uint16_t edge;
    uint16_t downsample[SCOPE_NUM_CHANNELS];
    uint16_t check;                  /* SCOPE_cmdCheck() */
} Scope_command;

/* CPU1 to CPU2 */
typedef struct
{
    uint32_t channelMask;            /* channels that have a running probe */
    uint16_t ackSeq;                 /* seq of the last command handled */
    uint16_t state;
    uint16_t check;                  /* SCOPE_statusCheck() */
} Scope_status;

/* Checksum over the other members. The IPC Read block can return undefined
 * data before the other core has written for the first time, and its lock does
 * not fully exclude a read during a write. */
#ifdef __cplusplus
extern "C" {
#endif
uint16_t SCOPE_cmdCheck(const Scope_command *cmd);
uint16_t SCOPE_statusCheck(const Scope_status *status);
#ifdef __cplusplus
}
#endif

#endif

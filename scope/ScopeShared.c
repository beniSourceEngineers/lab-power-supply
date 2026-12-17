#include "ScopeShared.h"

/* Not 0, so that a cleared message RAM is invalid. */
#define CHECK_START 0x5C0BU

/* Rotating makes the sum depend on the order of the members. */
static uint16_t add(uint16_t sum, uint32_t value)
{
    uint32_t next = ((uint32_t)sum << 1) | ((uint32_t)sum >> 15);

    next = (next & 0xFFFFUL) + (value & 0xFFFFUL) + (value >> 16);
    return (uint16_t)(next & 0xFFFFUL);
}

uint16_t SCOPE_cmdCheck(const Scope_command *cmd)
{
    uint16_t i;
    uint16_t sum = CHECK_START;

    sum = add(sum, cmd->level);
    sum = add(sum, cmd->enableMask);
    sum = add(sum, cmd->seq);
    sum = add(sum, cmd->command);
    sum = add(sum, cmd->trigChannel);
    sum = add(sum, cmd->edge);
    for (i = 0U; i < SCOPE_NUM_CHANNELS; i++)
    {
        sum = add(sum, cmd->downsample[i]);
    }
    return sum;
}

uint16_t SCOPE_statusCheck(const Scope_status *status)
{
    uint16_t sum = CHECK_START;

    sum = add(sum, status->channelMask);
    sum = add(sum, status->ackSeq);
    sum = add(sum, status->state);
    return sum;
}

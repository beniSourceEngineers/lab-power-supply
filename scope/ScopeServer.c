#include "ScopeServer.h"
#include "ScopeIpc.h"

#ifdef __TMS320C28XX__
/* CPU1 owns and allocates the buffer (ScopeBuffer.c). CPU2 can only read it. */
#define SCOPE_RECORDS ((const volatile ScopeRecord *)SCOPE_RAM_ADDR)
#else
#include "ScopeBuffer.h"
#define SCOPE_RECORDS scopeRam
#endif

/* Settings from outside. They reach CPU1 only with arm or force. */
static uint32_t trigLevel;
static uint16_t trigChannel;
static uint16_t trigEdge;
static uint32_t enableMask;
static uint16_t downsample[SCOPE_NUM_CHANNELS];
static uint16_t selectedChannel;

static Scope_command command;        /* sent to CPU1 every step */
static Scope_status probes;          /* last status from CPU1 */
static uint16_t stateUntilAck;       /* reported until CPU1 has acknowledged */

static uint32_t dataIndex;
static uint32_t dataSlice[SCOPE_SLICE_WORDS];

static uint16_t acknowledged(void)
{
    return (probes.ackSeq == command.seq) ? 1U : 0U;
}

static uint16_t current_state(void)
{
    const uint16_t state = (acknowledged() != 0U) ? probes.state : stateUntilAck;

    /* 0: nothing received from CPU1 yet */
    return (state == 0U) ? SCOPE_STATE_IDLE : state;
}

static void send(uint16_t cmd, uint16_t expectedState)
{
    uint16_t i;

    command.level = trigLevel;
    command.enableMask = enableMask;
    command.trigChannel = trigChannel;
    command.edge = trigEdge;
    for (i = 0U; i < SCOPE_NUM_CHANNELS; i++)
    {
        command.downsample[i] = downsample[i];
    }
    stateUntilAck = expectedState;
    command.command = cmd;
    command.seq++;
}

uint16_t SCOPE_writeTrigger(uint32_t value)
{
    const uint16_t state = current_state();

    if (value == SCOPE_CMD_DISARM)
    {
        /* Not idle before CPU1 has really stopped writing. */
        send(SCOPE_CMD_DISARM, state);
        return SCOPE_OK;
    }
    if (value == SCOPE_CMD_ARM)
    {
        if ((trigChannel == 0U) || ((enableMask & SCOPE_CHANNEL_BIT(trigChannel)) == 0U))
        {
            return SCOPE_ERR_NOT_ALLOWED;
        }
        send(SCOPE_CMD_ARM, SCOPE_STATE_ARMED);
        return SCOPE_OK;
    }
    if (value == SCOPE_CMD_FORCE)
    {
        if ((enableMask == 0U) && (state == SCOPE_STATE_IDLE))
        {
            return SCOPE_ERR_NOT_ALLOWED;
        }
        send(SCOPE_CMD_FORCE, SCOPE_STATE_TRIGGERED);
        return SCOPE_OK;
    }
    return SCOPE_ERR_RANGE;
}

uint16_t SCOPE_writeTriggerSettings(uint16_t sub, uint32_t value)
{
    switch (sub)
    {
        case 1U:
            if ((value == 0U) || (value > SCOPE_NUM_CHANNELS))
            {
                return SCOPE_ERR_RANGE;
            }
            trigChannel = (uint16_t)value;
            return SCOPE_OK;
        case 2U:
            trigLevel = value;
            return SCOPE_OK;
        case 3U:
            if (value > SCOPE_EDGE_BOTH)
            {
                return SCOPE_ERR_RANGE;
            }
            trigEdge = (uint16_t)value;
            return SCOPE_OK;
        default:
            return SCOPE_ERR_UNKNOWN;
    }
}

uint16_t SCOPE_writeChannelSettings(uint16_t sub, uint32_t value)
{
    const uint32_t bit = SCOPE_CHANNEL_BIT(selectedChannel);

    switch (sub)
    {
        case 1U:
            if ((value == 0U) || (value > SCOPE_NUM_CHANNELS))
            {
                return SCOPE_ERR_RANGE;
            }
            selectedChannel = (uint16_t)value;
            return SCOPE_OK;
        case 2U:
            if (value > 1U)
            {
                return SCOPE_ERR_RANGE;
            }
            if (value == 0U)
            {
                enableMask &= ~bit;
                return SCOPE_OK;
            }
            /* Without a probe nothing would be recorded for this channel. */
            if ((probes.channelMask & bit) == 0U)
            {
                return SCOPE_ERR_NOT_ALLOWED;
            }
            enableMask |= bit;
            return SCOPE_OK;
        case 3U:
            if (value > 0xFFFFUL)
            {
                return SCOPE_ERR_RANGE;
            }
            downsample[selectedChannel - 1U] = (uint16_t)value;
            return SCOPE_OK;
        default:
            return SCOPE_ERR_UNKNOWN;
    }
}

uint16_t SCOPE_writeDataIndex(uint32_t value)
{
    const volatile ScopeRecord *record;
    uint16_t i;

    if (value >= SCOPE_NUM_SLICES)
    {
        return SCOPE_ERR_RANGE;
    }
    if ((acknowledged() == 0U) || (probes.state != SCOPE_STATE_IDLE))
    {
        return SCOPE_ERR_NOT_ALLOWED;
    }

    record = &SCOPE_RECORDS[(uint16_t)value * SCOPE_SLICE_RECORDS];
    for (i = 0U; i < SCOPE_SLICE_RECORDS; i++)
    {
        dataSlice[2U * i] = record[i].head;
        dataSlice[(2U * i) + 1U] = record[i].data;
    }
    dataIndex = value;
    return SCOPE_OK;
}

uint16_t SCOPE_readTriggerSettings(uint16_t sub, uint32_t *value)
{
    switch (sub)
    {
        case 1U: *value = trigChannel; return SCOPE_OK;
        case 2U: *value = trigLevel;   return SCOPE_OK;
        case 3U: *value = trigEdge;    return SCOPE_OK;
        default: return SCOPE_ERR_UNKNOWN;
    }
}

uint16_t SCOPE_readChannelSettings(uint16_t sub, uint32_t *value)
{
    switch (sub)
    {
        case 1U:
            *value = selectedChannel;
            return SCOPE_OK;
        case 2U:
            *value = ((enableMask & SCOPE_CHANNEL_BIT(selectedChannel)) != 0U) ? 1U : 0U;
            return SCOPE_OK;
        case 3U:
            *value = downsample[selectedChannel - 1U];
            return SCOPE_OK;
        default:
            return SCOPE_ERR_UNKNOWN;
    }
}

uint16_t SCOPE_readTrigger(uint32_t *value)
{
    *value = command.command;
    return SCOPE_OK;
}

uint16_t SCOPE_readTriggerState(uint32_t *value)
{
    *value = current_state();
    return SCOPE_OK;
}

uint16_t SCOPE_readDataIndex(uint32_t *value)
{
    *value = dataIndex;
    return SCOPE_OK;
}

uint16_t SCOPE_readDataSlice(uint16_t sub, uint32_t *value)
{
    if (sub >= SCOPE_SLICE_WORDS)
    {
        return SCOPE_ERR_UNKNOWN;
    }
    *value = dataSlice[sub];
    return SCOPE_OK;
}

void SCOPE_init(void)
{
    uint16_t i;

    trigLevel = 0U;
    trigChannel = 0U;
    trigEdge = SCOPE_EDGE_RISING;
    enableMask = 0U;
    selectedChannel = 1U;
    dataIndex = 0U;
    command.seq = 0U;
    command.command = 0U;
    command.level = 0U;
    command.enableMask = 0U;
    command.trigChannel = 0U;
    command.edge = 0U;
    for (i = 0U; i < SCOPE_NUM_CHANNELS; i++)
    {
        downsample[i] = 1U;
        command.downsample[i] = 1U;
    }
    for (i = 0U; i < SCOPE_SLICE_WORDS; i++)
    {
        dataSlice[i] = 0U;
    }
    probes.channelMask = 0U;
    probes.ackSeq = 0U;
    probes.state = 0U;
    stateUntilAck = SCOPE_STATE_IDLE;
}

void SCOPE_step(const Scope_status *status, Scope_command *cmd)
{
    if (status->check == SCOPE_statusCheck(status))
    {
        probes = *status;
    }
    if (command.command == 0U)
    {
        /* No command since start-up: continue the numbering of CPU1, so that
         * the first one counts as new also if only CPU2 was restarted. */
        command.seq = probes.ackSeq;
    }
    command.check = SCOPE_cmdCheck(&command);
    *cmd = command;
}

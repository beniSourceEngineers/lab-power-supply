#include "scope_probe.h"
#include "scope_buffer.h"
#include "scope_port.h"

#ifdef __TMS320C28XX__
#pragma CODE_SECTION(SCOPE_probeSampleF32, ".TI.ramfunc")
#pragma CODE_SECTION(SCOPE_probeSampleU32, ".TI.ramfunc")
#pragma CODE_SECTION(record_sample, ".TI.ramfunc")
#pragma CODE_SECTION(watch_trigger, ".TI.ramfunc")
#endif

typedef union
{
    float f32;
    uint32_t u32;
} Raw32;

#define SIDE_UNKNOWN 0U              /* no sample of the trigger channel yet */
#define SIDE_BELOW   1U
#define SIDE_ABOVE   2U              /* value >= level */

static volatile uint16_t state = SCOPE_STATE_IDLE;
static ScopeCmd settings;                        /* valid while not idle */
static uint16_t lastSeq;
static uint16_t synchronised;                    /* 1 = lastSeq is valid */
static uint16_t lastSide;
static uint16_t skip[SCOPE_NUM_CHANNELS];        /* samples until the next record */
static volatile uint16_t seen[SCOPE_NUM_CHANNELS]; /* 1 = probe is running */

static void record_sample(uint16_t id, uint32_t raw)
{
    const uint16_t i = id - 1U;

    if ((settings.enableMask & SCOPE_CHANNEL_BIT(id)) == 0U)
    {
        return;
    }
    if (skip[i] > 0U)
    {
        skip[i]--;
        return;
    }
    skip[i] = settings.downsample[i] - 1U;
    if (SCOPE_bufferPut(id, raw) != 0U)
    {
        state = SCOPE_STATE_IDLE;
    }
}

/* Runs on every sample of the trigger channel, before downsampling. */
static void watch_trigger(uint16_t id, uint32_t raw, uint16_t side)
{
    const uint16_t previous = lastSide;
    uint16_t saved;

    lastSide = side;
    if ((previous == SIDE_UNKNOWN) || (previous == side))
    {
        return;
    }
    if (((side == SIDE_ABOVE) && (settings.edge == SCOPE_EDGE_FALLING)) ||
        ((side == SIDE_BELOW) && (settings.edge == SCOPE_EDGE_RISING)))
    {
        return;
    }

    /* The trigger sample must become record 0. */
    saved = SCOPE_ENTER_CRITICAL();
    if (state == SCOPE_STATE_ARMED)
    {
        state = SCOPE_STATE_TRIGGERED;
        record_sample(id, raw);
    }
    SCOPE_EXIT_CRITICAL(saved);
}

void SCOPE_probeSampleF32(uint16_t id, float value)
{
    Raw32 raw;
    Raw32 level;

    if ((id == 0U) || (id > SCOPE_NUM_CHANNELS))
    {
        return;
    }
    seen[id - 1U] = 1U;
    if (state == SCOPE_STATE_IDLE)
    {
        return;
    }

    raw.f32 = value;
    if (state == SCOPE_STATE_TRIGGERED)
    {
        record_sample(id, raw.u32);
    }
    else if (id == settings.trigChannel)
    {
        level.u32 = settings.level;
        watch_trigger(id, raw.u32, (value >= level.f32) ? SIDE_ABOVE : SIDE_BELOW);
    }
}

void SCOPE_probeSampleU32(uint16_t id, uint32_t value)
{
    if ((id == 0U) || (id > SCOPE_NUM_CHANNELS))
    {
        return;
    }
    seen[id - 1U] = 1U;
    if (state == SCOPE_STATE_IDLE)
    {
        return;
    }

    if (state == SCOPE_STATE_TRIGGERED)
    {
        record_sample(id, value);
    }
    else if (id == settings.trigChannel)
    {
        watch_trigger(id, value, (value >= settings.level) ? SIDE_ABOVE : SIDE_BELOW);
    }
}

static uint32_t channel_mask(void)
{
    uint32_t mask = 0U;
    uint16_t id;

    for (id = 1U; id <= SCOPE_NUM_CHANNELS; id++)
    {
        if (seen[id - 1U] != 0U)
        {
            mask |= SCOPE_CHANNEL_BIT(id);
        }
    }
    return mask;
}

/* Takes the settings and clears the buffer. The state is idle meanwhile, so
 * no probe uses them. */
static void prepare(const ScopeCmd *cmd)
{
    uint16_t i;

    settings = *cmd;
    settings.enableMask &= channel_mask();
    for (i = 0U; i < SCOPE_NUM_CHANNELS; i++)
    {
        skip[i] = 0U;
        if (settings.downsample[i] == 0U)
        {
            settings.downsample[i] = 1U;
        }
    }
    lastSide = SIDE_UNKNOWN;
    SCOPE_bufferStart(settings.enableMask);
}

static void execute(const ScopeCmd *cmd)
{
    uint16_t saved;

    switch (cmd->command)
    {
        case SCOPE_CMD_DISARM:
            state = SCOPE_STATE_IDLE;
            break;

        case SCOPE_CMD_ARM:
            state = SCOPE_STATE_IDLE;
            prepare(cmd);
            if ((cmd->trigChannel >= 1U) && (cmd->trigChannel <= SCOPE_NUM_CHANNELS) &&
                ((settings.enableMask & SCOPE_CHANNEL_BIT(cmd->trigChannel)) != 0U))
            {
                state = SCOPE_STATE_ARMED;
            }
            break;

        case SCOPE_CMD_FORCE:
            /* Armed: keep the settings. Already triggered: nothing to do. */
            saved = SCOPE_ENTER_CRITICAL();
            if (state == SCOPE_STATE_ARMED)
            {
                state = SCOPE_STATE_TRIGGERED;
            }
            SCOPE_EXIT_CRITICAL(saved);
            if (state == SCOPE_STATE_IDLE)
            {
                prepare(cmd);
                if (settings.enableMask != 0U)
                {
                    state = SCOPE_STATE_TRIGGERED;
                }
            }
            break;

        default:
            break;
    }
}

void SCOPE_probeManagerInit(void)
{
    uint16_t i;

    state = SCOPE_STATE_IDLE;
    lastSeq = 0U;
    synchronised = 0U;
    for (i = 0U; i < SCOPE_NUM_CHANNELS; i++)
    {
        seen[i] = 0U;
    }
    SCOPE_bufferStart(0U);          /* GS RAM is not initialised at boot */
}

void SCOPE_probeManagerStep(const ScopeCmd *cmd, ScopeStatus *status)
{
    if (cmd->check == SCOPE_cmdCheck(cmd))
    {
        if (synchronised == 0U)
        {
            /* Only CPU1 was restarted: do not repeat the last command. */
            synchronised = 1U;
            lastSeq = cmd->seq;
        }
        else if (cmd->seq != lastSeq)
        {
            lastSeq = cmd->seq;
            execute(cmd);
        }
    }
    status->channelMask = channel_mask();
    status->ackSeq = lastSeq;
    status->state = state;
    status->check = SCOPE_statusCheck(status);
}

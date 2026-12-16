#include "scope_buffer.h"
#include "scope_port.h"

#ifdef __TMS320C28XX__
#pragma DATA_SECTION(scopeRam, "scope_ram")
#pragma CODE_SECTION(scope_buffer_put, ".TI.ramfunc")
#endif

volatile ScopeRecord scopeRam[SCOPE_NUM_RECORDS];

static uint16_t nextRecord;
static uint16_t channelsLeft;                    /* channels still recording */
static uint16_t freeRecords[SCOPE_NUM_CHANNELS]; /* rest of each share */

void scope_buffer_start(uint32_t enableMask)
{
    uint16_t i;
    uint16_t channels = 0U;
    uint16_t share = 0U;

    for (i = 0U; i < SCOPE_NUM_RECORDS; i++)
    {
        scopeRam[i].head = 0U;
        scopeRam[i].data = 0U;
    }

    for (i = 1U; i <= SCOPE_NUM_CHANNELS; i++)
    {
        if ((enableMask & SCOPE_CHANNEL_BIT(i)) != 0U)
        {
            channels++;
        }
    }
    if (channels > 0U)
    {
        share = SCOPE_NUM_RECORDS / channels;
    }

    for (i = 1U; i <= SCOPE_NUM_CHANNELS; i++)
    {
        freeRecords[i - 1U] = ((enableMask & SCOPE_CHANNEL_BIT(i)) != 0U) ? share : 0U;
    }
    nextRecord = 0U;
    channelsLeft = channels;
}

uint16_t scope_buffer_put(uint16_t id, uint32_t data)
{
    uint16_t done;
    /* ID + data is not atomic: no other probe may run in between. */
    const uint16_t saved = SCOPE_ENTER_CRITICAL();

    if (freeRecords[id - 1U] > 0U)
    {
        scopeRam[nextRecord].head = ((uint32_t)id << 24) | (SCOPE_TICK() & 0x00FFFFFFUL);
        scopeRam[nextRecord].data = data;
        nextRecord++;
        freeRecords[id - 1U]--;
        if (freeRecords[id - 1U] == 0U)
        {
            channelsLeft--;
        }
    }
    done = (channelsLeft == 0U) ? 1U : 0U;

    SCOPE_EXIT_CRITICAL(saved);
    return done;
}

#include "ScopeBuffer.h"
#include "ScopePort.h"

#ifdef __TMS320C28XX__
#pragma DATA_SECTION(scopeRam, "scope_ram")
#pragma CODE_SECTION(SCOPE_bufferPut, ".TI.ramfunc")
#endif

volatile ScopeRecord scopeRam[SCOPE_NUM_RECORDS];

static uint16_t nextRecord;

void SCOPE_bufferStart(void)
{
    uint16_t i;

    for (i = 0U; i < SCOPE_NUM_RECORDS; i++)
    {
        scopeRam[i].head = 0U;
        scopeRam[i].data = 0U;
    }
    nextRecord = 0U;
}

uint16_t SCOPE_bufferPut(uint16_t id, uint32_t data)
{
    uint16_t done;
    /* ID + data is not atomic: no other probe may run in between. */
    const uint16_t saved = SCOPE_ENTER_CRITICAL();

    if (nextRecord < SCOPE_NUM_RECORDS)
    {
        scopeRam[nextRecord].head = ((uint32_t)id << 24) | (SCOPE_TICK() & 0x00FFFFFFUL);
        scopeRam[nextRecord].data = data;
        nextRecord++;
    }
    done = (nextRecord >= SCOPE_NUM_RECORDS) ? 1U : 0U;

    SCOPE_EXIT_CRITICAL(saved);
    return done;
}

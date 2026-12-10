/*
 * Transient recorder: access to the record buffer across the cores
 * (doc/transient_recorder.md).
 *
 * CPU1 owns the buffer, which lies in GSx RAM (.ebss -> RAMGS_DATA in the
 * C2000 blockset linker file). CPU1 publishes its address over IPC; CPU2 reads
 * it directly: the GSx RAM blocks that CPU1 owns (GSxMSEL = CPU1) are
 * readable by CPU2 (read only, no write).
 *
 * Used only in generated code (MATLAB Function blocks call these through
 * coder.ceval when generating code; in simulation they are not called).
 */
#ifndef TREC_GSRAM_H
#define TREC_GSRAM_H

#include "rtwtypes.h"

/* Start and end (exclusive) of the GSx RAM blocks GS0..GS15 on the F2837xD. */
#define TREC_GSRAM_START 0x0000C000UL
#define TREC_GSRAM_END   0x0001C000UL

/* Address of the first buffer word, as a number (C28x data addresses: 22 bit). */
static __inline uint32_T trec_address(const uint16_T *buffer)
{
    return (uint32_T)buffer;
}

/* One 16-bit word at an address in the other core's GSx RAM. */
static __inline uint16_T trec_read_word(uint32_T address)
{
    return *(const volatile uint16_T *)address;
}

#endif

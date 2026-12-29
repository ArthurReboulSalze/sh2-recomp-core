#ifndef SH2_RECOMP_SH7604_DMAC_H
#define SH2_RECOMP_SH7604_DMAC_H

#include "sh2_recomp/step.h"

enum { SH7604_DMAC_CHANNELS = 2, SH7604_DMAC_NONE = SH7604_DMAC_CHANNELS };

typedef struct {
    uint32_t source, destination, count, read_latch[4];
    uint16_t control;
    uint8_t vector, request_source;
    uint8_t accesses_done; /* Bus accesses made in the unit under way. */
    bool end_read;
} Sh7604DmaChannel;

typedef struct {
    Sh7604DmaChannel channels[SH7604_DMAC_CHANNELS];
    uint8_t operation, operation_read, last_channel;
} Sh7604Dmac;

#ifdef __cplusplus
extern "C" {
#endif
bool sh7604_dmac_read(Sh7604Dmac *dma, uint32_t address, unsigned size, uint32_t *value);
bool sh7604_dmac_write(Sh7604Dmac *dma, uint32_t address, unsigned size, uint32_t value);
/* Each bit in requests represents a pending request on that channel's
 * selected peripheral input. Auto-request channels need no external bit. */
unsigned sh7604_dmac_next(const Sh7604Dmac *dma, unsigned requests);
/* Transfer one dual-address byte, word, long or 16-byte unit. When the bus
 * waits, the accesses already made and their data are kept, and the next
 * call goes on from there. The board owns bus ordering and timing. */
Sh2BusResult sh7604_dmac_step(Sh7604Dmac *dma, unsigned channel, const Sh2Bus *bus, void *user);
#ifdef __cplusplus
}
#endif

#endif

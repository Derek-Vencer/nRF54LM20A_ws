#ifndef NRF54LM20A_DEBUG_WIRE_H
#define NRF54LM20A_DEBUG_WIRE_H
#include <stddef.h>
#include <stdint.h>
#define NRF54LM20A_DEBUG_REPORT 64u
#define NRF54LM20A_DEBUG_PAYLOAD 56u
#define NRF54LM20A_DEBUG_RECORD 1024u
#define NRF54LM20A_DEBUG_START 1u
#define NRF54LM20A_DEBUG_END 2u
#define NRF54LM20A_DEBUG_TRUNCATED 4u
/* Binary framing v1. One record per contiguous sequence of fragments.
 * Return bytes encoded, or zero without modifying out on invalid input. */
size_t nrf54lm20a_debug_encode(uint8_t out[NRF54LM20A_DEBUG_REPORT],
    const uint8_t *record, size_t length, size_t offset, uint16_t seq, int truncated);
#endif

#include "debug_wire.h"
#include <string.h>

size_t nrf54lm20a_debug_encode(uint8_t out[NRF54LM20A_DEBUG_REPORT],
    const uint8_t *record, size_t length, size_t offset, uint16_t seq, int truncated)
{
    if (!out || !record || !length || length > NRF54LM20A_DEBUG_RECORD ||
        offset >= length || offset % NRF54LM20A_DEBUG_PAYLOAD) return 0;
    size_t n = length - offset;
    if (n > NRF54LM20A_DEBUG_PAYLOAD) n = NRF54LM20A_DEBUG_PAYLOAD;
    uint8_t flags = offset == 0 ? NRF54LM20A_DEBUG_START : 0;
    if (n == length - offset) {
        flags |= NRF54LM20A_DEBUG_END;
        if (truncated) flags |= NRF54LM20A_DEBUG_TRUNCATED;
    }
    memset(out, 0, NRF54LM20A_DEBUG_REPORT);
    out[0] = 0xa5; out[1] = 0x5a; out[2] = 1; out[3] = flags;
    out[4] = (uint8_t)seq; out[5] = (uint8_t)(seq >> 8);
    out[6] = (uint8_t)n;
    memcpy(out + 8, record + offset, n);
    return n;
}

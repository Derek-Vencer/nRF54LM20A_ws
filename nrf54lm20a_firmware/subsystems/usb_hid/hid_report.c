#include "hid_report.h"
#include <errno.h>
#include <stddef.h>
#include <string.h>

/* HID report protocol only; no boot-protocol claim, no Report ID. */
const uint8_t nrf54lm20a_nkro_descriptor[] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, /* Generic Desktop / Keyboard */
    0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, /* Modifier usages */
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x19, 0x04, 0x29, 0xdf,             /* 220 keyboard usages */
    0x75, 0x01, 0x95, 0xdc, 0x81, 0x02,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x03, /* Four constant padding bits */
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, /* Keyboard LEDs */
    0x75, 0x01, 0x95, 0x05, 0x91, 0x02,
    0x75, 0x03, 0x95, 0x01, 0x91, 0x03, /* Three constant padding bits */
    0xc0
};
const uint16_t nrf54lm20a_nkro_descriptor_size = sizeof(nrf54lm20a_nkro_descriptor);

static bool pressed(const struct nrf54lm20a_key_state *keys, unsigned int usage)
{
    return (keys->bits[usage / 32u] & (UINT32_C(1) << (usage % 32u))) != 0u;
}

int nrf54lm20a_nkro_encode(const struct nrf54lm20a_key_state *keys,
                        uint8_t out[NRF54LM20A_NKRO_SIZE])
{
    uint8_t next[NRF54LM20A_NKRO_SIZE] = {0};
    if (!keys || !out) return -EINVAL;
    if ((keys->bits[0] & UINT32_C(0x0f)) ||
        (keys->bits[7] & UINT32_C(0xffffff00))) return -ERANGE;
    for (unsigned int u = 0xe0; u <= 0xe7; ++u)
        if (pressed(keys, u)) next[0] |= (uint8_t)(1u << (u - 0xe0));
    for (unsigned int u = 4; u <= 0xdf; ++u) {
        unsigned int bit = u - 4u;
        if (pressed(keys, u)) next[1u + bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    }
    memcpy(out, next, sizeof(next));
    return 0;
}

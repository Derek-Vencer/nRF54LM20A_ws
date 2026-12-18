#ifndef NRF54LM20A_HID_REPORT_H
#define NRF54LM20A_HID_REPORT_H
#include <stdint.h>
#include "matrix_filter.h"

#define NRF54LM20A_NKRO_SIZE 29u
#define NRF54LM20A_LED_MASK 0x1fu
extern const uint8_t nrf54lm20a_nkro_descriptor[];
extern const uint16_t nrf54lm20a_nkro_descriptor_size;

/* No report ID. Byte 0 = modifiers E0..E7; bytes 1..28 = usages
 * 04..DF, LSB first, final four bits padding. Output: one LED byte.
 * Reject bits 00..03 and E8..FF, leaving output unchanged on error. */
int nrf54lm20a_nkro_encode(const struct nrf54lm20a_key_state *keys,
                        uint8_t out[NRF54LM20A_NKRO_SIZE]);
int nrf54lm20a_hid_selftest(void);
#endif

#ifndef NRF54LM20A_BLE_REPORT_H
#define NRF54LM20A_BLE_REPORT_H
#include "matrix_filter.h"
#define NRF54LM20A_BLE_KBD_SIZE 8u
extern const uint8_t nrf54lm20a_ble_report_map[];
extern const uint16_t nrf54lm20a_ble_report_map_size;
/* Eight-byte keyboard report, no Report ID. More than six non-modifier
 * usages produce ErrorRollOver in all six array slots. */
int nrf54lm20a_ble_encode(const struct nrf54lm20a_key_state *keys,
                       uint8_t out[NRF54LM20A_BLE_KBD_SIZE]);
int nrf54lm20a_ble_selftest(void);
#endif

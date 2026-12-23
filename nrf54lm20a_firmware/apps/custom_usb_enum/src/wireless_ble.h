#ifndef NRF54LM20A_WIRELESS_BLE_H
#define NRF54LM20A_WIRELESS_BLE_H
#include <stdbool.h>
#include <stdint.h>
#include "wireless_channel_policy.h"

/* Main-loop API. BLE callbacks only update connection/notification state. */
int wireless_ble_init(void);
bool wireless_ble_available(void);
void wireless_ble_enable(bool enabled);
void wireless_ble_request(enum wl_ch_event event,uint8_t channel);
void wireless_ble_service(void);
bool wireless_ble_ready(void);
uint32_t wireless_ble_epoch(void);
uint8_t wireless_ble_leds(void);
int wireless_ble_pair_success(void); /* -1 or zero-based channel */
int wireless_ble_send(const uint8_t *canonical,unsigned int len);
#endif

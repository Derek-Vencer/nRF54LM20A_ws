#ifndef NRF54LM20A_WIRELESS_BLE_H
#define NRF54LM20A_WIRELESS_BLE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "wireless_channel_policy.h"

/* Main-loop API. BLE callbacks only update connection/notification state. */
int wireless_ble_init(void);
int wireless_ble_factory_reset(void);
int wireless_ble_bond_status(uint8_t out[32]);
int wireless_ble_host_api(const uint8_t *q,size_t len,uint8_t out[32],bool ble);
void wireless_ble_config_service(void);
void wireless_ble_test_event(uint8_t type,uint8_t a,uint8_t b,uint8_t d);
bool wireless_ble_available(void);
int wireless_ble_factory_error(void);
void wireless_ble_enable(bool enabled);
void wireless_ble_request(enum wl_ch_event event,uint8_t channel);
void wireless_ble_service(void);
bool wireless_ble_ready(void);
/* HID only: never gate the encrypted configuration/BAS/DFU transport. */
bool wireless_ble_hid_ready(void);
bool wireless_ble_dfu_link(uint32_t epoch,uint8_t slot);
uint32_t wireless_ble_epoch(void);
uint8_t wireless_ble_leds(void);
int wireless_ble_pair_success(void); /* -1 pending, -2 failure, or zero-based channel */
int wireless_ble_send(const uint8_t *canonical,unsigned int len);
#endif

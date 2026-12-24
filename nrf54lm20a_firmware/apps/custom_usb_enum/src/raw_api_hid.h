#ifndef NRF54LM20A_RAW_API_HID_H
#define NRF54LM20A_RAW_API_HID_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
int raw_api_transport_dispatch(const uint8_t *q,size_t len,uint8_t out[32],bool ble);
int raw_api_hid_register(void);
void raw_api_hid_invalidate(void);
void raw_api_hid_service(bool active);
void raw_api_hid_status(void);
bool raw_api_hid_tx_idle(void);
#endif

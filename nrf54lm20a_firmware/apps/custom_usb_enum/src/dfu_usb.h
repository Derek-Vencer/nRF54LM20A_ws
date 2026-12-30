#ifndef NRF54LM20A_DFU_USB_H
#define NRF54LM20A_DFU_USB_H
#include "dfu_package.h"
void dfu_usb_init(void);
void dfu_usb_service(bool link,bool tx_idle,uint32_t epoch);
bool dfu_usb_locked(void);
/* BLE trial is tied to the saved, previously bonded identity. */
bool dfu_ble_keep_radio(void);
uint8_t dfu_ble_trial_slot(void);
int dfu_ble_api(const uint8_t *q,size_t len,uint8_t out[32],uint32_t epoch,uint8_t slot);
#define DFU_BLE_MAX_DATA 224u
bool dfu_usb_input_owned(void);
int dfu_usb_api(const uint8_t *q,size_t len,uint8_t out[32]);
/* Actual current USB configuration/epoch, provided by main.c. */
bool dfu_lab_link_ok(uint32_t epoch);
bool dfu_lab_keyboard_idle(void);
/* Main-thread only; refresh actual GPIO and power measurements between BLE
 * flash operations, without dispatching a second API command. */
void dfu_lab_power_service(void);
#endif

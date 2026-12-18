#ifndef NRF54LM20A_DFU_USB_H
#define NRF54LM20A_DFU_USB_H
#include "dfu_package.h"
void dfu_usb_init(void);
void dfu_usb_service(bool link,bool tx_idle,uint32_t epoch);
bool dfu_usb_locked(void);
bool dfu_usb_input_owned(void);
int dfu_usb_api(const uint8_t *q,size_t len,uint8_t out[32]);
/* Actual current USB configuration/epoch, provided by main.c. */
bool dfu_lab_link_ok(uint32_t epoch);
bool dfu_lab_keyboard_idle(void);
#endif

#ifndef NRF54_LAMP_USB_H
#define NRF54_LAMP_USB_H
#include "rgb_fx.h"
int lamp_usb_register(void);
void lamp_usb_link(bool allowed);
bool lamp_usb_active(void);
bool lamp_usb_snapshot(struct fx_image *image);
#endif

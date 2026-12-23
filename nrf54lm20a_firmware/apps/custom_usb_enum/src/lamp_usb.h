#ifndef NRF54_LAMP_USB_H
#define NRF54_LAMP_USB_H
#include "lamp_array.h"
int lamp_usb_register(void);
void lamp_usb_link(bool allowed);
bool lamp_usb_active(void);
bool lamp_usb_snapshot(struct fx_image *image,uint32_t *seq);
void lamp_usb_diag_colors(const struct fx_image *image,uint32_t rgb[LAMP_DIAG_POINTS]);
void lamp_usb_diag_info(bool map);
#endif

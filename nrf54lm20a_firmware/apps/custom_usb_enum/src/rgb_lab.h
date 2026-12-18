#ifndef NRF54LM20A_RGB_LAB_H
#define NRF54LM20A_RGB_LAB_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "rgb_fx_lab.h"
#define RGB_INFO 0xe0u
#define RGB_PROBE 0xe1u
#define RGB_PIXEL 0xe2u
#define RGB_OFF 0xe3u
#define RGB_STATIC 0xe4u
#define RGB_MULTI 0xe5u
void rgb_lab_init(void);
void rgb_lab_factory_reset(void);
void rgb_lab_profile_changed(unsigned int profile);
bool rgb_lab_dfu_paused(void);
void rgb_lab_off(void);
bool rgb_lab_quiet(void);
void rgb_lab_request_saved_restore(void);
void rgb_lab_usb_epoch(bool retain,bool locked);
void rgb_lab_service(bool link,bool idle,bool locked,bool retain);
int rgb_lab_api(const uint8_t *q,size_t len,uint8_t out[32],bool idle,bool locked);
#endif


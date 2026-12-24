#ifndef NRF54LM20A_RAW_API_H
#define NRF54LM20A_RAW_API_H
#include <stddef.h>
#include "profile_keymap.h"
#define RAW_API_SIZE 32u
#define RAW_API_VERSION 0x01u
#define RAW_API_PROFILE_SET 0x60u
#define RAW_API_PROFILE_GET 0x68u
#define RAW_API_LAYER_SET 0x61u
#define RAW_API_LAYER_GET 0x69u
#define RAW_API_KEY_SET 0x62u
#define RAW_API_KEY_GET 0x70u
#define RAW_API_KEY_BATCH 0x71u
#define RAW_API_SLOT_BITMAP 0x72u
#define RAW_API_BATCH_MAX 12u
#define RAW_API_SOCD_GET 0xb2u
#define RAW_API_SOCD_SET 0xb3u
#define RAW_API_SOCD_CLEAR 0xb4u
/* Main-loop owner. 1=reply, 0=valid no reply (SET), negative errno=reject.
 * Wire profile 1..3; layer 0..2; row=R 0..16, col=S 0..7.
 * No EEPROM/flash, RF, reset, bootloader, RGB or macro side effects. */
int raw_api_dispatch(struct km_state *k,const char *version,
                     const uint8_t *request,size_t len,
                     uint8_t response[RAW_API_SIZE]);
int raw_api_selftest(void);
#endif

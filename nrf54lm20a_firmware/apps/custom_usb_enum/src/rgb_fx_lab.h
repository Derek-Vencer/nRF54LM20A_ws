#ifndef NRF54LM20A_RGB_FX_LAB_H
#define NRF54LM20A_RGB_FX_LAB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rgb_fx.h"
#define RGB_LOCK_CONFIG 0xf0u
void rgb_fx_host_changed(void);
void rgb_fx_channel_indicator(bool active,bool on,uint8_t r,uint8_t s);
void rgb_fx_lock_sync(unsigned int profile,uint8_t mask,uint8_t targets[FX_S][FX_R]);
bool rgb_fx_lock_active(void);
bool rgb_fx_lock_start_needed(void);
int rgb_fx_lock_api(const uint8_t *q,size_t len,uint8_t out[32],bool can_save);
#define RGB_FX_SET 0xe6u
#define RGB_FX_INFO 0xe7u
#define RGB_FX_PIXEL 0xe8u
#define RGB_FX_BIND 0xe9u
#define RGB_FX_POWER_GET 0xeau
#define RGB_FX_POWER_SET 0xebu
#define RGB_FX_KEYPRESS 0xecu
#define RGB_FX_SETTINGS 0xedu
#define RGB_FX_PIXEL_GET 0xeeu
#define RGB_FX_DFU_PAUSE 0xefu
void rgb_fx_reset_notice(void);
void rgb_fx_user_off(void);
void rgb_fx_load_settings(unsigned int profile);
bool rgb_fx_select_profile(unsigned int profile);
bool rgb_fx_profile_guard(const uint8_t *q,size_t len);
bool rgb_fx_boot(void);
bool rgb_fx_quiet(void);
bool rgb_fx_running(void);
bool rgb_fx_resumable(void);
void rgb_fx_stop(void);
void rgb_fx_keys(const uint32_t stable[8]);
int rgb_fx_api(const uint8_t *q,size_t len,uint8_t out[32],
               bool available,bool can_start);
#endif

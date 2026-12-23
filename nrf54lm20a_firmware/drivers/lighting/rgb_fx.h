#ifndef NRF54LM20A_RGB_FX_H
#define NRF54LM20A_RGB_FX_H
#include <stdbool.h>
#include <stdint.h>
#define FX_CHIPS 3u
#define FX_GROUPS 6u
#define FX_SWITCHES 12u
#define FX_ROWS 18u
#define FX_BYTES 18u
#define FX_R 17u
#define FX_S 8u
#define FX_RIPPLE_CAP 128u
#define FX_RIPPLE_LIFE_MS 1600u
enum fx_mode {FX_OFF,FX_STATIC,FX_BREATH,FX_CYCLE,FX_WAVE,FX_REACTIVE,FX_RIPPLE,FX_CUSTOM};
struct fx_color {uint8_t r,g,b;};
struct fx_config {uint8_t mode,scope,pct,r,g,b,fps,fast;uint16_t period;};
/* E9 overrides trigger only: 0=factory, 1=explicit, 2=disabled.
 * Legacy x/y arguments are accepted but never change physical geometry. */
struct fx_binding {uint8_t r,s,x,y,valid;};
struct fx_scene {
    struct fx_color custom[FX_CHIPS][FX_GROUPS][FX_SWITCHES];
    struct fx_binding layout[FX_CHIPS][FX_GROUPS][FX_SWITCHES];
    uint32_t press[FX_S][FX_R];
};
/* Each rising edge is independent, including repeat presses of one key. */
struct fx_press_event {uint32_t at;uint8_t r,s;};
struct fx_ripple {uint32_t at;uint16_t x,y;};
struct fx_ripple_bank {struct fx_ripple wave[FX_RIPPLE_CAP];unsigned int count;uint32_t dropped;};
struct fx_image {uint8_t row[FX_CHIPS][FX_ROWS][FX_BYTES];};
#define FX_PCT_Q8_MAX 25600u
struct fx_power_config {uint16_t timeout,down_ms,up_ms;uint8_t standby_pct;};
struct fx_fade {uint16_t from,to;uint32_t at;uint16_t duration;};
bool fx_power_valid(const struct fx_power_config *p);
uint16_t fx_fade_value(const struct fx_fade *f,uint32_t now);
void fx_fade_target(struct fx_fade *f,uint16_t target,uint16_t duration,uint32_t now);
uint32_t fx_phase_step(uint32_t phase,uint32_t delta,unsigned int period,bool reverse);
void fx_render_phase(struct fx_image *out,const struct fx_scene *scene,
                     const struct fx_ripple_bank *bank,const struct fx_config *c,
                     uint32_t now,uint32_t phase,uint16_t pct_q8);
bool fx_config_valid(const struct fx_config *c);
unsigned int fx_row_bytes(unsigned int chip);
void fx_ripple_prune(struct fx_ripple_bank *bank,uint32_t now);
bool fx_ripple_add(struct fx_ripple_bank *bank,const struct fx_scene *scene,
                   struct fx_press_event event,uint32_t now);
uint32_t fx_ripple_level(const struct fx_ripple_bank *bank,unsigned int x,unsigned int y,uint32_t now);
uint32_t fx_chip_load(const struct fx_image *image,unsigned int chip);
bool fx_limit_frame(struct fx_image *image);
bool fx_lock_overlay(struct fx_image *image,uint8_t targets[FX_S][FX_R]);
/* Exclusive channel indicator: black background, one physical key blue. */
bool fx_channel_frame(struct fx_image *image,bool on,uint8_t r,uint8_t s);
void fx_render(struct fx_image *out,const struct fx_scene *scene,
               const struct fx_ripple_bank *bank,const struct fx_config *c,uint32_t now,uint32_t elapsed);
/* Overlay is independent of general FX and never changes its phase. */
#define FX_KEYPRESS_PCT 80u
#define FX_SETTINGS_BYTES (25u+6u*FX_CHIPS*FX_GROUPS*FX_SWITCHES)
struct fx_keypress_config {uint8_t enabled,mode,speed,r,g,b;}; /* mode 1 reactive, 2 ripple; speed index 0..4 */
struct fx_keypress_event {uint32_t at;uint16_t x,y;uint8_t r,s;struct fx_keypress_config cfg;};
struct fx_keypress_bank {struct fx_keypress_event event[FX_RIPPLE_CAP];unsigned int count;uint32_t dropped;};
struct fx_saved {struct fx_config general;struct fx_power_config power;struct fx_keypress_config keypress;uint8_t enabled,reverse;};
bool fx_keypress_valid(const struct fx_keypress_config *cfg);
void fx_keypress_prune(struct fx_keypress_bank *bank,uint32_t now);
bool fx_keypress_add(struct fx_keypress_bank *bank,const struct fx_scene *scene,const struct fx_keypress_config *cfg,struct fx_press_event e,uint32_t now);
void fx_keypress_mix(struct fx_image *out,const struct fx_scene *scene,const struct fx_keypress_bank *bank,uint32_t now);
void fx_settings_defaults(struct fx_saved *s,struct fx_scene *scene);
void fx_settings_pack(uint8_t data[FX_SETTINGS_BYTES],const struct fx_saved *s,const struct fx_scene *scene);
bool fx_settings_unpack(const uint8_t data[FX_SETTINGS_BYTES],struct fx_saved *s,struct fx_scene *scene);
#endif

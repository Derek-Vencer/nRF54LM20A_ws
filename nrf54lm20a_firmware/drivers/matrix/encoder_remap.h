#ifndef NRF54LM20A_ENCODER_REMAP_H
#define NRF54LM20A_ENCODER_REMAP_H
#include "profile_keymap.h"
#include <stddef.h>
/* Four previously unpopulated coordinates, opt-in board lab only.
 * They are virtual rotation slots, not physical switches. */
#define KM_ROTARY_R 16u
#define KM_ROTARY_S_COUNT 4u
#define KM_ROTARY_SLOT(index,step) ((index)*2u+((step)>0?0u:1u))
bool km_rotary_valid(km_action a,unsigned int layer);
km_action km_rotary_resolve(const struct km_state *k,unsigned int index,int step);
/* Validate compiled defaults at reserved virtual coordinates. */
bool km_rotary_defaults_ok(const struct km_state *k);
/* Build one press snapshot from an unchanged keyboard/consumer base.
 * Return 30 or KM_MEDIA_REPORT_SIZE for a pulse, 0 for NONE/held, negative for invalid.
 * Caller queues the corresponding unchanged base as its release. */
int km_rotary_press(km_action a,const uint8_t kb[30],const uint8_t media[KM_MEDIA_REPORT_SIZE],uint8_t out[30]);
#endif

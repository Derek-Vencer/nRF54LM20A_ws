#ifndef NRF54LM20A_TOGGLE_KEY_H
#define NRF54LM20A_TOGGLE_KEY_H
#include "profile_keymap.h"
#include <stddef.h>
#define KM_TG_COUNT 128u
#define KM_TG_ENTRY 6u
#define KM_TG_RECORD_SIZE (12u+KM_TG_COUNT*KM_TG_ENTRY)
#define KM_TG_GET 0xc4u
#define KM_TG_SET 0xc5u
#define KM_TG_CLEAR 0xc6u
#define KM_TG_INFO 0xc7u
#define KM_TG_RELEASE 0xc8u
/* Entry: P(1..3), L, R, S, keyboard usage BE16. All zero means empty. */
struct km_tg_table { uint8_t slots[KM_TG_COUNT][KM_TG_ENTRY]; };
struct km_toggle {
    struct km_tg_table config,stage;
    bool active[KM_TG_COUNT];
    struct nrf54lm20a_matrix_frame triggers;
    uint32_t on_count,off_count;
};
struct km_modtap;
typedef int (*km_tg_save_fn)(void *ctx,const struct km_tg_table *table);
void km_tg_reset(struct km_toggle *t);
unsigned int km_tg_active(const struct km_toggle *t);
bool km_tg_conflict(const struct km_tg_table *t,const uint8_t e[4]);
int km_tg_find(const struct km_toggle *t,const struct km_state *k,unsigned int r,unsigned int s);
void km_tg_press(struct km_toggle *t,unsigned int i,unsigned int r,unsigned int s);
void km_tg_release(struct km_toggle *t,unsigned int r,unsigned int s);
void km_tg_merge(const struct km_toggle *t,struct km_output *o);
int km_tg_encode(const struct km_tg_table *t,uint32_t epoch,uint8_t *out,size_t len);
int km_tg_decode(struct km_tg_table *t,uint32_t *epoch,const uint8_t *in,size_t len);
int km_tg_api(struct km_modtap *m,const struct km_state *k,const uint8_t *q,size_t len,uint8_t out[32],
              bool idle,bool storage,km_tg_save_fn save,void *ctx);
#endif

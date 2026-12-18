#ifndef NRF54LM20A_MOD_TAP_H
#define NRF54LM20A_MOD_TAP_H
#include "profile_keymap.h"
#include "toggle_key.h"
#include <stddef.h>
#define KM_MT_COUNT 128u
#define KM_MT_ENTRY 11u
#define KM_MT_RECORD_SIZE (12u+KM_MT_COUNT*KM_MT_ENTRY)
#define KM_MT_MIN_MS 10u
#define KM_MT_MAX_MS 5000u
#define KM_MT_GET 0xc0u
#define KM_MT_SET 0xc1u
#define KM_MT_CLEAR 0xc2u
#define KM_MT_INFO 0xc3u
/* Entry: P(1..3),L,R,S,Hold BE16,Click BE16,term LE16,interrupt(0/1).
 * Empty = all zero. A separate overlay avoids incompatible keymap actions. */
struct km_mt_table { uint8_t slots[KM_MT_COUNT][KM_MT_ENTRY]; };
struct km_mt_key { uint32_t since; uint8_t index,phase; };
struct km_modtap {
    struct km_mt_table config,stage;
    struct km_toggle toggle;
    struct km_mt_key key[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R];
    uint8_t taps[NRF54LM20A_MATRIX_S*NRF54LM20A_MATRIX_R];
    unsigned int tap_count,pending;
    uint32_t clicked,held,late,skipped;
};
typedef int (*km_mt_save_fn)(void *ctx,const struct km_mt_table *table);
void km_mt_init(struct km_modtap *m);
void km_mt_reset(struct km_modtap *m);
bool km_mt_table_valid(const struct km_mt_table *t);
bool km_mt_conflict(const struct km_mt_table *t,const uint8_t endpoint[4]);
bool km_mt_socd_conflict(const struct km_state *k,const uint8_t endpoint[4]);
int km_mt_find(const struct km_modtap *m,const struct km_state *k,unsigned int r,unsigned int s);
km_action km_mt_down(struct km_modtap *m,unsigned int index,unsigned int r,unsigned int s,uint32_t now,bool other);
void km_mt_up(struct km_modtap *m,unsigned int r,unsigned int s,uint32_t now);
void km_mt_promote(struct km_modtap *m,struct km_state *k,const struct nrf54lm20a_matrix_frame *f,uint32_t now,bool other);
int km_mt_encode(const struct km_mt_table *t,uint32_t epoch,uint8_t *out,size_t len);
int km_mt_decode(struct km_mt_table *t,uint32_t *epoch,const uint8_t *in,size_t len);
int km_mt_api(struct km_modtap *m,const struct km_state *k,const uint8_t *q,size_t len,uint8_t out[32],
              bool idle,bool storage,km_mt_save_fn save,void *ctx);
#endif

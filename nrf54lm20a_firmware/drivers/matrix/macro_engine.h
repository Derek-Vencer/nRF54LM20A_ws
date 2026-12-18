#ifndef NRF54LM20A_MACRO_ENGINE_H
#define NRF54LM20A_MACRO_ENGINE_H
#include "profile_keymap.h"
#include <stddef.h>
#define KM_MACRO_COUNT 10u
#define KM_MACRO_STEPS 180u
#define KM_MACRO_STEP_SIZE 6u
#define KM_MACRO_IDLE 255u
#define KM_MACRO_RECORD_MAX (16u+KM_MACRO_STEPS*KM_MACRO_STEP_SIZE)
#define KM_MACRO_CMD_INFO 0xa0u
#define KM_MACRO_CMD_READ 0xa1u
#define KM_MACRO_CMD_FIELD 0xa2u
#define KM_MACRO_CMD_DELETE 0xa3u
#define KM_MACRO_CMD_TXN 0xa4u
#define KM_MACRO_CMD_STATUS 0xa5u
struct km_macro_slot {
    uint8_t count;
    uint8_t steps[KM_MACRO_STEPS][KM_MACRO_STEP_SIZE];
};
struct km_macro {
    struct km_macro_slot slots[KM_MACRO_COUNT],stage;
    struct nrf54lm20a_key_state keys;
    uint32_t media,rng,started,completed,cancelled,skipped;
    int64_t due_ms,edit_deadline;
    uint8_t active,pos,editing;
};
typedef int (*km_macro_save_fn)(void *ctx,unsigned int index,const struct km_macro_slot *slot);
void km_macro_init(struct km_macro *m);
void km_macro_cancel(struct km_macro *m);
void km_macro_reset(struct km_macro *m);
bool km_macro_step_valid(const uint8_t step[6]);
bool km_macro_slot_valid(const struct km_macro_slot *slot);
bool km_macro_start(struct km_macro *m,unsigned int index,int64_t now,uint32_t seed);
/* One due event per drained HID service; completion releases only macro keys. */
bool km_macro_tick(struct km_macro *m,int64_t now);
void km_macro_merge(const struct km_macro *m,struct km_output *out);
int km_macro_encode(const struct km_macro_slot *slot,unsigned int index,uint32_t epoch,uint8_t *out,size_t cap);
int km_macro_decode(struct km_macro_slot *slot,unsigned int index,uint32_t *epoch,const uint8_t *in,size_t len);
/* All A0..A5 replies are 32 bytes, FA/command prefix. A4 transaction
 * mandatory for changes; old A2 without BEGIN cannot change live data. */
int km_macro_api(struct km_macro *m,const uint8_t *q,size_t len,uint8_t out[32],
                 bool idle,int64_t now,km_macro_save_fn save,void *ctx);
#endif

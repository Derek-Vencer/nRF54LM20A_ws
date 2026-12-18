#ifndef NRF54LM20A_KEYMAP_STORE_H
#define NRF54LM20A_KEYMAP_STORE_H
#include <stddef.h>
#include "profile_keymap.h"

#define KM_STORE_DATA_SIZE (2u*KM_PROFILES*KM_LAYERS*NRF54LM20A_MATRIX_S*NRF54LM20A_MATRIX_R)
#define KM_STORE_V1_SIZE (16u+KM_STORE_DATA_SIZE+4u)
#define KM_STORE_SIZE (KM_STORE_V1_SIZE+KM_SOCD_TABLE_SIZE)
#define KM_STORE_DELAY_MS 2000
#define KM_STORE_RETRY_MS 5000
/* load: 0=blank, 1=loaded, 2=invalid/error. Profile on wire 1..3, 0=none.
 * read returns exact record length or negative errno; write returns record
 * length, 0 for unchanged, or negative errno. Single main-loop owner. */
struct km_store {
    bool ready,dirty,blocked;
    uint8_t load,stored_profile,failures;
    int error;
    uint32_t writes;
    int64_t due_ms;
    int (*write)(const uint8_t *data,size_t len);
    _Alignas(16) uint8_t record[KM_STORE_SIZE];
};
#define KM_LAYER_RECORD_SIZE (5u+KM_PROFILES)
int km_layer_record_encode(const struct km_state *k,uint8_t out[KM_LAYER_RECORD_SIZE]);
int km_layer_record_decode(struct km_state *k,const uint8_t *data,size_t len);
int km_store_encode(const struct km_state *k,uint8_t *out,size_t len);
int km_store_decode(struct km_state *k,const uint8_t *data,size_t len);
int km_store_init(struct km_store *s,struct km_state *k,int mount_rc,
    int (*read)(uint8_t *,size_t),int (*write)(const uint8_t *,size_t));
void km_store_changed(struct km_store *s,int64_t now_ms);
/* 1=saved (or already identical), 0=not due/not idle, negative=failed. */
int km_store_service(struct km_store *s,const struct km_state *k,int64_t now_ms,bool idle);
/* Write defaults before the caller changes RAM. Explicit recovery from bad record. */
int km_store_factory(struct km_store *s,const struct km_state *defaults);
int km_store_selftest(void);
#endif

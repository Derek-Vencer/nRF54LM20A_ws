#ifndef NRF54LM20A_PROFILE_KEYMAP_H
#define NRF54LM20A_PROFILE_KEYMAP_H
#include "matrix_filter.h"
#include "socd.h"
#define KM_PROFILES 3u
#define KM_LAYERS 3u
#define KM_LAYER_AUTO 0xffu
#define KM_NONE 0u
#define KM_TRANSPARENT 0xffffu
#define KM_CONSUMER(n) (0x1000u | (n))
#define KM_CONSUMER_COUNT 28u
#define KM_MEDIA_REPORT_SIZE 3u
#define KM_MEDIA_REPORT_ID 2u
#define KM_LAYER(n) (0x2000u | (n))
#define KM_PROFILE_NEXT 0x3000u
#define KM_PROFILE_SELECT(n) (0x3000u | (n))
#define KM_LOCAL(n) (0x4000u | (n))
#define KM_NKRO_TOGGLE KM_LOCAL(0x13u) /* device-wide preference, not a USB usage */
#define KM_BT1 KM_LOCAL(0x14u)
#define KM_BT2 KM_LOCAL(0x15u)
#define KM_BT3 KM_LOCAL(0x16u)
#define KM_BT4 KM_LOCAL(0x17u)
#define KM_RF  KM_LOCAL(0x18u)
#define KM_IS_WIRELESS_CHANNEL(a) ((a)>=KM_BT1&&(a)<=KM_RF)
#define KM_MACRO(n) (0x5000u | (n))
#define KM_IS_MACRO(a) ((a)>=KM_MACRO(1)&&(a)<=KM_MACRO(10))
typedef uint16_t km_action;
typedef km_action km_layers[KM_LAYERS][NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R];
struct km_output { struct nrf54lm20a_key_state keys; uint32_t media; struct nrf54lm20a_matrix_frame suppressed; };
struct km_state {
    km_layers map[KM_PROFILES];
    km_action held[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R];
    struct nrf54lm20a_matrix_frame previous;
    uint8_t profile, layers, forced_layer;
    uint8_t preferred_layer[KM_PROFILES]; /* explicit selection, never transient Fn */
    struct km_socd socd;
    uint32_t macro_epoch; /* persisted generation; zero means no macro bank */
};
typedef void (*km_edge_fn)(unsigned int r, unsigned int s, bool down,
                           km_action action, unsigned int profile, unsigned int layers);
int km_init(struct km_state *k, const km_layers defaults);
int km_init_profiles(struct km_state *k, const km_layers defaults[KM_PROFILES]);
/* Factory-only: locate physical number keys by their base-layer usages.
 * Validate all 15 locations before changing anything. */
int km_wireless_factory_defaults(struct km_state *k);
/* Upgrade only transparent physical Layer 1 number slots using immutable
 * board defaults; never replace explicit remaps or duplicate a moved action. */
int km_wireless_migrate_defaults(struct km_state *k,const km_layers defaults[KM_PROFILES]);
km_action km_resolve(const struct km_state *k,unsigned int s,unsigned int r);
bool km_action_valid(km_action a,unsigned int layer);
bool km_is_profile_action(km_action a);
/* Shared consumer action table. Bits 0..5 retain existing meanings. */
int km_consumer_bit(km_action a);
/* One 16-bit Consumer usage at a time, retain the current usage while held. */
uint16_t km_consumer_select(uint32_t mask,uint16_t previous);
int km_set(struct km_state *k, unsigned int p, unsigned int l, unsigned int s, unsigned int r, km_action a);
void km_reset(struct km_state *k);
/* Lab override: 0..2 selects an effective mask, 0xff restores physical Fn. */
int km_select_profile(struct km_state *k,unsigned int profile);
int km_set_active_layer(struct km_state *k, unsigned int layer);
int km_update(struct km_state *k, const struct nrf54lm20a_matrix_frame *frame,
              struct km_output *out, km_edge_fn emit);
struct km_modtap;
int km_update_modtap(struct km_state *k,const struct nrf54lm20a_matrix_frame *frame,
                     struct km_output *out,km_edge_fn emit,struct km_modtap *mt,uint32_t now_ms);
int km_selftest(void);
#endif

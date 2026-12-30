#ifndef NRF54LM20A_KEYMAP_NV_H
#define NRF54LM20A_KEYMAP_NV_H
#include "keymap_store.h"
#include "macro_engine.h"
#include "mod_tap.h"
#define KM_NV_STATUS_GET 0x6au
#define KM_NV_FACTORY_RESET 0x03u
void km_nv_init(struct km_state *k);
void km_nv_changed(void);
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
void km_nv_wireless_defaults(struct km_state *k,const km_layers defaults[KM_PROFILES]);
int km_nv_bt_slot_read(uint8_t *slot);
int km_nv_bt_slot_write(uint8_t slot);
#define KM_BT_HOST_BYTES 35u
int km_nv_bt_host_read(uint8_t slot,uint8_t data[KM_BT_HOST_BYTES]);
int km_nv_bt_host_write(uint8_t slot,const uint8_t data[KM_BT_HOST_BYTES]);
int km_nv_bt_host_clear(uint8_t slot);
#endif
int km_nv_nkro_load(const struct km_state *k,bool *enabled);
int km_nv_nkro_save(struct km_state *k,bool enabled);
void km_nv_layer_changed(void);
void km_nv_service(struct km_state *k,bool idle);
int km_nv_factory(struct km_state *defaults);
void km_nv_macro_load(struct km_state *k,struct km_macro *m);
int km_nv_macro_save(void *ctx,unsigned int index,const struct km_macro_slot *slot);
void km_nv_reply(const struct km_state *k,int operation_rc,uint8_t out[32]);
void km_nv_status(void);
void km_nv_mt_load(const struct km_state *k,struct km_modtap *m);
bool km_nv_mt_ready(void);
int km_nv_mt_save(void *ctx,const struct km_mt_table *table);
void km_nv_tg_load(const struct km_state *k,struct km_toggle *t);
int km_nv_tg_save(void *ctx,const struct km_tg_table *table);
#if NRF54LM20A_RGB_LAB
int km_nv_rgb_read(uint8_t data[7]);
int km_nv_rgb_write(const uint8_t data[7]);
int km_nv_rgb_full_read(uint8_t *data,size_t n);
int km_nv_rgb_full_write(const uint8_t *data,size_t n);
int km_nv_rgb_profile_read(unsigned int p,uint8_t *data,size_t n);
int km_nv_rgb_profile_write(unsigned int p,const uint8_t *data,size_t n);
int km_nv_lock_read(unsigned int p,uint8_t data[3]);
int km_nv_lock_write(unsigned int p,const uint8_t data[3]);
int km_nv_rgb_shared_read(uint8_t data[7]);
int km_nv_rgb_shared_write(const uint8_t data[7]);
#endif
#if NRF54LM20A_USB_DFU
bool km_nv_dfu_ready(void);
int km_nv_dfu_read(uint8_t *data,size_t n);
int km_nv_dfu_write(const uint8_t *data,size_t n);
int km_nv_dfu_slot_read(const uint8_t *manifest,uint8_t *slot);
int km_nv_dfu_slot_write(const uint8_t *manifest,uint8_t slot);
#endif
#endif

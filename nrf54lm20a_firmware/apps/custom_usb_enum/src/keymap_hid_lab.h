#ifndef NRF54LM20A_KEYMAP_HID_LAB_H
#define NRF54LM20A_KEYMAP_HID_LAB_H
#include "matrix_scan.h"
#include "profile_keymap.h"
#include <stddef.h>
#define KM_KBD_REPORT_SIZE 30u
#define KM_BOOT_REPORT_SIZE 8u
#define KM_NKRO_STATUS 0x6cu
bool km_lab_set_boot_protocol(bool boot);
bool km_lab_boot_protocol(void);
unsigned int km_lab_format_report(uint8_t *out,unsigned int n,bool boot);
extern const uint8_t km_hid_descriptor[];
extern const uint16_t km_hid_descriptor_size;
int km_lab_init(void);
unsigned int km_lab_active_profile(void);
#if NRF54LM20A_RGB_LAB
void km_lab_lock_sync(uint8_t mask);
#endif
void km_lab_reset(void);
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
void km_lab_wireless_enable(bool enabled);
void km_lab_wireless_service(void);
void km_lab_transport_reset(void);
#endif
void km_lab_fault(int rc);
void km_lab_frame(const struct nrf54lm20a_matrix_frame *f,uint32_t now_us);
unsigned int km_lab_peek(uint8_t *out);
void km_lab_sent(void);
void km_lab_idle(unsigned int id);
void km_lab_status(void);
#if NRF54LM20A_ENCODER_REMAP
void km_lab_encoder_step(unsigned int index,int step);
#endif
#if NRF54LM20A_KEYMAP_STORAGE
void km_lab_storage_service(bool link_idle);
void km_lab_macro_service(bool link_ready);
#if NRF54LM20A_USB_DFU
bool km_lab_dfu_idle(void);
#endif
#endif
int km_lab_get(unsigned int id,uint16_t len,uint8_t *buf);
#if NRF54LM20A_RAW_API
#include "raw_api.h"
int km_lab_api(const uint8_t *q,size_t len,uint8_t out[RAW_API_SIZE]);
#endif
#endif

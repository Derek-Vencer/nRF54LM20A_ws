#ifndef NRF54LM20A_BT_SETTINGS_SHARED_H
#define NRF54LM20A_BT_SETTINGS_SHARED_H
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
/* Must be called after the single keymap ZMS mount, before settings_load().
 * The gateway is private to this backend. No other writer uses the BT ID. */
int bt_settings_shared_register(void);
bool bt_settings_shared_healthy(void);
int bt_settings_shared_error(void);
void bt_settings_shared_service(void);
int bt_settings_shared_read(const char *name,uint8_t *data,size_t cap);
int bt_settings_shared_count_bonds(void);
int km_nv_bt_blob_read(uint8_t *data,size_t cap);
int km_nv_bt_blob_write(const uint8_t *data,size_t n);
#endif

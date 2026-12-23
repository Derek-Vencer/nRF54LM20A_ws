#ifndef NRF54LM20A_BT_SETTINGS_RECORD_H
#define NRF54LM20A_BT_SETTINGS_RECORD_H
#include <stddef.h>
#include <stdint.h>

/* One bounded, versioned ZMS record. CRC is provided by ZMS.
 * Key values are opaque; never log them. */
#define BT_SETTINGS_MAX_BYTES 3072u
#define BT_SETTINGS_NAME_MAX 96u
#define BT_SETTINGS_HEADER_BYTES 4u
#define BT_SETTINGS_RECORD_ID UINT32_C(0x42544c31)

void bt_settings_record_empty(uint8_t *dst);
int bt_settings_record_validate(const uint8_t *src, size_t len);
typedef int (*bt_settings_visit_fn)(const char *name, const uint8_t *value,
                                    size_t len, void *ctx);
int bt_settings_record_visit(const uint8_t *src, size_t len,
                             bt_settings_visit_fn visit, void *ctx);
/* Returns value length or -ENOENT; copies at most cap bytes when dst != NULL. */
int bt_settings_record_get(const uint8_t *src, size_t len, const char *name,
                           uint8_t *dst, size_t cap);
/* Non-overlapping src and dst required. Zero value length deletes only name.
 * On error dst is untouched. Returns new record length. */
int bt_settings_record_update(const uint8_t *src, size_t len, const char *name,
                              const uint8_t *value, size_t value_len,
                              uint8_t *dst, size_t cap);
#endif

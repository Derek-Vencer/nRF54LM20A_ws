#ifndef NRF54LM20A_WIRELESS_DFU_NV_H
#define NRF54LM20A_WIRELESS_DFU_NV_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void wireless_dfu_nv_init(void);
bool dfu_nv_ready(void);
int dfu_nv_read(uint8_t *data,size_t n);
int dfu_nv_write(const uint8_t *data,size_t n);
#endif

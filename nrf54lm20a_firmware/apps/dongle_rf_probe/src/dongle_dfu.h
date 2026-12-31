#ifndef DONGLE_DFU_H
#define DONGLE_DFU_H
#include <stdbool.h>
#include <stdint.h>
void dongle_dfu_init(void);
bool dongle_dfu_locked(void);
void dongle_dfu_tick(bool online, bool tx_idle, uint32_t epoch);
bool dongle_dfu_request(const uint8_t *q);
void dongle_dfu_handle(const uint8_t *q, uint8_t *r, bool active, uint32_t epoch);
#endif

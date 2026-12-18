#ifndef NRF54LM20A_LCD_SYNC_H
#define NRF54LM20A_LCD_SYNC_H
#include <stdbool.h>
#include <stdint.h>

#define NRF54LM20A_LCD_BATTERY_UNKNOWN 255u
#define NRF54LM20A_LCD_PERIOD_MS 50u
#define NRF54LM20A_LCD_TIMEOUT_MS 1000u
#define NRF54LM20A_LCD_DIRTY_MODE 0x01u
#define NRF54LM20A_LCD_DIRTY_BATTERY 0x02u
#define NRF54LM20A_LCD_DIRTY_LOCKS 0x04u
#define NRF54LM20A_LCD_DIRTY_BRIGHTNESS 0x08u
#define NRF54LM20A_LCD_DIRTY_ALL 0x0fu

/* Semantic data only. This is NOT a wire packet or panel register map. */
enum nrf54lm20a_lcd_mode { NRF54LM20A_LCD_OFF, NRF54LM20A_LCD_USB, NRF54LM20A_LCD_BLE, NRF54LM20A_LCD_RF };
struct nrf54lm20a_lcd_status {
    enum nrf54lm20a_lcd_mode mode;
    uint8_t battery_pct, locks, brightness_pct;
    bool connected, charging;
};
struct nrf54lm20a_lcd_action {
    uint32_t token, epoch;
    uint8_t dirty;
    struct nrf54lm20a_lcd_status status;
};
struct nrf54lm20a_lcd_sync {
    struct nrf54lm20a_lcd_status desired, committed;
    struct nrf54lm20a_lcd_action in_flight;
    uint32_t next_token, epoch, issued_ms;
    bool ready, desired_valid, committed_valid, pending, issued;
    int fault;
};
/* Single owner, no blocking I/O. Call init only after adapter quiescence.
 * Ordered millisecond timestamps modulo 2^32, gaps < half range. */
void nrf54lm20a_lcd_init(struct nrf54lm20a_lcd_sync *s);
int nrf54lm20a_lcd_set_status(struct nrf54lm20a_lcd_sync *s, const struct nrf54lm20a_lcd_status *status);
/* Adapter must quiesce old transfers before making a new epoch ready.
 * Loss/reset invalidates the cache and pending action; stale callbacks
 * cannot commit it. The adapter owns actual buffers and hardware safety. */
int nrf54lm20a_lcd_set_link(struct nrf54lm20a_lcd_sync *s, bool ready, uint32_t epoch);
/* 1 = dispatch once, 0 = wait, negative = error. Copy action before dispatch.
 * Complete only after verified module acceptance, not just SPI TX done. */
int nrf54lm20a_lcd_tick(struct nrf54lm20a_lcd_sync *s, uint32_t now_ms, struct nrf54lm20a_lcd_action *out);
int nrf54lm20a_lcd_complete(struct nrf54lm20a_lcd_sync *s, uint32_t token, uint32_t epoch,
                         int status, uint32_t now_ms);
int nrf54lm20a_lcd_selftest(void);
#endif

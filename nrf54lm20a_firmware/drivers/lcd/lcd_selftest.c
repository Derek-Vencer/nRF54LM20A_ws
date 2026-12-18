#include "lcd_sync.h"
#include <errno.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int nrf54lm20a_lcd_selftest(void)
{
    struct nrf54lm20a_lcd_sync s;
    struct nrf54lm20a_lcd_action a;
    struct nrf54lm20a_lcd_status v = {NRF54LM20A_LCD_USB, 80, 0, 50, true, false};
    nrf54lm20a_lcd_init(&s);
    CHECK(nrf54lm20a_lcd_tick(&s, 0, &a) == 0);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 1) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 0, &a) == 0);
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 0, &a) == 1 && a.dirty == NRF54LM20A_LCD_DIRTY_ALL && a.epoch == 1);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 2, 0, 1) == -ESTALE && s.pending);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token + 1, 1, 0, 1) == -ESTALE && s.pending);
    v.battery_pct = 79; v.charging = true;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    v.battery_pct = 78; v.locks = 2;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 2, &a) == 0);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 1, 0, 3) == 0 && s.committed.battery_pct == 80);
    CHECK(nrf54lm20a_lcd_tick(&s, 49, &a) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 50, &a) == 1 && a.dirty == (NRF54LM20A_LCD_DIRTY_BATTERY | NRF54LM20A_LCD_DIRTY_LOCKS));
    CHECK(a.status.battery_pct == 78 && a.status.charging && a.status.locks == 2);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 1, 0, 51) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 100, &a) == 0);
    v.brightness_pct = 101;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == -EINVAL && s.desired.brightness_pct == 50);
    v.brightness_pct = 10; v.battery_pct = 101;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == -EINVAL);
    v.battery_pct = NRF54LM20A_LCD_BATTERY_UNKNOWN; v.locks = 0x80;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == -EINVAL);
    v.locks = 2; v.mode = NRF54LM20A_LCD_OFF;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == -EINVAL);
    v.mode = NRF54LM20A_LCD_BLE; v.connected = false;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 101, &a) == 1 && a.dirty == (NRF54LM20A_LCD_DIRTY_MODE | NRF54LM20A_LCD_DIRTY_BATTERY | NRF54LM20A_LCD_DIRTY_BRIGHTNESS));
    uint32_t old = a.token;
    CHECK(nrf54lm20a_lcd_set_link(&s, false, 2) == 0);
    CHECK(nrf54lm20a_lcd_complete(&s, old, 1, 0, 102) == -ESTALE);
    CHECK(nrf54lm20a_lcd_tick(&s, 102, &a) == 0 && !s.committed_valid);
    v.mode = NRF54LM20A_LCD_RF; v.connected = true;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 2) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 103, &a) == 1 && a.dirty == NRF54LM20A_LCD_DIRTY_ALL && a.token != old && a.status.mode == NRF54LM20A_LCD_RF);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 2) == 0 && s.pending);
    CHECK(nrf54lm20a_lcd_complete(&s, old, 1, 0, 104) == -ESTALE && s.pending);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 2, -EIO, 104) == -EIO && !s.committed_valid);
    CHECK(nrf54lm20a_lcd_tick(&s, 200, &a) == -EIO);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 3) == -EIO);

    nrf54lm20a_lcd_init(&s);
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 1) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, UINT32_MAX - 24u, &a) == 1);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 1, 0, UINT32_MAX - 20u) == 0);
    v.locks = 0;
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 24, &a) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 25, &a) == 1 && a.dirty == NRF54LM20A_LCD_DIRTY_LOCKS);
    CHECK(nrf54lm20a_lcd_tick(&s, 1024, &a) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, 1025, &a) == -ETIMEDOUT);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 1, 0, 1026) == -ESTALE);

    nrf54lm20a_lcd_init(&s);
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 1) == 0);
    CHECK(nrf54lm20a_lcd_tick(&s, UINT32_MAX - 499u, &a) == 1);
    CHECK(nrf54lm20a_lcd_complete(&s, a.token, 1, 0, 500) == -ETIMEDOUT);
    nrf54lm20a_lcd_init(&s);
    CHECK(nrf54lm20a_lcd_set_status(&s, &v) == 0);
    CHECK(nrf54lm20a_lcd_set_link(&s, true, 1) == 0);
    s.next_token = UINT32_MAX;
    CHECK(nrf54lm20a_lcd_tick(&s, 0, &a) == -EOVERFLOW);
    return 0;
}

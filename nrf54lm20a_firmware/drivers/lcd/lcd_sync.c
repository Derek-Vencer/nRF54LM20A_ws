#include "lcd_sync.h"
#include <errno.h>
#include <string.h>

void nrf54lm20a_lcd_init(struct nrf54lm20a_lcd_sync *s)
{
    memset(s, 0, sizeof(*s));
}
static bool valid(const struct nrf54lm20a_lcd_status *v)
{
    return v && v->mode >= NRF54LM20A_LCD_OFF && v->mode <= NRF54LM20A_LCD_RF &&
        (v->mode != NRF54LM20A_LCD_OFF || !v->connected) &&
        (v->battery_pct <= 100u || v->battery_pct == NRF54LM20A_LCD_BATTERY_UNKNOWN) &&
        !(v->locks & 0xe0u) && v->brightness_pct <= 100u;
}
int nrf54lm20a_lcd_set_status(struct nrf54lm20a_lcd_sync *s, const struct nrf54lm20a_lcd_status *status)
{
    if (!s || !valid(status)) return -EINVAL;
    if (s->fault) return s->fault;
    s->desired = *status;
    s->desired_valid = true;
    return 0;
}
int nrf54lm20a_lcd_set_link(struct nrf54lm20a_lcd_sync *s, bool ready, uint32_t epoch)
{
    if (!s) return -EINVAL;
    if (s->fault) return s->fault;
    if (s->ready != ready || s->epoch != epoch) {
        s->ready = ready;
        s->epoch = epoch;
        s->pending = false;
        s->committed_valid = false;
        s->issued = false;
    }
    return 0;
}
static uint8_t dirty(const struct nrf54lm20a_lcd_sync *s)
{
    const struct nrf54lm20a_lcd_status *a = &s->desired, *b = &s->committed;
    if (!s->committed_valid) return NRF54LM20A_LCD_DIRTY_ALL;
    uint8_t d = 0;
    if (a->mode != b->mode || a->connected != b->connected) d |= NRF54LM20A_LCD_DIRTY_MODE;
    if (a->battery_pct != b->battery_pct || a->charging != b->charging) d |= NRF54LM20A_LCD_DIRTY_BATTERY;
    if (a->locks != b->locks) d |= NRF54LM20A_LCD_DIRTY_LOCKS;
    if (a->brightness_pct != b->brightness_pct) d |= NRF54LM20A_LCD_DIRTY_BRIGHTNESS;
    return d;
}
static int fail(struct nrf54lm20a_lcd_sync *s, int rc)
{
    s->fault = rc < 0 ? rc : -EIO;
    s->pending = false;
    s->committed_valid = false;
    return s->fault;
}
int nrf54lm20a_lcd_tick(struct nrf54lm20a_lcd_sync *s, uint32_t now_ms, struct nrf54lm20a_lcd_action *out)
{
    if (!s || !out) return -EINVAL;
    if (s->fault) return s->fault;
    if (s->pending) {
        if (now_ms - s->issued_ms >= NRF54LM20A_LCD_TIMEOUT_MS) return fail(s, -ETIMEDOUT);
        return 0;
    }
    if (!s->ready || !s->desired_valid) return 0;
    uint8_t d = dirty(s);
    if (!d || (s->issued && now_ms - s->issued_ms < NRF54LM20A_LCD_PERIOD_MS)) return 0;
    if (s->next_token == UINT32_MAX) return fail(s, -EOVERFLOW);
    s->in_flight = (struct nrf54lm20a_lcd_action){++s->next_token, s->epoch, d, s->desired};
    s->issued_ms = now_ms;
    s->issued = true;
    s->pending = true;
    *out = s->in_flight;
    return 1;
}
int nrf54lm20a_lcd_complete(struct nrf54lm20a_lcd_sync *s, uint32_t token, uint32_t epoch,
                         int status, uint32_t now_ms)
{
    if (!s) return -EINVAL;
    if (!s->pending || token != s->in_flight.token || epoch != s->in_flight.epoch) return -ESTALE;
    if (now_ms - s->issued_ms >= NRF54LM20A_LCD_TIMEOUT_MS) return fail(s, -ETIMEDOUT);
    if (status) return fail(s, status);
    s->committed = s->in_flight.status;
    s->committed_valid = true;
    s->pending = false;
    return 0;
}

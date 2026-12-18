#include "power_policy.h"
#include <errno.h>
#include <string.h>

int nrf54lm20a_power_init(struct nrf54lm20a_power_policy *p, struct nrf54lm20a_power_config cfg)
{
    if (!p || !cfg.dim_after_ms || cfg.sleep_after_ms <= cfg.dim_after_ms ||
        cfg.sleep_after_ms >= UINT32_C(0x80000000) || !cfg.max_gap_ms ||
        cfg.max_gap_ms > cfg.dim_after_ms || cfg.dim_cap_pct > 100u ||
        cfg.low_cap_pct > 100u) return -EINVAL;
    memset(p, 0, sizeof(*p));
    p->cfg = cfg;
    p->initialized = true;
    return 0;
}
static bool valid(const struct nrf54lm20a_power_inputs *v)
{
    return v && v->source >= NRF54LM20A_SOURCE_UNKNOWN && v->source <= NRF54LM20A_SOURCE_BATTERY &&
        v->battery >= NRF54LM20A_BAT_UNKNOWN && v->battery <= NRF54LM20A_BAT_CRITICAL &&
        (v->battery_pct <= 100u || v->battery_pct == NRF54LM20A_POWER_BATTERY_UNKNOWN);
}
static uint8_t min_cap(uint8_t a, uint8_t b) { return a < b ? a : b; }
int nrf54lm20a_power_update(struct nrf54lm20a_power_policy *p, const struct nrf54lm20a_power_inputs *in,
                         uint32_t now, struct nrf54lm20a_power_decision *out)
{
    if (!out) return -EINVAL;
    struct nrf54lm20a_power_decision d = {.level = NRF54LM20A_POWER_ACTIVE,
        .battery_pct = NRF54LM20A_POWER_BATTERY_UNKNOWN, .blockers = NRF54LM20A_BLOCK_INPUT};
    if (!p || !p->initialized || !valid(in)) {
        if (p && p->initialized) { p->seen = false; p->idle_ms = 0; }
        *out = d;
        return -EINVAL;
    }
    d.blockers = 0;
    d.battery_pct = in->battery == NRF54LM20A_BAT_UNKNOWN ? NRF54LM20A_POWER_BATTERY_UNKNOWN : in->battery_pct;
    bool battery = in->source == NRF54LM20A_SOURCE_BATTERY;
    bool known = in->battery != NRF54LM20A_BAT_UNKNOWN;
    bool critical = in->battery == NRF54LM20A_BAT_CRITICAL;
    if (!battery) d.blockers |= NRF54LM20A_BLOCK_SOURCE;
    if (battery && !known) d.blockers |= NRF54LM20A_BLOCK_BATTERY;
    if (!in->input_valid) d.blockers |= NRF54LM20A_BLOCK_INPUT;
    if (in->activity || in->keys_held) d.blockers |= NRF54LM20A_BLOCK_ACTIVITY;
    if (in->work_pending) d.blockers |= NRF54LM20A_BLOCK_WORK;
    if (in->update_busy) d.blockers |= NRF54LM20A_BLOCK_UPDATE;
    if (in->usb_active) d.blockers |= NRF54LM20A_BLOCK_USB;
    if (!in->wake_verified) d.blockers |= NRF54LM20A_BLOCK_WAKE;
    if (!in->transport_sleep_ok) d.blockers |= NRF54LM20A_BLOCK_TRANSPORT;
    if (critical) d.blockers |= NRF54LM20A_BLOCK_CRITICAL;
    uint32_t elapsed = now - p->last_ms;
    bool changed = !p->seen || p->previous.source != in->source || p->previous.battery != in->battery ||
        p->previous.usb_active != in->usb_active || p->previous.wake_verified != in->wake_verified ||
        p->previous.transport_sleep_ok != in->transport_sleep_ok;
    const uint32_t reset_mask = NRF54LM20A_BLOCK_SOURCE | NRF54LM20A_BLOCK_BATTERY | NRF54LM20A_BLOCK_INPUT |
        NRF54LM20A_BLOCK_ACTIVITY | NRF54LM20A_BLOCK_WORK | NRF54LM20A_BLOCK_UPDATE | NRF54LM20A_BLOCK_USB |
        NRF54LM20A_BLOCK_CRITICAL;
    if (changed || elapsed > p->cfg.max_gap_ms || (d.blockers & reset_mask) ||
        !p->previous.input_valid || p->previous.activity || p->previous.keys_held ||
        p->previous.work_pending || p->previous.update_busy) {
        p->idle_ms = 0;
    } else {
        uint32_t remaining = p->cfg.sleep_after_ms - p->idle_ms;
        p->idle_ms += elapsed < remaining ? elapsed : remaining;
    }
    p->seen = true; p->previous = *in; p->last_ms = now;
    d.idle_ms = p->idle_ms;
    if (p->idle_ms < p->cfg.sleep_after_ms) d.blockers |= NRF54LM20A_BLOCK_TIMER;
    d.aux_cap_pct = in->source == NRF54LM20A_SOURCE_UNKNOWN || (battery && !known) || critical ? 0u : 100u;
    if (battery && in->battery == NRF54LM20A_BAT_LOW) d.aux_cap_pct = p->cfg.low_cap_pct;
    if (battery && critical) {
        d.level = NRF54LM20A_POWER_SHUTDOWN_REQUEST;
    } else if (battery && known && p->idle_ms >= p->cfg.dim_after_ms) {
        d.level = NRF54LM20A_POWER_DIM;
        d.aux_cap_pct = min_cap(d.aux_cap_pct, p->cfg.dim_cap_pct);
        if (!d.blockers) { d.level = NRF54LM20A_POWER_SLEEP_CANDIDATE; d.aux_cap_pct = 0; }
    }
    *out = d;
    return 0;
}

#include "power_policy.h"
#include <errno.h>
#include <stddef.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int nrf54lm20a_power_selftest(void)
{
    struct nrf54lm20a_power_policy p = {0};
    const struct nrf54lm20a_power_config cfg = {100, 300, 100, 10, 25};
    struct nrf54lm20a_power_inputs in = {.source = NRF54LM20A_SOURCE_BATTERY, .battery = NRF54LM20A_BAT_NORMAL,
        .battery_pct = 80, .input_valid = true, .wake_verified = true, .transport_sleep_ok = true};
    struct nrf54lm20a_power_decision d;
    CHECK(nrf54lm20a_power_update(&p, &in, 0, &d) == -EINVAL && d.level == NRF54LM20A_POWER_ACTIVE && d.aux_cap_pct == 0);
    CHECK(nrf54lm20a_power_init(&p, (struct nrf54lm20a_power_config){100, 100, 100, 10, 25}) == -EINVAL);
    CHECK(nrf54lm20a_power_init(&p, (struct nrf54lm20a_power_config){100, 300, 101, 10, 25}) == -EINVAL);
    CHECK(nrf54lm20a_power_init(&p, cfg) == 0);
    CHECK(nrf54lm20a_power_update(&p, &in, 0, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE && d.aux_cap_pct == 100);
    CHECK(nrf54lm20a_power_update(&p, &in, 99, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE);
    CHECK(nrf54lm20a_power_update(&p, &in, 100, &d) == 0 && d.level == NRF54LM20A_POWER_DIM && d.aux_cap_pct == 10);
    CHECK(nrf54lm20a_power_update(&p, &in, 200, &d) == 0 && d.level == NRF54LM20A_POWER_DIM);
    CHECK(nrf54lm20a_power_update(&p, &in, 299, &d) == 0 && d.level == NRF54LM20A_POWER_DIM);
    CHECK(nrf54lm20a_power_update(&p, &in, 300, &d) == 0 && d.level == NRF54LM20A_POWER_SLEEP_CANDIDATE && !d.blockers && !d.aux_cap_pct);
    CHECK(nrf54lm20a_power_update(&p, &in, 400, &d) == 0 && d.idle_ms == 300);
    in.activity = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 401, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE && !d.idle_ms);
    in.activity = false; in.keys_held = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 501, &d) == 0 && d.blockers & NRF54LM20A_BLOCK_ACTIVITY && !d.idle_ms);
    in.keys_held = false; in.work_pending = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 601, &d) == 0 && d.blockers & NRF54LM20A_BLOCK_WORK && !d.idle_ms);
    in.work_pending = false; in.update_busy = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 701, &d) == 0 && d.blockers & NRF54LM20A_BLOCK_UPDATE && !d.idle_ms);
    in.update_busy = false; in.wake_verified = false;
    for (uint32_t t = 800; t <= 1100; t += 100) CHECK(nrf54lm20a_power_update(&p, &in, t, &d) == 0);
    CHECK(d.level == NRF54LM20A_POWER_DIM && d.blockers & NRF54LM20A_BLOCK_WAKE && d.idle_ms == 300);
    in.wake_verified = true; in.transport_sleep_ok = false;
    for (uint32_t t = 1200; t <= 1500; t += 100) CHECK(nrf54lm20a_power_update(&p, &in, t, &d) == 0);
    CHECK(d.level == NRF54LM20A_POWER_DIM && d.blockers & NRF54LM20A_BLOCK_TRANSPORT);
    in.transport_sleep_ok = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 1600, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE && !d.idle_ms);
    in.usb_active = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 1700, &d) == 0 && d.blockers & NRF54LM20A_BLOCK_USB && !d.idle_ms);
    in.usb_active = false; in.source = NRF54LM20A_SOURCE_EXTERNAL;
    CHECK(nrf54lm20a_power_update(&p, &in, 1800, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE && d.blockers & NRF54LM20A_BLOCK_SOURCE);
    in.source = NRF54LM20A_SOURCE_UNKNOWN;
    CHECK(nrf54lm20a_power_update(&p, &in, 1900, &d) == 0 && !d.aux_cap_pct && d.level == NRF54LM20A_POWER_ACTIVE);
    in.source = NRF54LM20A_SOURCE_BATTERY; in.battery = NRF54LM20A_BAT_UNKNOWN;
    CHECK(nrf54lm20a_power_update(&p, &in, 2000, &d) == 0 && d.battery_pct == 255 && !d.aux_cap_pct && d.blockers & NRF54LM20A_BLOCK_BATTERY);
    in.battery = NRF54LM20A_BAT_LOW; in.battery_pct = 15;
    CHECK(nrf54lm20a_power_update(&p, &in, 2100, &d) == 0 && d.aux_cap_pct == 25 && d.battery_pct == 15);
    CHECK(nrf54lm20a_power_update(&p, &in, 2200, &d) == 0 && d.level == NRF54LM20A_POWER_DIM && d.aux_cap_pct == 10);
    in.battery = NRF54LM20A_BAT_CRITICAL; in.update_busy = true;
    CHECK(nrf54lm20a_power_update(&p, &in, 2300, &d) == 0 && d.level == NRF54LM20A_POWER_SHUTDOWN_REQUEST && !d.aux_cap_pct && d.blockers & NRF54LM20A_BLOCK_UPDATE);
    in.source = NRF54LM20A_SOURCE_EXTERNAL;
    CHECK(nrf54lm20a_power_update(&p, &in, 2400, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE && !d.aux_cap_pct);
    in.source = NRF54LM20A_SOURCE_UNKNOWN;
    CHECK(nrf54lm20a_power_update(&p, &in, 2500, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE);
    in.source = NRF54LM20A_SOURCE_BATTERY; in.battery = NRF54LM20A_BAT_NORMAL; in.update_busy = false;
    in.battery_pct = 0; /* Display number does not determine critical class. */
    CHECK(nrf54lm20a_power_update(&p, &in, 2600, &d) == 0 && d.level == NRF54LM20A_POWER_ACTIVE);
    in.input_valid = false;
    CHECK(nrf54lm20a_power_update(&p, &in, 2700, &d) == 0 && d.blockers & NRF54LM20A_BLOCK_INPUT && !d.idle_ms);
    in.input_valid = true; in.battery_pct = 101;
    CHECK(nrf54lm20a_power_update(&p, &in, 2800, &d) == -EINVAL && d.level == NRF54LM20A_POWER_ACTIVE && !d.aux_cap_pct);
    in.battery_pct = 255;
    CHECK(nrf54lm20a_power_update(&p, &in, 2900, &d) == 0 && !d.idle_ms);
    CHECK(nrf54lm20a_power_update(&p, &in, 3000, &d) == 0 && d.idle_ms == 100);
    CHECK(nrf54lm20a_power_update(&p, &in, 3101, &d) == 0 && !d.idle_ms);
    CHECK(nrf54lm20a_power_init(&p, cfg) == 0);
    CHECK(nrf54lm20a_power_update(&p, &in, UINT32_MAX - 49u, &d) == 0 && !d.idle_ms);
    CHECK(nrf54lm20a_power_update(&p, &in, 50, &d) == 0 && d.idle_ms == 100);
    CHECK(nrf54lm20a_power_update(&p, &in, 150, &d) == 0 && d.idle_ms == 200);
    CHECK(nrf54lm20a_power_update(&p, &in, 250, &d) == 0 && d.level == NRF54LM20A_POWER_SLEEP_CANDIDATE);
    CHECK(nrf54lm20a_power_update(&p, NULL, 251, &d) == -EINVAL && !d.aux_cap_pct && d.level == NRF54LM20A_POWER_ACTIVE);
    return 0;
}

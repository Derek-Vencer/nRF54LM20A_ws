#ifndef NRF54LM20A_POWER_POLICY_H
#define NRF54LM20A_POWER_POLICY_H
#include <stdbool.h>
#include <stdint.h>

#define NRF54LM20A_POWER_BATTERY_UNKNOWN 255u

enum nrf54lm20a_power_source { NRF54LM20A_SOURCE_UNKNOWN, NRF54LM20A_SOURCE_EXTERNAL, NRF54LM20A_SOURCE_BATTERY };
enum nrf54lm20a_battery_health { NRF54LM20A_BAT_UNKNOWN, NRF54LM20A_BAT_NORMAL, NRF54LM20A_BAT_LOW, NRF54LM20A_BAT_CRITICAL };
enum nrf54lm20a_power_level { NRF54LM20A_POWER_ACTIVE, NRF54LM20A_POWER_DIM,
    NRF54LM20A_POWER_SLEEP_CANDIDATE, NRF54LM20A_POWER_SHUTDOWN_REQUEST };
enum nrf54lm20a_power_block {
    NRF54LM20A_BLOCK_SOURCE = 1u << 0, NRF54LM20A_BLOCK_BATTERY = 1u << 1,
    NRF54LM20A_BLOCK_INPUT = 1u << 2, NRF54LM20A_BLOCK_ACTIVITY = 1u << 3,
    NRF54LM20A_BLOCK_WORK = 1u << 4, NRF54LM20A_BLOCK_UPDATE = 1u << 5,
    NRF54LM20A_BLOCK_USB = 1u << 6, NRF54LM20A_BLOCK_WAKE = 1u << 7,
    NRF54LM20A_BLOCK_TRANSPORT = 1u << 8, NRF54LM20A_BLOCK_TIMER = 1u << 9,
    NRF54LM20A_BLOCK_CRITICAL = 1u << 10
};
struct nrf54lm20a_power_config {
    uint32_t dim_after_ms, sleep_after_ms, max_gap_ms;
    uint8_t dim_cap_pct, low_cap_pct;
};
struct nrf54lm20a_power_inputs {
    enum nrf54lm20a_power_source source;
    enum nrf54lm20a_battery_health battery;
    uint8_t battery_pct;
    bool input_valid, activity, keys_held, work_pending, update_busy;
    bool usb_active, wake_verified, transport_sleep_ok;
};
struct nrf54lm20a_power_decision {
    enum nrf54lm20a_power_level level;
    uint32_t idle_ms, blockers;
    uint8_t aux_cap_pct, battery_pct;
};
struct nrf54lm20a_power_policy {
    struct nrf54lm20a_power_config cfg;
    struct nrf54lm20a_power_inputs previous;
    uint32_t last_ms, idle_ms;
    bool initialized, seen;
};
/* Pure policy, single owner. No ADC conversion or PM/GPIO operations.
 * Battery class and source must be qualified by a future hardware adapter;
 * stale or unknown samples must be reported as unknown. Caps are logical
 * brightness limits, not a current or voltage limit. Sleep/shutdown are
 * recommendations only, never authorization to cut power. */
int nrf54lm20a_power_init(struct nrf54lm20a_power_policy *p, struct nrf54lm20a_power_config cfg);
/* Ordered uint32_t ms samples with gaps < half range. A long gap restarts
 * inactivity. Recheck all wake/work/transport conditions at actual entry.
 * Invalid data returns an error and an ACTIVE/aux-off decision. */
int nrf54lm20a_power_update(struct nrf54lm20a_power_policy *p, const struct nrf54lm20a_power_inputs *in,
                         uint32_t now, struct nrf54lm20a_power_decision *out);
int nrf54lm20a_power_selftest(void);
#endif

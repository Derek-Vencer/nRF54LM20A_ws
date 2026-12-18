#ifndef NRF54LM20A_PLATFORM_POLICY_H
#define NRF54LM20A_PLATFORM_POLICY_H
#include <stdbool.h>
#include <stdint.h>
enum nrf54lm20a_layout { LAYOUT_UNKNOWN, LAYOUT_US, LAYOUT_EU, LAYOUT_JP };
enum nrf54lm20a_work_request { WORK_UNKNOWN, WORK_OFF, WORK_USB, WORK_BLE, WORK_RF };
struct nrf54lm20a_platform_sample {
    bool valid, switch_low, vbus_low, tier1_high, tier2_high;
};
struct nrf54lm20a_platform_decision {
    enum nrf54lm20a_layout layout;
    enum nrf54lm20a_work_request work;
    bool layout_supported, external_present, boost_requested, lcd_requested, rgb_requested;
};
/* Pure intent only. No transport start, rail drive, charging or key output.
 * Sample must have been debounced and electrically qualified by the caller.
 * US/JP are recognized policy candidates only, not validated physical mappings. EU remains reserved. */
struct nrf54lm20a_platform_decision nrf54lm20a_platform_decide(
    struct nrf54lm20a_platform_sample sample, bool wireless,
    enum nrf54lm20a_work_request preferred, bool rgb, bool lcd);
int nrf54lm20a_platform_selftest(void);
#endif
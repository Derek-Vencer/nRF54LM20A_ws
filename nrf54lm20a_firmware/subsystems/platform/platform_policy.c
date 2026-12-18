#include "platform_policy.h"

struct nrf54lm20a_platform_decision nrf54lm20a_platform_decide(
    struct nrf54lm20a_platform_sample s, bool wireless,
    enum nrf54lm20a_work_request preferred, bool rgb, bool lcd)
{
    struct nrf54lm20a_platform_decision d = {0};
    if (!s.valid) return d;
    if (!s.tier1_high && !s.tier2_high) d.layout = LAYOUT_US;
    else if (!s.tier1_high && s.tier2_high) d.layout = LAYOUT_EU;
    else if (s.tier1_high && !s.tier2_high) d.layout = LAYOUT_JP;
    d.layout_supported = d.layout == LAYOUT_US || d.layout == LAYOUT_JP;
    d.external_present = s.vbus_low;
    if (wireless && s.switch_low) {
        if (preferred == WORK_BLE || preferred == WORK_RF) d.work = preferred;
    } else {
        d.work = s.vbus_low ? WORK_USB : WORK_OFF;
    }
    /* Never allow unknown or unsupported layout to emit reports. The caller
     * still owns power policy, release/stop sequencing, and all rail writes. */
    if (!d.layout_supported && d.work != WORK_OFF) d.work = WORK_UNKNOWN;
    if (d.work == WORK_UNKNOWN || d.work == WORK_OFF) return d;
    d.rgb_requested = rgb;
    d.lcd_requested = lcd;
    d.boost_requested = wireless && (rgb || lcd);
    return d;
}
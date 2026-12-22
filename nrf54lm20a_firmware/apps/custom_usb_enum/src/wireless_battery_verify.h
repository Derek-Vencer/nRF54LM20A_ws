#ifndef NRF54LM20A_WIRELESS_BATTERY_VERIFY_H
#define NRF54LM20A_WIRELESS_BATTERY_VERIFY_H
#include "wireless_u6_pack_profile.h"
/* Diagnostic-only evidence; neither agreement nor register readback
 * replaces cell/board qualification or authorizes a charge. */
enum wl_battery_compare { WL_BAT_COMPARE_UNAVAILABLE, WL_BAT_COMPARE_OUT_OF_RANGE,
    WL_BAT_COMPARE_MISMATCH, WL_BAT_COMPARE_AGREE };
static inline enum wl_battery_compare wl_battery_compare(bool u6_valid,int u6_mv,
    bool u8_valid,int u8_mv)
{
    if(!u6_valid || !u8_valid)return WL_BAT_COMPARE_UNAVAILABLE;
    if(!u6_pack_voltage_diagnostic_ok(u6_mv) || !u6_pack_voltage_diagnostic_ok(u8_mv))
        return WL_BAT_COMPARE_OUT_OF_RANGE;
    return u6_pack_adc_matches(true,u6_mv,true,u8_mv)?WL_BAT_COMPARE_AGREE:WL_BAT_COMPARE_MISMATCH;
}
/* Independent telemetry of a running MCU after a real USB removal.
 * These generous voltage bounds are evidence thresholds, not protections. */
static inline bool wl_battery_candidate(enum wl_supply_mode mode,bool vbus_present,
    bool usb_configured,bool hold_ok,enum wl_source source,bool adc_ok,
    int vbat,int vsys,int vbus)
{
    return mode==WL_BATTERY_REQUEST && !vbus_present && !usb_configured &&
        hold_ok && source==WL_SOURCE_BATTERY_CANDIDATE && adc_ok &&
        u6_pack_voltage_diagnostic_ok(vbat) && vsys>=2500 && vsys<=5572 &&
        vbus>=0 && vbus<1000;
}
#endif

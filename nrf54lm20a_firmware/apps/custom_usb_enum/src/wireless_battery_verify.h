#ifndef NRF54LM20A_WIRELESS_BATTERY_VERIFY_H
#define NRF54LM20A_WIRELESS_BATTERY_VERIFY_H
#include "wireless_u6_pack_profile.h"
#include "wireless_u6_adc.h"
/* Limited permission to initialize measurement registers on a live battery.
 * This deliberately does not depend on an existing U6 ADC measurement.
 * It grants neither charge, transport, nor DFU permission. */
static inline bool wl_battery_adc_bootstrap_ok(enum wl_supply_mode mode,
    bool sw_wireless,bool vbus_absent,bool usb_configured,bool hold_ok,
    bool ce_high,bool charging,bool bus_ok,bool reads_ok,
    uint8_t id,uint8_t c1,uint8_t c3,uint8_t status1,uint8_t fault,
    int pg_raw,int gauge_mv)
{
    return mode==WL_BATTERY_REQUEST&&sw_wireless&&vbus_absent&&!usb_configured&&
        hold_ok&&ce_high&&!charging&&bus_ok&&reads_ok&&wl_id_ok(id)&&
        wl_path_normal(c1,c3,fault)&&!(fault&0x80u)&&
        wl_source_eval(mode,pg_raw,status1,c3,fault)==WL_SOURCE_BATTERY_CANDIDATE&&
        u6_pack_voltage_diagnostic_ok(gauge_mv);
}
static inline bool wl_battery_adc_write_ok(uint8_t reg,uint8_t value)
{
    return (reg==U6_ADC_CTRL&&(value==0u||value==U6_ADC_CONFIG))||
           (reg==U6_ADC_MASK&&value==U6_ADC_CHANNELS);
}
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

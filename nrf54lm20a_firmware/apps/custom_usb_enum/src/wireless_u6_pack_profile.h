#ifndef NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#define NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#include "wireless_u6_charge_control.h"
/* FT5936E2P manufacturer specification (4200 mAh, 3.7 V).
 * Manufacturer references; the separately documented conservative bench
 * profile below is authorized after the engineer confirmed board validation. */
#define U6_PACK_CAPACITY_MAH 4200u
#define U6_PACK_NOMINAL_MV 3700u
#define U6_PACK_STANDARD_MA 840u
#define U6_PACK_STANDARD_MV 4200u
#define U6_PACK_TERMINATION_MA 84u
#define U6_PACK_DISCHARGE_END_MV 3000u
#define U6_PACK_NTC_OHM 10000u
#define U6_PACK_NTC_B 3435u
/* Nominal TS/REGN ratios calculated from the reviewed board network
 * and pack NTC, not calibrated temperature or protection thresholds. */
#define U6_PACK_TS_25C_PPM 590526u
#define U6_PACK_TS_0C_PPM 735874u
#define U6_PACK_TS_45C_PPM 446600u
static inline bool u6_pack_voltage_diagnostic_ok(int mv)
{
    return mv >= (int)U6_PACK_DISCHARGE_END_MV && mv <= (int)U6_PACK_STANDARD_MV;
}
static inline bool u6_pack_ts_ratio(uint16_t raw, unsigned *ppm)
{
    if (raw == 0 || raw >= 0x3ffu) return false; /* saturated/invalid */
    *ppm=(unsigned)raw*961u;
    return true;
}
/* Diagnostic agreement window, not ADC accuracy or a battery specification.
 * Never use agreement alone as physical charge authorization. */
#define U6_PACK_ADC_AGREE_MV 100
/* Raw numeric agreement is distinct from acceptable pack voltage. */
static inline bool u6_pack_adc_matches(bool fresh_valid,int fresh_mv,
    bool periodic_valid,int periodic_mv)
{
    if(!fresh_valid || !periodic_valid || fresh_mv<0 || fresh_mv>5572 ||
        periodic_mv<0 || periodic_mv>5572)return false;
    int diff=fresh_mv-periodic_mv;
    return diff>=-U6_PACK_ADC_AGREE_MV && diff<=U6_PACK_ADC_AGREE_MV;
}
static inline bool u6_pack_fresh_agrees(bool fresh_valid,int fresh_mv,
    bool periodic_valid,int periodic_mv)
{
    if(!fresh_valid || !periodic_valid ||
        !u6_pack_voltage_diagnostic_ok(fresh_mv) ||
        !u6_pack_voltage_diagnostic_ok(periodic_mv))return false;
    return u6_pack_adc_matches(fresh_valid,fresh_mv,periodic_valid,periodic_mv);
}
/* v0.3.0.22: operator confirmed board qualification. Limit the test
 * charge below the room-temperature standard and cold-zone voltage limit.
 * 4.05 V leaves margin against 4.10 V incl. charger regulation tolerance.
 * 400 mA is a representable, derated current; terminate early at 90 mA.
 * No recovery: min 3.50 V, well above the normal discharge endpoint.
 * Retain observed board NTC/termination/timer values by exact readback;
 * never write them. Input limit must already be <= 500 mA after USB config.
 * These are conservative engineering choices, not vendor target settings. */
static const struct u6_charge_profile u6_pack_profile = {
    .approved=true, .min_mv=3500, .max_mv=4100,
    .ichg_ma=400, .vreg_mv=4050, .ipre_ma=100, .iterm_ma=90,
    .input_limit_ma=500, .ntc={0x3d,0x25,0x3f}, .charge0=0x06, .timer=0x5c
};
/* Additional narrow start check around nominal room-temperature ratio.
 * This is not a calibrated thermometer; retain hardware TS_NORMAL check
 * independently throughout the charge. No recovery or extended-temp charge. */
static inline bool u6_pack_ts_charge_window(unsigned ppm)
{
    return ppm>=540000u && ppm<=640000u;
}
#endif

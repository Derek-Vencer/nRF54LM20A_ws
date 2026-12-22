#ifndef NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#define NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#include "wireless_u6_charge_control.h"
/* FT5936E2P manufacturer specification (4200 mAh, 3.7 V).
 * Specification data are diagnostic references, NOT charge authorization.
 * No approved recovery/precharge or board USB/timer/NTC qualification yet. */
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
/* Deliberately keep the physical charge gate closed. A normal pack must
 * be independently verified; 0.888 V is not a charge recovery candidate. */
static const struct u6_charge_profile u6_pack_profile = { .approved=false };
#endif

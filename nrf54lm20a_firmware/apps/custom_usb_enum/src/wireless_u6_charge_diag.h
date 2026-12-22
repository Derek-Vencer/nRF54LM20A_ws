#ifndef NRF54LM20A_WIRELESS_U6_CHARGE_DIAG_H
#define NRF54LM20A_WIRELESS_U6_CHARGE_DIAG_H
#include <stdbool.h>
#include <stdint.h>

/* TI BQ25620 SLUSEG2D 8.6.2.1-3, 8.6.2.8-9. A valid
 * register encoding is NOT approval of the cell charge profile. */
struct u6_charge_limits {
    unsigned ichg_ma, vreg_mv, iindpm_ma, iprechg_ma, iterm_ma;
};
static inline bool u6_charge_decode(const uint16_t raw[5],struct u6_charge_limits *v)
{
    if ((raw[0]&0xf03fu)||(raw[1]&0xf007u)||(raw[2]&0xf00fu)||
        (raw[3]&0xfe0fu)||(raw[4]&0xfe07u)) return false;
    *v=(struct u6_charge_limits){
        ((raw[0]>>6)&63u)*80u, ((raw[1]>>3)&511u)*10u,
        ((raw[2]>>4)&255u)*20u, ((raw[3]>>4)&31u)*20u,
        ((raw[4]>>3)&63u)*10u
    };
    return v->ichg_ma>=80 && v->ichg_ma<=3520 &&
        v->vreg_mv>=3500 && v->vreg_mv<=4800 &&
        v->iindpm_ma>=100 && v->iindpm_ma<=3200 &&
        v->iprechg_ma>=20 && v->iprechg_ma<=620 &&
        v->iterm_ma>=10 && v->iterm_ma<=620;
}
static inline const char *u6_charge_state(uint8_t st1)
{
    static const char *const states[]={"NOT_CHARGING_OR_DONE","TRICKLE_PRECHARGE_CC","CV","TOPOFF"};
    return states[(st1>>3)&3u];
}
/* Diagnostic only, never an authorization to charge. 2500mV is the
 * maximum IC battery-only turn-on threshold, not a pack recovery limit.
 * 4200mV is the reported pack ceiling, not a verified regulation target. */
#define U6_BAT_DIAG_LOW_MV 2500
#define U6_BAT_REPORTED_MAX_MV 4200
enum u6_charge_block {
    U6_BLOCK_PACK_UNVERIFIED=1u<<0, U6_BLOCK_USB=1u<<1,
    U6_BLOCK_ADC=1u<<2, U6_BLOCK_VBAT_LOW=1u<<3,
    U6_BLOCK_VBAT_HIGH=1u<<4, U6_BLOCK_NTC=1u<<5,
    U6_BLOCK_LIMITS=1u<<6, U6_BLOCK_FAULT=1u<<7,
    U6_BLOCK_CE=1u<<8, U6_BLOCK_IO=1u<<9
};
static inline unsigned u6_charge_blockers(bool usb, bool adc_ok,int vbat,
    bool rc_ok, bool limits_ok, unsigned vreg, int ce_raw,
    uint8_t c1, uint8_t ntc0,uint8_t st0,uint8_t fault)
{
    unsigned b=U6_BLOCK_PACK_UNVERIFIED; /* No approved profile in this release. */
    if (!usb) b|=U6_BLOCK_USB;
    if (!adc_ok) b|=U6_BLOCK_ADC;
    if (adc_ok && vbat<U6_BAT_DIAG_LOW_MV) b|=U6_BLOCK_VBAT_LOW;
    if (adc_ok && vbat>U6_BAT_REPORTED_MAX_MV) b|=U6_BLOCK_VBAT_HIGH;
    if (!rc_ok || (ntc0&0x80u) || (fault&7u)) b|=U6_BLOCK_NTC;
    if (!limits_ok || vreg>U6_BAT_REPORTED_MAX_MV) b|=U6_BLOCK_LIMITS;
    if (!rc_ok || (fault&0xf8u) || (st0&3u)) b|=U6_BLOCK_FAULT;
    if (ce_raw!=1 || (c1&0x20u)) b|=U6_BLOCK_CE;
    if (!rc_ok) b|=U6_BLOCK_IO;
    return b;
}
#endif

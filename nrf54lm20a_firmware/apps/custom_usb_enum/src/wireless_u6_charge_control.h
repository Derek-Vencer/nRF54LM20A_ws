#ifndef NRF54LM20A_WIRELESS_U6_CHARGE_CONTROL_H
#define NRF54LM20A_WIRELESS_U6_CHARGE_CONTROL_H
#include "wireless_u6_charge_diag.h"
#include "wireless_power_policy.h"
/* Only an reviewed hardware-specific source profile may authorize charging.
 * No runtime HID command, default battery limits or generic enable flag. */
struct u6_charge_profile {
    bool approved;
    unsigned min_mv, max_mv, ichg_ma, vreg_mv, ipre_ma, iterm_ma, input_limit_ma;
    uint8_t ntc[3], charge0, timer;
};
static inline bool u6_charge_profile_valid(const struct u6_charge_profile *p)
{
    return p->approved && p->min_mv>=3000 && p->min_mv<p->vreg_mv &&
        p->max_mv>=p->vreg_mv && p->max_mv<=U6_BAT_REPORTED_MAX_MV &&
        p->vreg_mv>=3500 && p->vreg_mv%10==0 &&
        p->ichg_ma>=80 && p->ichg_ma<=3520 && p->ichg_ma%80==0 &&
        p->ipre_ma>=20 && p->ipre_ma<=620 && p->ipre_ma%20==0 &&
        p->ipre_ma<=p->ichg_ma &&
        p->iterm_ma>=10 && p->iterm_ma<=620 && p->iterm_ma%10==0 &&
        p->iterm_ma<=p->ichg_ma &&
        p->input_limit_ma>=100 && p->input_limit_ma<=500 &&
        !(p->ntc[0]&0x80u) && !(p->charge0&0xc0u) &&
        (p->charge0&4u) && (p->timer&4u);
}
static inline bool u6_charge_profile_protection(const struct u6_charge_profile *p,
    const uint8_t ntc[3],uint8_t charge0,uint8_t timer)
{
    return ntc[0]==p->ntc[0] && ntc[1]==p->ntc[1] && ntc[2]==p->ntc[2] &&
        charge0==p->charge0 && timer==p->timer;
}
static inline bool u6_charge_profile_limits(const struct u6_charge_profile *p,
    const struct u6_charge_limits *v)
{
    return v->ichg_ma==p->ichg_ma && v->vreg_mv==p->vreg_mv &&
        v->iprechg_ma==p->ipre_ma && v->iterm_ma==p->iterm_ma &&
        v->iindpm_ma<=p->input_limit_ma;
}
/* Abnormal low voltage cannot be recovered by this controller. */
static inline bool u6_charge_voltage_ok(const struct u6_charge_profile *p,int mv)
{
    return mv>=(int)p->min_mv && mv<=(int)p->max_mv;
}
/* Diagnostic writes only. CE must be physically inactive and STAT high.
 * TS status may be abnormal because this is NOT permission to charge.
 * Other faults, HIZ, watchdog, reset or discharge requests block the probe. */
static inline bool u6_enchg_probe_ok(bool usb_ready,int ce,int stat,
    uint8_t c1,uint8_t st1,uint8_t fault)
{
    return usb_ready && ce==1 && stat==1 && !(c1&0x7fu) &&
        !(st1&0x18u) && !(fault&0xf8u);
}
/* Re-arm diagnostic only on stable changes; UNKNOWN switch debounce is
 * not a new session. The independent charge fault latch is never reset. */
struct u6_probe_session {
    enum wl_supply_mode mode;
    bool external, attempted;
    uint32_t edge, seq;
};
static inline bool u6_probe_session_update(struct u6_probe_session *s,
    enum wl_supply_mode mode,bool external,uint32_t edge)
{
    if(mode==WL_UNKNOWN)return false;
    external=external && (mode==WL_USB || mode==WL_WIRELESS_USB);
    if(s->mode==mode && s->external==external && s->edge==edge)return false;
    s->mode=mode;
    s->external=external;
    s->edge=edge;
    s->attempted=false;
    ++s->seq;
    return true;
}
/* Start/ADC preparation is allowed in either stable cable-connected
 * transport mode, never on battery or during selector debounce. */
static inline bool u6_external_mode_ok(enum wl_supply_mode mode,bool vbus_now,int pg)
{
    return vbus_now && pg==0 && (mode==WL_USB || mode==WL_WIRELESS_USB);
}
static inline bool u6_charge_start_source_ok(enum wl_supply_mode mode,
    bool usb_configured,bool vbus_now,int pg,bool same_usb_session)
{
    return usb_configured && same_usb_session && u6_external_mode_ok(mode,vbus_now,pg);
}
/* Only confirmed cable removal with successful CE/EN_CHG teardown and
 * no fault can re-arm an existing active charge; never clear a fault latch. */
static inline bool u6_clean_remove_ok(bool removed,bool ce_ok,bool clear_ok,bool fault_free)
{
    return removed && ce_ok && clear_ok && fault_free;
}
/* Holding an already qualified charge is independent of the transport
 * switch. UNKNOWN is the debounce interval and is allowed only with
 * independently verified live USB, PG, port configuration and no edge. */
static inline bool u6_charge_hold_source_ok(enum wl_supply_mode mode,
    bool usb_configured,bool vbus_now,int pg,bool same_usb_session)
{
    return usb_configured && vbus_now && pg==0 && same_usb_session &&
        (mode==WL_USB || mode==WL_WIRELESS_USB || mode==WL_UNKNOWN);
}
enum u6_charge_control_state { U6_CHARGE_BLOCKED, U6_CHARGE_QUALIFY,
    U6_CHARGE_ACTIVE, U6_CHARGE_LATCHED };
struct u6_charge_control {
    enum u6_charge_control_state state;
    unsigned good_count;
};
enum u6_charge_action { U6_CHARGE_NONE, U6_CHARGE_START, U6_CHARGE_STOP };
/* One decision per poll; qualification needs two good polls, and the
 * hardware start transaction separately requires a newly completed ADC.
 * Any active fault latches until reboot; no timer-reset retry loop. */
static inline enum u6_charge_action u6_charge_step(struct u6_charge_control *s,
    bool eligible,bool active_ok)
{
    if(s->state==U6_CHARGE_LATCHED)return U6_CHARGE_NONE;
    if(s->state==U6_CHARGE_ACTIVE){
        if(active_ok)return U6_CHARGE_NONE;
        s->state=U6_CHARGE_LATCHED;return U6_CHARGE_STOP;
    }
    if(!eligible){
        s->state=U6_CHARGE_BLOCKED;s->good_count=0;return U6_CHARGE_NONE;
    }
    s->state=U6_CHARGE_QUALIFY;
    if(++s->good_count>=2){s->good_count=0;return U6_CHARGE_START;}
    return U6_CHARGE_NONE;
}
#endif

#include <assert.h>
#include <stdio.h>
#include "wireless_u6_pack_profile.h"
#include "wireless_battery_verify.h"
int main(void)
{
    assert(wl_battery_compare(true,3918,true,3906)==WL_BAT_COMPARE_AGREE);
    assert(wl_battery_compare(true,890,true,890)==WL_BAT_COMPARE_OUT_OF_RANGE);
    assert(wl_battery_compare(true,3918,false,0)==WL_BAT_COMPARE_UNAVAILABLE);
    assert(wl_battery_compare(false,3918,true,3906)==WL_BAT_COMPARE_UNAVAILABLE);
    assert(wl_battery_compare(true,3918,true,3700)==WL_BAT_COMPARE_MISMATCH);
    assert(wl_battery_candidate(WL_BATTERY_REQUEST,false,false,true,WL_SOURCE_BATTERY_CANDIDATE,true,3918,3958,0));
    assert(!wl_battery_candidate(WL_BATTERY_REQUEST,false,false,true,WL_SOURCE_BATTERY_CANDIDATE,true,3918,3958,5145));
    assert(!wl_battery_candidate(WL_BATTERY_REQUEST,false,false,true,WL_SOURCE_BATTERY_CANDIDATE,false,3918,3958,0));
    assert(!wl_battery_candidate(WL_USB,false,false,true,WL_SOURCE_BATTERY_CANDIDATE,true,3918,3958,0));
    assert(!wl_battery_candidate(WL_BATTERY_REQUEST,false,false,false,WL_SOURCE_BATTERY_CANDIDATE,true,3918,3958,0));
    unsigned ppm=0;
    assert(U6_PACK_CAPACITY_MAH==4200 && U6_PACK_STANDARD_MA==840);
    assert(!u6_pack_voltage_diagnostic_ok(888));
    assert(!u6_pack_voltage_diagnostic_ok(2999));
    assert(u6_pack_voltage_diagnostic_ok(3700));
    assert(!u6_pack_voltage_diagnostic_ok(4201));
    assert(u6_pack_ts_ratio(615,&ppm) && ppm==591015);
    assert(!u6_pack_ts_ratio(0,&ppm));
    assert(!u6_pack_ts_ratio(0x3ff,&ppm));
    assert(!u6_pack_ts_ratio(0x1000,&ppm));
    assert(!u6_pack_fresh_agrees(true,894,true,892));
    assert(!u6_pack_fresh_agrees(true,3920,true,894));
    assert(!u6_pack_fresh_agrees(false,3920,true,3920));
    assert(!u6_pack_fresh_agrees(true,3920,false,3920));
    assert(u6_pack_fresh_agrees(true,3920,true,3900));
    assert(!u6_pack_fresh_agrees(true,3920,true,3819));
    assert(!u6_pack_fresh_agrees(true,4201,true,4200));
    assert(u6_pack_adc_matches(true,890,true,890));
    assert(!u6_pack_fresh_agrees(true,890,true,890));
    assert(!u6_pack_adc_matches(true,890,true,3920));
    assert(u6_enchg_probe_ok(true,1,1,0x80,1,5));
    assert(!u6_enchg_probe_ok(true,0,1,0x80,1,5));
    assert(!u6_enchg_probe_ok(true,1,0,0x80,1,5));
    assert(!u6_enchg_probe_ok(false,1,1,0x80,1,5));
    assert(!u6_enchg_probe_ok(true,1,1,0xa0,1,5));
    assert(!u6_enchg_probe_ok(true,1,1,0x80,9,5));
    assert(!u6_enchg_probe_ok(true,1,1,0x80,1,0x45));
    struct u6_probe_session session={0};
    assert(u6_probe_session_update(&session,WL_USB,true,0));
    assert(session.seq==1 && session.external && !session.attempted);
    session.attempted=true;
    assert(!u6_probe_session_update(&session,WL_UNKNOWN,true,0));
    assert(!u6_probe_session_update(&session,WL_USB,true,0));
    assert(session.attempted);
    assert(u6_probe_session_update(&session,WL_WIRELESS_USB,true,0));
    assert(session.seq==2 && session.external && !session.attempted);
    session.attempted=true;
    assert(u6_probe_session_update(&session,WL_BATTERY_REQUEST,false,1));
    assert(!session.external);
    assert(u6_probe_session_update(&session,WL_WIRELESS_USB,true,1));
    assert(session.external && !session.attempted);
    session.attempted=true;
    assert(u6_probe_session_update(&session,WL_USB,true,1));
    assert(session.external && !session.attempted);
    /* An already qualified charge survives the switch debounce and both
     * cable-connected modes, but never cable removal or source faults. */
    assert(u6_charge_hold_source_ok(WL_USB,true,true,0,true));
    assert(u6_charge_hold_source_ok(WL_UNKNOWN,true,true,0,true));
    assert(u6_charge_hold_source_ok(WL_WIRELESS_USB,true,true,0,true));
    assert(!u6_charge_hold_source_ok(WL_WIRELESS_USB,true,false,0,true));
    assert(!u6_charge_hold_source_ok(WL_WIRELESS_USB,true,true,1,true));
    assert(!u6_charge_hold_source_ok(WL_USB,false,true,0,true));
    assert(!u6_charge_hold_source_ok(WL_USB,true,true,0,false));
    assert(!u6_charge_hold_source_ok(WL_BATTERY_REQUEST,true,true,0,true));
    assert(!u6_charge_hold_source_ok(WL_OFF_REQUEST,true,true,0,true));
    struct u6_charge_control held={.state=U6_CHARGE_ACTIVE};
    assert(u6_charge_step(&held,false,u6_charge_hold_source_ok(WL_UNKNOWN,true,true,0,true))==U6_CHARGE_NONE);
    assert(u6_charge_step(&held,false,u6_charge_hold_source_ok(WL_WIRELESS_USB,true,true,0,true))==U6_CHARGE_NONE);
    assert(held.state==U6_CHARGE_ACTIVE);
    assert(u6_charge_step(&held,false,u6_charge_hold_source_ok(WL_USB,true,false,0,false))==U6_CHARGE_STOP);
    assert(held.state==U6_CHARGE_LATCHED);
    assert(u6_charge_step(&held,true,true)==U6_CHARGE_NONE);
    struct u6_charge_control c={0};
    assert(!u6_charge_profile_valid(&u6_pack_profile));
    assert(u6_charge_step(&c,false,false)==U6_CHARGE_NONE);
    assert(c.state==U6_CHARGE_BLOCKED);
    /* Synthetic unit-test profile only. Not a product setting. */
    struct u6_charge_profile p={true,3200,4180,320,4150,80,40,500,{0x3d,0x25,0x3f},6,0x5c};
    assert(u6_charge_profile_valid(&p));
    assert(!u6_charge_voltage_ok(&p,888));
    assert(!u6_charge_voltage_ok(&p,4190));
    assert(u6_charge_voltage_ok(&p,3700));
    assert(u6_charge_profile_protection(&p,p.ntc,6,0x5c));
    assert(!u6_charge_profile_protection(&p,p.ntc,6,0x58));
    struct u6_charge_limits l={320,4150,500,80,40};
    assert(u6_charge_profile_limits(&p,&l));
    l.iindpm_ma=520;assert(!u6_charge_profile_limits(&p,&l));
    assert(u6_charge_step(&c,true,false)==U6_CHARGE_NONE);
    assert(u6_charge_step(&c,false,false)==U6_CHARGE_NONE);
    assert(u6_charge_step(&c,true,false)==U6_CHARGE_NONE);
    assert(u6_charge_step(&c,true,false)==U6_CHARGE_START);
    c.state=U6_CHARGE_ACTIVE;
    assert(u6_charge_step(&c,true,true)==U6_CHARGE_NONE);
    assert(u6_charge_step(&c,true,false)==U6_CHARGE_STOP);
    assert(c.state==U6_CHARGE_LATCHED);
    assert(u6_charge_step(&c,true,true)==U6_CHARGE_NONE);
    p.timer=0x58;assert(!u6_charge_profile_valid(&p));
    p.timer=0x5c;p.ntc[0]=0x80;assert(!u6_charge_profile_valid(&p));
    p.ntc[0]=0x3d;p.min_mv=888;assert(!u6_charge_profile_valid(&p));
    puts("U6_CHARGE_CONTROL_SELFTEST PASS");
}

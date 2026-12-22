#include <assert.h>
#include <stdio.h>
#include "wireless_power_policy.h"
int main(void)
{
    const enum wl_supply_mode modes[] = {WL_WIRELESS_USB, WL_USB, WL_BATTERY_REQUEST, WL_OFF_REQUEST};
    for (unsigned i=0; i<4; i++) {
        assert(wl_mode(i,3,i,3)==modes[i]);
        assert(wl_mode(i,1,i,3)==WL_UNKNOWN);
        assert(wl_mode(i,3,i^1,3)==WL_UNKNOWN);
        assert(wl_can_write(modes[i],true,true)==(i==1));
        assert(!wl_can_write(modes[i],false,true));
        assert(!wl_can_write(modes[i],true,false));
    }
    for (unsigned v=0; v<256; v++) {
        assert((wl_ctrl1_inhibit(v)&0x7fu)==0);
        assert((wl_ctrl1_inhibit(v)&~0x7fu)==(v&~0x7fu));
        assert((wl_ctrl3_normal(v)&0x4bu)==0);
        assert((wl_ctrl3_normal(v)&~0x4bu)==(v&~0x4bu));
    }
    assert(wl_id_ok(2) && !wl_id_ok(0) && !wl_id_ok(0x0a) && !wl_id_ok(0xff));
    assert(wl_hold_wanted(false,true,true));
    assert(wl_hold_wanted(true,true,false)); /* VBUS transition */
    assert(!wl_hold_wanted(true,false,true)); /* raw switch release */
    assert(!wl_hold_wanted(false,true,false));
    assert(wl_path_normal(0x80,0x04,0));
    assert(!wl_path_normal(0x81,0x04,0));
    assert(!wl_path_normal(0xa1,0x04,0));
    assert(!wl_path_normal(0x80,0x06,0));
    assert(!wl_path_normal(0x80,0x04,0x40));
    assert(wl_source_eval(WL_WIRELESS_USB,0,1,4,0)==WL_SOURCE_USB);
    assert(wl_source_eval(WL_BATTERY_REQUEST,1,0,4,0x80)==WL_SOURCE_BATTERY_CANDIDATE);
    assert(wl_source_eval(WL_BATTERY_REQUEST,0,0,4,0)==WL_SOURCE_UNKNOWN);
    assert(wl_source_eval(WL_BATTERY_REQUEST,1,1,4,0)==WL_SOURCE_UNKNOWN);
    assert(wl_source_eval(WL_UNKNOWN,1,0,4,0)==WL_SOURCE_UNKNOWN);
    assert(wl_source_eval(WL_BATTERY_REQUEST,1,0,4,0x40)==WL_SOURCE_UNKNOWN);
    for (unsigned cmd=0;cmd<=0xffffu;++cmd) {
        bool known=cmd==0 || cmd==1 || cmd==2 || cmd==4 || cmd==8;
        assert(wl_gauge_query_allowed((uint16_t)cmd)==known);
    }
    puts("WIRELESS_POWER_POLICY_SELFTEST PASS");
    return 0;
}

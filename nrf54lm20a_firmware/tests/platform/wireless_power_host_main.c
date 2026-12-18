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
        assert(wl_can_write(modes[i],true,true)==(i<2));
        assert(!wl_can_write(modes[i],false,true));
        assert(!wl_can_write(modes[i],true,false));
    }
    for (unsigned v=0; v<256; v++) {
        assert((wl_ctrl1_inhibit(v)&0x64u)==0);
        assert((wl_ctrl1_inhibit(v)&~0x64u)==(v&~0x64u));
        assert((wl_ctrl3_normal(v)&0x4bu)==0);
        assert((wl_ctrl3_normal(v)&~0x4bu)==(v&~0x4bu));
    }
    assert(wl_id_ok(2) && !wl_id_ok(0) && !wl_id_ok(0x0a) && !wl_id_ok(0xff));
    puts("WIRELESS_POWER_POLICY_SELFTEST PASS");
    return 0;
}

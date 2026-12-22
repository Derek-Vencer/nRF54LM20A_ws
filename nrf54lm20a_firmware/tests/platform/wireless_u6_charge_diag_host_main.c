#include <assert.h>
#include <stdio.h>
#include "wireless_u6_charge_diag.h"
int main(void)
{
    const uint16_t defaults[]={0x0340,0x0d20,0x0a00,0x0050,0x0030};
    struct u6_charge_limits v;
    assert(u6_charge_decode(defaults,&v));
    assert(v.ichg_ma==1040 && v.vreg_mv==4200 && v.iindpm_ma==3200);
    assert(v.iprechg_ma==100 && v.iterm_ma==60);
    unsigned b=u6_charge_blockers(true,true,888,true,true,4200,1,0x80,0x3d,0x10,5);
    assert(b==(U6_BLOCK_PACK_UNVERIFIED|U6_BLOCK_VBAT_LOW|U6_BLOCK_NTC));
    b=u6_charge_blockers(true,true,3700,true,true,4200,1,0x80,0x3d,0,0);
    assert(b==U6_BLOCK_PACK_UNVERIFIED);
    b=u6_charge_blockers(false,false,0,false,false,0,-1,0,0,0,0);
    assert(b&(U6_BLOCK_ADC|U6_BLOCK_USB|U6_BLOCK_IO));
    b=u6_charge_blockers(true,true,4300,true,true,4300,0,0x20,0x80,2,0x40);
    assert((b&(U6_BLOCK_VBAT_HIGH|U6_BLOCK_LIMITS|U6_BLOCK_NTC|U6_BLOCK_CE|U6_BLOCK_FAULT))==
           (U6_BLOCK_VBAT_HIGH|U6_BLOCK_LIMITS|U6_BLOCK_NTC|U6_BLOCK_CE|U6_BLOCK_FAULT));
    const uint16_t reserved[]={0x0341,0x0d20,0x0a00,0x0050,0x0030};
    assert(!u6_charge_decode(reserved,&v));
    puts("U6_CHARGE_CONDITION_SELFTEST PASS");
}

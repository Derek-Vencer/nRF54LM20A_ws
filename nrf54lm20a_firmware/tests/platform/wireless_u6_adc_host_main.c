#include <assert.h>
#include <stdio.h>
#include "wireless_u6_adc.h"
static void check(enum u6_adc_channel ch,uint16_t raw,int expected)
{
    int value=0;
    assert(u6_adc_decode(ch,raw,&value));
    assert(value==expected);
}
int main(void)
{
    int value=123;
    assert(u6_adc_regs[U6_VBAT]==0x30 && u6_adc_regs[U6_IBAT]==0x2a);
    assert(u6_adc_regs[U6_VSYS]==0x32 && u6_adc_regs[U6_VBUS]==0x2c);
    assert(u6_adc_regs[U6_IBUS]==0x28 && u6_adc_regs[U6_VPMID]==0x2e);
    assert(U6_ADC_CONFIG==0x80 && U6_ADC_CHANNELS==0x06);
    check(U6_VBAT,4000,3980);
    check(U6_VSYS,4000,3980);
    check(U6_VBUS,5040,5002);
    check(U6_VPMID,5040,5002);
    check(U6_VBAT,892,888);
    check(U6_IBAT,0x03e8,1000);
    check(U6_IBAT,0xfc18,-1000);
    check(U6_IBUS,0x00c8,200);
    check(U6_IBUS,0xff38,-200);
    check(U6_IBAT,0xe2b4,-7500);
    check(U6_IBUS,0xf060,-4000);
    check(U6_VBUS,0,0);
    assert(!u6_adc_decode(U6_IBAT,0x8000,&value));
    assert(!u6_adc_decode(U6_IBAT,0x0001,&value));
    assert(!u6_adc_decode(U6_IBUS,0x8000,&value));
    assert(!u6_adc_decode(U6_VBAT,0x2000,&value));
    assert(!u6_adc_decode(U6_VSYS,0x1ffe,&value));
    assert(!u6_adc_decode(U6_VBUS,0x8000,&value));
    assert(!u6_adc_decode(U6_VBUS,0x7ffc,&value));
    assert(value==123);
    puts("U6_ADC_SELFTEST PASS");
}

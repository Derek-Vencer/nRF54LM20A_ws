#include "power_telemetry_wire.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    const struct power_telemetry_sample s={
        .mode=1,.external=1,.charging=0,.valid=0x37,
        .t=1234,.adc_t=1200,.u8v=4021,.u8i=-5,
        .u6v=4032,.u6i=0,.vbus=5145,.ibus=44
    };
    const uint8_t expected[32]={
        0x50,0x57,0x52,1,1,1,0,0x37,
        0xd2,0x04,0,0,0xb0,0x04,0,0,
        0xb5,0x0f,0xfb,0xff,0xc0,0x0f,0,0,
        0x19,0x14,0x2c,0,0,0,0,0
    };
    uint8_t out[32];
    power_telemetry_encode(out,&s);
    assert(!memcmp(expected,out,sizeof(out)));
    power_telemetry_encode(out,NULL);
    assert(!memcmp(out,"PWR\x01",4));
    for(unsigned i=4;i<sizeof(out);++i)assert(out[i]==0);
    puts("[POWER_TELEMETRY_SELFTEST] PASS 32-byte LE wire format, signed current, no-sample reply");
    return 0;
}

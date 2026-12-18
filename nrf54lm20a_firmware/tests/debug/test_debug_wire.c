#include "debug_wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv)
{
    uint8_t data[NRF54LM20A_DEBUG_RECORD], out[64];
    for (size_t i=0; i<sizeof(data); ++i) data[i]=(uint8_t)('a'+i%26);
    for (size_t len=1; len<=sizeof(data); ++len) {
        uint16_t seq=65532;
        for (size_t pos=0; pos<len;) {
            size_t n=nrf54lm20a_debug_encode(out,data,len,pos,seq,1);
            assert(n>0 && n<=56 && n<=len-pos);
            assert(out[0]==0xa5 && out[1]==0x5a && out[2]==1 && out[7]==0);
            assert(out[4]==(uint8_t)seq && out[5]==(uint8_t)(seq>>8));
            assert(out[6]==n && !memcmp(out+8,data+pos,n));
            assert(out[3]==((pos==0?1:0)|(pos+n==len?6:0)));
            for (size_t i=8+n;i<64;++i) assert(out[i]==0);
            pos+=n; ++seq;
        }
    }
    memset(out,0x99,sizeof(out));
    assert(!nrf54lm20a_debug_encode(out,data,0,0,0,0));
    assert(!nrf54lm20a_debug_encode(out,data,1025,0,0,0));
    assert(!nrf54lm20a_debug_encode(out,data,56,56,0,0));
    assert(!nrf54lm20a_debug_encode(out,data,100,1,0,0));
    assert(!nrf54lm20a_debug_encode(out,NULL,1,0,0,0));
    assert(!nrf54lm20a_debug_encode(NULL,data,1,0,0,0));
    for (size_t i=0;i<64;++i) assert(out[i]==0x99);
    if (argc==2) {
        FILE *f=fopen(argv[1],"wb"); assert(f);
        uint16_t seq=65534;
        for (size_t pos=0;pos<sizeof(data);) {
            pos+=nrf54lm20a_debug_encode(out,data,sizeof(data),pos,seq++,1);
            assert(fwrite(out,1,64,f)==64);
        }
        assert(!fclose(f));
    }
    puts("[DEBUG_WIRE_SELFTEST] PASS (all record lengths, flags, padding, wrap and bounds)");
    return 0;
}

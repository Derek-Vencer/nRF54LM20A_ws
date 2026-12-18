#include "hid_wire.h"
#include "nkro_policy.h"
#include <assert.h>
#include <stdio.h>
static void key(uint8_t b[30],unsigned int usage,bool on){unsigned int i=usage-4u;uint8_t mask=(uint8_t)(1u<<(i%8));if(on)b[2+i/8]|=mask;else b[2+i/8]&=(uint8_t)~mask;}
int main(void){
    uint8_t raw[30]={1,0x93},out[30],check[30]={1,0x93};
    for(unsigned int i=4;i<11;++i)key(raw,i,true);
    key(raw,0xdf,true);key(raw,0x7f,true);
    assert(km_wire_format(raw,30,out,false,true)==30&&!memcmp(raw,out,30));
    assert(km_wire_format(raw,30,out,false,false)==30);
    for(unsigned int i=4;i<10;++i)key(check,i,true);
    assert(!memcmp(check,out,30));
    assert(km_wire_format(raw,30,out,true,true)==8&&out[0]==0x93&&out[1]==0);
    for(unsigned int i=2;i<8;++i)assert(out[i]==1);
    assert(km_wire_format(raw,30,out,true,false)==8&&out[2]==1&&out[7]==1);
    key(raw,10,false);key(raw,0xdf,false);key(raw,0x7f,false);
    assert(km_wire_format(raw,30,out,true,true)==8);
    for(unsigned int i=0;i<6;++i)assert(out[i+2]==i+4);
    key(raw,4,false);key(raw,0xdf,true);
    assert(km_wire_format(raw,30,raw,true,false)==8&&raw[0]==0x93&&raw[1]==0&&raw[2]==5&&raw[7]==0xdf);
    uint8_t media[3]={2,0xe9,0};assert(km_wire_format(media,3,out,true,true)==0);
    assert(km_wire_format(media,3,out,false,false)==3&&!memcmp(media,out,3));
    uint8_t empty[30]={1};assert(km_wire_format(empty,30,out,true,true)==8);
    for(unsigned int i=0;i<8;++i)assert(!out[i]);
    assert(km_wire_format(empty,30,out,false,false)==30&&!memcmp(empty,out,30));
    empty[1]=255;assert(km_wire_format(empty,30,out,true,false)==8&&out[0]==255&&out[2]==0);
    assert(km_wire_format(empty,30,out,false,false)==30&&out[1]==255);
    uint8_t bad[30]={9};assert(!km_wire_format(bad,30,out,true,true));
    struct nkro_policy p;nkro_policy_init(&p,true,0);
    assert(p.enabled&&p.saved&&!p.pending);
    nkro_policy_toggle(&p);assert(p.enabled&&p.pending&&!p.target);
    nkro_policy_complete(&p,-EBUSY);assert(p.enabled&&p.pending);
    nkro_policy_complete(&p,-EIO);assert(p.enabled&&!p.pending&&p.rc==-EIO);
    nkro_policy_toggle(&p);nkro_policy_complete(&p,0);assert(!p.enabled&&p.saved&&!p.pending);
    nkro_policy_request(&p,false);assert(!p.pending);
    nkro_policy_toggle(&p);nkro_policy_toggle(&p);assert(!p.pending&&!p.enabled);
    uint8_t nv[NKRO_NV_BYTES];uint32_t e=0;bool on=true;
    nkro_nv_encode(nv,0x12345678u,false);assert(!nkro_nv_decode(nv,&e,&on)&&e==0x12345678u&&!on);
    nkro_policy_init(&p,on,0);assert(!p.enabled);
    nv[5]=2;assert(nkro_nv_decode(nv,&e,&on)==-EINVAL);
    nkro_nv_encode(nv,0,true);assert(nkro_nv_decode(nv,&e,&on)==-EINVAL);
    nkro_policy_init(&p,true,0);assert(p.enabled&&p.saved);
    nkro_policy_init(&p,true,-EIO);nkro_policy_request(&p,true);assert(p.pending&&!p.saved);nkro_policy_complete(&p,0);assert(p.saved);
    puts("[NKRO_BOOT_SELFTEST] PASS 30-byte NKRO, 6KRO limit, 8-byte boot, ErrorRollOver, modifiers, consumer, release, persistence policy and codec");
    return 0;
}

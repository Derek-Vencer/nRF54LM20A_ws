#include "encoder_remap.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[ENCODER_REMAP_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
int main(void)
{
    static struct km_state k;
    static const km_layers defaults={0};
    CHECK(!km_init(&k,defaults)&&km_rotary_defaults_ok(&k));
    CHECK(!km_set(&k,0,0,0,16,KM_CONSUMER(0xe9)));
    CHECK(!km_set(&k,0,1,0,16,KM_TRANSPARENT));
    CHECK(!km_set(&k,0,2,0,16,5));
    CHECK(!km_set(&k,1,0,3,16,KM_CONSUMER(0xea)));
    CHECK(km_rotary_defaults_ok(&k));
    CHECK(!km_set(&k,2,2,3,16,KM_LAYER(1)));
    CHECK(!km_rotary_defaults_ok(&k));
    CHECK(!km_set(&k,2,2,3,16,KM_PROFILE_SELECT(1)));
    CHECK(!km_rotary_defaults_ok(&k));
    CHECK(!km_set(&k,2,2,3,16,KM_LOCAL(1)));
    CHECK(!km_rotary_defaults_ok(&k));
    CHECK(!km_set(&k,2,2,3,16,KM_TRANSPARENT));
    CHECK(km_rotary_defaults_ok(&k));
    k.map[0][0][0][16]=KM_TRANSPARENT;
    CHECK(!km_rotary_defaults_ok(&k));
    k.map[0][0][0][16]=KM_CONSUMER(0xe9);
    CHECK(km_rotary_defaults_ok(&k));
    CHECK(km_rotary_resolve(&k,0,1)==KM_CONSUMER(0xe9));
    CHECK(!km_set_active_layer(&k,1)&&km_rotary_resolve(&k,0,1)==KM_CONSUMER(0xe9));
    CHECK(!km_set_active_layer(&k,2)&&km_rotary_resolve(&k,0,1)==5);
    k.profile=1;CHECK(!km_set_active_layer(&k,0)&&km_rotary_resolve(&k,1,-1)==KM_CONSUMER(0xea));
    CHECK(!km_rotary_valid(KM_LAYER(1),0)&&!km_rotary_valid(KM_PROFILE_NEXT,1));
    CHECK(!km_rotary_valid(KM_TRANSPARENT,0)&&km_rotary_valid(KM_TRANSPARENT,1));
    uint8_t kb[30]={1,2,1},m[KM_MEDIA_REPORT_SIZE]={2,0,0},out[30];
    CHECK(km_rotary_press(5,kb,m,out)==30&&out[1]==2&&out[2]==3&&kb[2]==1);
    CHECK(km_rotary_press(4,kb,m,out)==0);
    CHECK(km_rotary_press(0xe0,kb,m,out)==30&&out[1]==3&&kb[1]==2);
    CHECK(km_rotary_press(0xdf,kb,m,out)==30&&out[29]==8);
    static const uint16_t usages[KM_CONSUMER_COUNT]={
        0xb5,0xb6,0xcd,0xe2,0xe9,0xea,0x6f,0x70,
        0xb7,0xb3,0xb4,0xcc,0x183,0x18a,0x192,0x194,
        0x221,0x223,0x224,0x225,0x226,0x227,0x22a,0x19f,
        0x1cb,0x29f,0x2a0,0x196
    };
    for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i){
        CHECK(km_rotary_valid(KM_CONSUMER(usages[i]),0));
        CHECK(km_rotary_press(KM_CONSUMER(usages[i]),kb,m,out)==KM_MEDIA_REPORT_SIZE);
        CHECK(out[0]==2&&out[1]==(uint8_t)usages[i]&&out[2]==(uint8_t)(usages[i]>>8)&&m[1]==0&&m[2]==0);
    }
    m[1]=0xcd;
    CHECK(km_rotary_press(KM_CONSUMER(0xcd),kb,m,out)==0);
    CHECK(km_rotary_press(KM_CONSUMER(0x6f),kb,m,out)==0);
    CHECK(m[1]==0xcd&&m[2]==0);
    CHECK(km_rotary_press(KM_PROFILE_NEXT,kb,m,out)<0);
    puts("[ENCODER_REMAP_SELFTEST] PASS");return 0;
}

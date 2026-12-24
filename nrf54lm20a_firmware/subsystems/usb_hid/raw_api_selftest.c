#include "raw_api.h"
#include <string.h>
#define CHECK(x) do { if(!(x))return __LINE__; }while(0)
int raw_api_selftest(void)
{
    static struct km_state k;
    static const km_layers defaults={
        {{4,KM_LAYER(1),KM_PROFILE_NEXT,0,0,0}},
        {{5,KM_TRANSPARENT,KM_TRANSPARENT,KM_LAYER(2)}},
        {{6,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT}}
    };
    uint8_t q[RAW_API_SIZE]={0xfa,RAW_API_VERSION},out[RAW_API_SIZE];
    struct nrf54lm20a_matrix_frame frame={0};
    struct km_output o;
    CHECK(!km_init(&k,defaults));
    CHECK(raw_api_dispatch(&k,"0.2.5.10.1",q,2,out)==1);
    CHECK(!strcmp((const char *)out,"FW 0.2.5.10.1"));
    q[1]=RAW_API_PROFILE_GET;
    CHECK(raw_api_dispatch(&k,"x",q,32,out)==1&&out[0]==1&&out[1]==1&&out[2]==0);
    CHECK(out[3]=='K'&&out[4]=='M'&&out[5]==1&&out[31]==0);
    frame.s[0]=1;CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4));
    q[1]=RAW_API_PROFILE_SET;q[2]=2;
    CHECK(raw_api_dispatch(&k,"x",q,32,out)==0&&k.profile==1);
    q[2]=0;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0&&k.profile==1);
    q[2]=4;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0&&k.profile==1);
    q[2]=3;CHECK(raw_api_dispatch(&k,"x",q,2,out)<0&&k.profile==1);
    q[1]=RAW_API_KEY_SET;q[2]=2;q[3]=0;q[4]=0;q[5]=0;q[6]=0;q[7]=7;
    CHECK(raw_api_dispatch(&k,"x",q,32,out)==0&&k.map[1][0][0][0]==7&&k.map[0][0][0][0]==4);
    CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4)&&!nrf54lm20a_key_pressed(&o.keys,7));
    frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,4));
    frame.s[0]=1;CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,7));
    frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0));
    frame.s[0]=2;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==3);
    q[1]=RAW_API_PROFILE_GET;
    CHECK(raw_api_dispatch(&k,"x",q,32,out)==1&&out[0]==2&&out[1]==3&&out[2]==1);
    frame.s[0]=10;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==7);
    CHECK(raw_api_dispatch(&k,"x",q,32,out)==1&&out[1]==7&&out[2]==2);
    frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==1);
    q[1]=RAW_API_KEY_GET;q[2]=2;q[3]=0;q[4]=0;q[5]=0;
    CHECK(raw_api_dispatch(&k,"x",q,6,out)==1&&out[0]==2&&out[1]==0&&out[2]==0&&out[3]==0&&out[4]==0&&out[5]==7);
    q[1]=RAW_API_KEY_SET;q[4]=16;q[5]=7;q[6]=0x10;q[7]=0xcd;
    CHECK(raw_api_dispatch(&k,"x",q,8,out)==0&&k.map[1][0][7][16]==KM_CONSUMER(0xcd));
    q[4]=17;CHECK(raw_api_dispatch(&k,"x",q,8,out)<0);
    q[4]=16;q[5]=8;CHECK(raw_api_dispatch(&k,"x",q,8,out)<0);
    q[5]=7;q[3]=3;CHECK(raw_api_dispatch(&k,"x",q,8,out)<0);
    q[3]=0;q[6]=0x7e;q[7]=0x42;CHECK(raw_api_dispatch(&k,"x",q,8,out)<0&&k.map[1][0][7][16]==KM_CONSUMER(0xcd));
    q[6]=0xff;q[7]=0xff;CHECK(raw_api_dispatch(&k,"x",q,8,out)<0);
    q[3]=2;CHECK(raw_api_dispatch(&k,"x",q,8,out)==0);
    /* Independent test of all nine selections, plus physical and held actions. */
    CHECK(!km_init(&k,defaults));
    CHECK(k.forced_layer==KM_LAYER_AUTO);
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l)
            CHECK(!km_set(&k,p,l,0,0,(km_action)(4+3*p+l)));
    for(unsigned int p=0;p<KM_PROFILES;++p){
        q[1]=RAW_API_PROFILE_SET;q[2]=(uint8_t)(p+1);
        CHECK(raw_api_dispatch(&k,"x",q,3,out)==0);
        for(unsigned int l=0;l<KM_LAYERS;++l){
            uint8_t mask=(uint8_t)((1u<<(l+1u))-1u);
            q[1]=RAW_API_LAYER_SET;q[2]=(uint8_t)l;
            CHECK(raw_api_dispatch(&k,"x",q,3,out)==0);
            q[1]=RAW_API_LAYER_GET;
            CHECK(raw_api_dispatch(&k,"x",q,2,out)==1&&out[0]==l&&out[1]==mask&&out[2]==l&&out[3]==p+1);
            CHECK(out[4]=='L'&&out[5]=='Y'&&out[6]==1&&out[31]==0);
            q[1]=RAW_API_PROFILE_GET;
            CHECK(raw_api_dispatch(&k,"x",q,2,out)==1&&out[0]==p+1&&out[1]==mask&&out[2]==l&&out[6]=='L'&&out[7]=='Y'&&out[8]==1&&out[9]==l);
            frame.s[0]=1;CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4+3*p+l));
            frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,4+3*p+l));
        }
    }
    /* Each profile was set to L2; release retains old action. */
    q[1]=RAW_API_PROFILE_SET;q[2]=1;CHECK(raw_api_dispatch(&k,"x",q,3,out)==0&&k.layers==7);
    frame.s[0]=1;CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,6));
    q[1]=RAW_API_LAYER_SET;q[2]=0;CHECK(raw_api_dispatch(&k,"x",q,3,out)==0&&k.layers==1);
    CHECK(!km_update(&k,&frame,&o,0)&&nrf54lm20a_key_pressed(&o.keys,6)&&!nrf54lm20a_key_pressed(&o.keys,4));
    frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,6));
    frame.s[0]=2;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==1); /* Fn held, forced L0 */
    q[2]=3;CHECK(raw_api_dispatch(&k,"x",q,3,out)<0&&k.forced_layer==0);
    q[2]=2;CHECK(raw_api_dispatch(&k,"x",q,2,out)<0&&k.forced_layer==0);
    q[2]=KM_LAYER_AUTO;CHECK(raw_api_dispatch(&k,"x",q,3,out)==0&&k.layers==3);
    frame.s[0]=10;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==7);
    frame.s[0]=0;CHECK(!km_update(&k,&frame,&o,0)&&k.layers==1);
    q[2]=2;CHECK(raw_api_dispatch(&k,"x",q,3,out)==0&&k.layers==7);
    km_reset(&k);CHECK(k.forced_layer==2&&k.layers==7&&k.map[2][2][0][0]==12);
    CHECK(!km_set_active_layer(&k,1));
    CHECK(!km_select_profile(&k,1)&&k.forced_layer==2&&k.layers==7);
    CHECK(!km_select_profile(&k,2)&&!km_set_active_layer(&k,KM_LAYER_AUTO));
    CHECK(!km_select_profile(&k,0)&&k.forced_layer==1&&k.layers==3);
    CHECK(!km_select_profile(&k,2)&&k.forced_layer==KM_LAYER_AUTO&&k.layers==1);
    /* Extended Consumer codes survive FA62/70 unchanged. */
    q[1]=RAW_API_KEY_SET;q[2]=2;q[3]=1;q[4]=1;q[5]=3;q[6]=0x10;q[7]=0x6f;
    CHECK(raw_api_dispatch(&k,"x",q,8,out)==0);
    q[1]=RAW_API_KEY_GET;
    CHECK(raw_api_dispatch(&k,"x",q,6,out)==1&&out[4]==0x10&&out[5]==0x6f);
    q[1]=RAW_API_KEY_SET;q[4]=16;q[5]=2;q[7]=0x70;
    CHECK(raw_api_dispatch(&k,"x",q,8,out)==0);
    q[1]=RAW_API_KEY_GET;
    CHECK(raw_api_dispatch(&k,"x",q,6,out)==1&&out[4]==0x10&&out[5]==0x70);
    q[1]=RAW_API_PROFILE_GET;
    CHECK(raw_api_dispatch(&k,"x",q,2,out)==1&&out[19]=='C'&&out[20]=='C'&&out[21]==1);
    CHECK(out[22]=='C'&&out[23]=='M'&&out[24]==1);
    static const uint16_t usages[KM_CONSUMER_COUNT]={
        0xb5,0xb6,0xcd,0xe2,0xe9,0xea,0x6f,0x70,
        0xb7,0xb3,0xb4,0xcc,0x183,0x18a,0x192,0x194,
        0x221,0x223,0x224,0x225,0x226,0x227,0x22a,0x19f,
        0x1cb,0x29f,0x2a0,0x196
    };
    for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i){
        km_action a=KM_CONSUMER(usages[i]);
        for(unsigned int rotary=0;rotary<2;++rotary){
            q[1]=RAW_API_KEY_SET;q[2]=3;q[3]=2;q[4]=rotary?16:1;q[5]=rotary?0:3;
            q[6]=(uint8_t)(a>>8);q[7]=(uint8_t)a;
            CHECK(raw_api_dispatch(&k,"x",q,8,out)==0);
            q[1]=RAW_API_KEY_GET;
            CHECK(raw_api_dispatch(&k,"x",q,6,out)==1&&out[0]==3&&out[1]==2&&out[2]==q[4]&&out[3]==q[5]&&out[4]==q[6]&&out[5]==q[7]);
        }
    }
    memset(q,0,sizeof(q));q[0]=0xfa;q[1]=RAW_API_KEY_BATCH;q[2]=3;q[3]=2;q[4]=12;
    for(unsigned int i=0;i<12u;++i)q[5+i]=(uint8_t)(i*11u);
    CHECK(raw_api_dispatch(&k,"x",q,17,out)==1&&out[0]=='K'&&out[1]=='B'&&out[5]==12);
    for(unsigned int i=0;i<12u;++i){
        uint16_t a=(uint16_t)((uint16_t)out[8+2*i]<<8|out[9+2*i]);
        CHECK(a==k.map[2][2][q[5+i]%8u][q[5+i]/8u]);
    }
    q[4]=13;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0);
    q[4]=1;q[5]=255;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0);
    q[5]=0;CHECK(raw_api_dispatch(&k,"x",q,5,out)<0);
    q[1]=0x03;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0);
    q[0]=0;CHECK(raw_api_dispatch(&k,"x",q,32,out)<0);
    return 0;
}


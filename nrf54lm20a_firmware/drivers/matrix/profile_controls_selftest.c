#include "raw_api.h"
#include "keymap_store.h"
#include "encoder_remap.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if(!(x)){printf("[PROFILE_CONTROLS_SELFTEST] FAIL line=%d\n",__LINE__);return 1;} }while(0)
int main(void)
{
    static struct km_state k,restored;
    static uint8_t record[KM_STORE_SIZE];
    static const km_layers defaults={0};
    struct nrf54lm20a_matrix_frame f={0};
    struct km_output o;
    uint8_t q[RAW_API_SIZE]={0xfa,RAW_API_PROFILE_GET},reply[RAW_API_SIZE];
    static const km_action actions[]={KM_PROFILE_NEXT,KM_PROFILE_SELECT(1),KM_PROFILE_SELECT(2),KM_PROFILE_SELECT(3),KM_LAYER(1),KM_LAYER(2)};
    CHECK(!km_init(&k,defaults));
    CHECK(raw_api_dispatch(&k,"0.2.5.11.4",q,2,reply)==1&&!memcmp(reply+25,"PC\1",3));
    /* Map the six controls in the same positions in all three profiles.
     * R6 S0 is an ordinary key with nine distinct usages. */
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l){
            for(unsigned int r=0;r<6;++r){
                km_action a=actions[r];
                q[1]=RAW_API_KEY_SET;q[2]=(uint8_t)(p+1);q[3]=(uint8_t)l;
                q[4]=(uint8_t)r;q[5]=0;q[6]=(uint8_t)(a>>8);q[7]=(uint8_t)a;
                CHECK(raw_api_dispatch(&k,"0.2.5.11.4",q,8,reply)==0);
                q[1]=RAW_API_KEY_GET;
                CHECK(raw_api_dispatch(&k,"0.2.5.11.4",q,6,reply)==1&&!memcmp(reply,q+2,6));
                CHECK(!km_rotary_valid(a,l));
            }
            CHECK(!km_set(&k,p,l,0,6,(km_action)(4+3*p+l)));
        }
    CHECK(km_set(&k,0,0,0,0,0x3004)<0);
    /* Direct selectors from every starting profile. Held selector never repeats. */
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int target=0;target<KM_PROFILES;++target){
            k.profile=(uint8_t)p;
            f.s[0]=UINT32_C(1)<<(target+1);
            CHECK(!km_update(&k,&f,&o,0)&&k.profile==target&&!o.media);
            CHECK(!km_update(&k,&f,&o,0)&&k.profile==target);
            f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.profile==target);
        }
    k.profile=0;
    for(unsigned int i=0;i<6;++i){
        f.s[0]=1;CHECK(!km_update(&k,&f,&o,0)&&k.profile==(i+1)%3);
        CHECK(!km_update(&k,&f,&o,0)&&k.profile==(i+1)%3);
        f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.profile==(i+1)%3);
    }
    /* Fn / Fn_1 individually, no dependency on the other Fn. */
    for(unsigned int p=0;p<KM_PROFILES;++p){
        k.profile=(uint8_t)p;
        for(unsigned int l=1;l<KM_LAYERS;++l){
            uint32_t fn=UINT32_C(1)<<(l+3);
            f.s[0]=fn;CHECK(!km_update(&k,&f,&o,0)&&k.layers==(1u|(1u<<l)));
            f.s[0]=fn|(1u<<6);CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4+3*p+l));
            f.s[0]=1u<<6;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1&&nrf54lm20a_key_pressed(&o.keys,4+3*p+l));
            f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,4+3*p+l));
            f.s[0]=1u<<6;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4+3*p));
            f.s[0]=0;CHECK(!km_update(&k,&f,&o,0));
        }
    }
    k.profile=0;
    f.s[0]=48;CHECK(!km_update(&k,&f,&o,0)&&k.layers==7);
    f.s[0]=16;CHECK(!km_update(&k,&f,&o,0)&&k.layers==3);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1);
    f.s[0]=48;CHECK(!km_update(&k,&f,&o,0)&&k.layers==7);
    f.s[0]=32;CHECK(!km_update(&k,&f,&o,0)&&k.layers==5);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1);
    /* Profile switch while ordinary key and Fn_1 are held: release uses latch. */
    f.s[0]=96;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,6));
    f.s[0]=104;CHECK(!km_update(&k,&f,&o,0)&&k.profile==2&&k.layers==5&&nrf54lm20a_key_pressed(&o.keys,6)&&!nrf54lm20a_key_pressed(&o.keys,12));
    f.s[0]=32;CHECK(!km_update(&k,&f,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,6));
    f.s[0]=96;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,12));
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1);
    /* Forced layer is an existing independent lab override; Auto restores Fn. */
    CHECK(!km_set_active_layer(&k,0));
    f.s[0]=32;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1);
    CHECK(!km_set_active_layer(&k,KM_LAYER_AUTO)&&k.layers==5);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1);
    CHECK(KM_STORE_V1_SIZE==2468u&&KM_STORE_SIZE==3548u);
    CHECK(!km_store_encode(&k,record,sizeof(record)));
    CHECK(!km_init(&restored,defaults));
    CHECK(!km_store_decode(&restored,record,sizeof(record)));
    CHECK(!memcmp(k.map,restored.map,sizeof(k.map))&&restored.profile==2&&restored.layers==1&&restored.forced_layer==KM_LAYER_AUTO);
    /* Physical selector uses the target profile's saved override. */
    CHECK(!km_select_profile(&k,0)&&!km_set_active_layer(&k,1));
    CHECK(!km_select_profile(&k,1)&&!km_set_active_layer(&k,2));
    CHECK(!km_select_profile(&k,0));
    f.s[0]=4;CHECK(!km_update(&k,&f,&o,0)&&k.profile==1&&k.layers==7);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0));
    f.s[0]=2;CHECK(!km_update(&k,&f,&o,0)&&k.profile==0&&k.layers==3);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0));
    puts("[PROFILE_CONTROLS_SELFTEST] PASS: 54 API mappings, all direct selections, cycle, Fn/Fn_1, held actions, Auto, storage");
    return 0;
}

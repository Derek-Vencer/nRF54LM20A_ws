#include "macro_engine.h"
#include "keymap_store.h"
#include "raw_api.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[MACRO_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
static struct km_macro m;
static struct km_state k,restored;
static struct km_macro_slot decoded;
static uint8_t record[KM_MACRO_COUNT][KM_MACRO_RECORD_MAX],map_record[KM_STORE_SIZE];
static int lens[KM_MACRO_COUNT],fail;
static int save(void *ctx,unsigned int i,const struct km_macro_slot *s)
{
    if(fail)return -EIO;
    lens[i]=km_macro_encode(s,i,*(uint32_t *)ctx,record[i],sizeof(record[i]));return lens[i]<0?lens[i]:0;
}
static uint32_t gen=7;
static uint8_t out[32];
static int api(const uint8_t *q,size_t n,bool idle,int64_t now,unsigned int at,unsigned int status)
{
    return km_macro_api(&m,q,n,out,idle,now,save,&gen)==1&&out[0]==0xfa&&out[1]==q[1]&&out[2]==q[2]&&out[at]==status;
}
#define API(at,status,...) api((const uint8_t[]){0xfa,__VA_ARGS__},sizeof((const uint8_t[]){0xfa,__VA_ARGS__}),true,0,at,status)
int main(void)
{
    static const km_layers defaults={0};
    CHECK(!km_init(&k,defaults));km_macro_init(&m);
    for(unsigned int i=0;i<KM_MACRO_COUNT;++i){
        CHECK(API(4,0,0xa4,i,0));CHECK(API(5,0,0xa2,i,0,4,180));
        for(unsigned int n=0;n<180;n+=4){
            uint8_t q[30]={0xfa,0xa4,(uint8_t)i,3,(uint8_t)n,4};
            for(unsigned int j=0;j<4;++j){uint8_t *s=q+6+6*j;s[1]=10;s[3]=(j%2)?2:1;s[4]=(uint8_t)(4+i);}
            CHECK(api(q,sizeof(q),true,0,4,0));
        }
        CHECK(API(4,0,0xa0,i)&&out[3]==0);CHECK(API(4,0,0xa4,i,1));
        CHECK(API(4,0,0xa0,i)&&out[3]==180);
        for(unsigned int n=0;n<180;n+=4){CHECK(API(29,0,0xa1,i,n,4)&&out[4]==4&&!memcmp(out+5,m.slots[i].steps[n],24));}
        uint32_t epoch=0;
        CHECK(lens[i]==KM_MACRO_RECORD_MAX&&!km_macro_decode(&decoded,i,&epoch,record[i],(size_t)lens[i])&&epoch==gen);
        CHECK(!memcmp(&decoded,&m.slots[i],sizeof(decoded)));
        record[i][12]^=1;CHECK(km_macro_decode(&decoded,i,&epoch,record[i],(size_t)lens[i])<0);record[i][12]^=1;
    }
    CHECK(API(5,2,0xa2,0,0,0,7,0));
    CHECK(API(4,0,0xa4,0,0)&&API(5,0,0xa2,0,0,4,2));
    CHECK(API(5,0,0xa2,0,0,0,0x01,0x50));CHECK(API(4,1,0xa4,0,1));
    CHECK(API(4,0,0xa4,0,2)&&m.slots[0].count==180);
    CHECK(API(4,0,0xa4,0,0)&&API(5,0,0xa2,0,0,4,2));fail=1;
    CHECK(API(4,4,0xa4,0,1)&&m.slots[0].count==180);fail=0;
    CHECK(API(4,0,0xa4,0,1)&&m.slots[0].count==2);
    CHECK(km_macro_start(&m,0,100,123)&&!km_macro_start(&m,1,100,1));
    CHECK(!km_macro_tick(&m,109)&&km_macro_tick(&m,110)&&nrf54lm20a_key_pressed(&m.keys,4));
    CHECK(!km_macro_tick(&m,119)&&km_macro_tick(&m,120)&&!nrf54lm20a_key_pressed(&m.keys,4));
    CHECK(km_macro_tick(&m,121)&&m.active==255&&m.completed==1);
    CHECK(API(4,0,0xa4,0,0)&&API(5,0,0xa2,0,0,4,1));
    CHECK(API(5,0,0xa2,0,0,0,0xe9,0x10)&&API(5,0,0xa2,0,0,1,1));
    CHECK(API(5,0,0xa2,0,0,2,100,0)&&API(5,0,0xa2,0,0,3,1));
    CHECK(API(4,0,0xa4,0,1)&&km_macro_start(&m,0,200,12345));
    CHECK(m.due_ms>=200&&m.due_ms<=300&&km_macro_tick(&m,300)&&m.media==(1u<<4));
    struct km_output o={0};o.keys.bits[0]=1u<<4;km_macro_merge(&m,&o);
    CHECK(o.media==(1u<<4)&&nrf54lm20a_key_pressed(&o.keys,4));
    CHECK(API(6,0,0xa5,1)&&m.active==255&&!m.media&&m.cancelled==1);
    CHECK(API(4,0,0xa4,0,0));km_macro_reset(&m);CHECK(m.editing==255&&m.slots[0].count==1);
    CHECK(API(4,0,0xa4,0,0));CHECK(!km_macro_tick(&m,30000)&&m.editing==255);
    CHECK(API(4,0,0xa3,0)&&m.slots[0].count==0);
    for(unsigned int i=0;i<10;++i){
        uint8_t q[8]={0xfa,RAW_API_KEY_SET,1,0,(uint8_t)i,0,0x50,(uint8_t)(i+1)};
        CHECK(raw_api_dispatch(&k,"0.2.5.13",q,8,out)==0);
        q[1]=RAW_API_KEY_GET;CHECK(raw_api_dispatch(&k,"0.2.5.13",q,6,out)==1&&out[4]==0x50&&out[5]==i+1);
    }
    CHECK(!km_store_encode(&k,map_record,KM_STORE_V1_SIZE));CHECK(!km_store_decode(&restored,map_record,KM_STORE_V1_SIZE)&&!restored.macro_epoch);
    CHECK(!km_store_encode(&k,map_record,KM_STORE_SIZE));CHECK(!km_store_decode(&restored,map_record,KM_STORE_SIZE)&&!restored.macro_epoch);
    k.macro_epoch=gen;k.profile=2;CHECK(!km_store_encode(&k,map_record,KM_STORE_SIZE)&&!memcmp(map_record,"KMP3\3",5));
    CHECK(!km_store_decode(&restored,map_record,KM_STORE_SIZE)&&restored.macro_epoch==gen&&restored.profile==2&&!memcmp(k.map,restored.map,sizeof(k.map)));
    CHECK(km_store_encode(&k,map_record,KM_STORE_V1_SIZE)<0);
    CHECK(!km_init(&restored,defaults));restored.macro_epoch=gen+1;
    CHECK(!km_store_encode(&restored,map_record,KM_STORE_SIZE)&&!km_store_decode(&k,map_record,KM_STORE_SIZE)&&k.macro_epoch==gen+1);
    uint32_t old=0;CHECK(!km_macro_decode(&decoded,1,&old,record[1],(size_t)lens[1])&&old!=k.macro_epoch);
    puts("[MACRO_SELFTEST] PASS: 1800 steps, API transactions, playback, cancellation, MAC1 and KMP1/2/3");return 0;
}

#include "mod_tap.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#define CHECK(x) do{if(!(x)){printf("[TOGGLE_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
static struct km_state k;
static struct km_modtap m;
static struct km_output o;
static struct km_tg_table decoded;
static uint8_t record[KM_TG_RECORD_SIZE],out[32];
static unsigned int writes;
static bool fail_save;
static int save(void *ctx,const struct km_tg_table *table)
{
    if(fail_save)return -EIO;
    ++writes;return km_tg_encode(table,*(uint32_t *)ctx,record,sizeof(record));
}
static uint32_t epoch=7;
static int api(const uint8_t *q,size_t n,bool idle,bool ready,unsigned int status)
{
    return km_tg_api(&m,&k,q,n,out,idle,ready,save,&epoch)==1&&
        !memcmp(out,"TG\1",3)&&out[3]==q[1]&&out[5]==status;
}
#define API(status,...) api((const uint8_t[]){0xfa,__VA_ARGS__},sizeof((const uint8_t[]){0xfa,__VA_ARGS__}),true,true,status)
static int step(uint32_t mask,uint32_t now)
{
    struct nrf54lm20a_matrix_frame f={0};f.s[0]=mask;
    int rc=km_update_modtap(&k,&f,&o,0,&m,now);
    km_tg_merge(&m.toggle,&o);return rc;
}
static bool key(uint8_t a){return nrf54lm20a_key_pressed(&o.keys,a);}
int main(void)
{
    static const km_layers defaults={
        {{4,4,KM_LAYER(1),KM_PROFILE_NEXT,6,7}},
        {{KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT}}
    };
    CHECK(!km_selftest()&&!km_init(&k,defaults));km_mt_init(&m);
    CHECK(KM_TG_RECORD_SIZE==780u);
    CHECK(API(0,KM_TG_INFO,255)&&out[6]==128&&!out[7]&&!out[9]);
    uint8_t q[9]={0xfa,KM_TG_SET,0,1,0,0,0,0,4};
    CHECK(api(q,sizeof(q),true,true,0)&&writes==1&&!memcmp(out+6,q+3,6)&&!out[12]);
    CHECK(api(q,sizeof(q),true,true,0)&&writes==1);
    q[2]=1;CHECK(api(q,sizeof(q),true,true,2));q[2]=0;
    q[5]=16;CHECK(api(q,sizeof(q),true,true,1));q[5]=0;
    q[7]=0x10;CHECK(api(q,sizeof(q),true,true,1));q[7]=0;
    CHECK(api(q,sizeof(q)-1,true,true,1)&&api(q,sizeof(q),false,true,3)&&api(q,sizeof(q),true,false,4));
    CHECK(!step(1,10)&&key(4)&&m.toggle.on_count==1);
    CHECK(!step(1,500)&&key(4)&&m.toggle.on_count==1);
    CHECK(!step(0,510)&&key(4)&&km_tg_active(&m.toggle)==1);
    CHECK(API(0,KM_TG_GET,0)&&out[12]==1);
    /* Normal ownership of the same HID usage survives turning Toggle off. */
    CHECK(!step(2,520)&&key(4)&&!step(3,530)&&key(4)&&!km_tg_active(&m.toggle));
    CHECK(!step(2,540)&&key(4)&&!step(0,550)&&!key(4));
    CHECK(!step(1,560)&&!step(0,570)&&key(4));
    /* Layer and profile changes do not flip a physically held toggle twice. */
    CHECK(!step(4,580)&&k.layers==3&&key(4));
    CHECK(!step(5,590)&&key(4)&&m.toggle.on_count==2);
    CHECK(!step(0,600)&&k.layers==1&&key(4));
    CHECK(!step(8,610)&&k.profile==1&&key(4));
    CHECK(!step(0,620)&&!step(1,630)&&key(4)&&km_tg_active(&m.toggle)==1);
    CHECK(!step(0,640));k.profile=0;
    CHECK(!step(1,650)&&!key(4)&&!step(0,660)&&!key(4));
    /* Two toggles of the same usage remain independently owned. */
    q[2]=1;q[5]=4;CHECK(api(q,sizeof(q),true,true,0));
    CHECK(!step(1,670)&&!step(0,680)&&!step(16,690)&&!step(0,700)&&km_tg_active(&m.toggle)==2&&key(4));
    CHECK(!step(1,710)&&!step(0,720)&&km_tg_active(&m.toggle)==1&&key(4));
    CHECK(API(0,KM_TG_RELEASE,255)&&!step(0,730)&&!key(4)&&!km_tg_active(&m.toggle));
    CHECK(API(0,KM_TG_GET,1)&&out[6]==1&&!out[12]);
    CHECK(!step(16,740)&&!step(0,750)&&key(4));
    fail_save=true;q[8]=5;CHECK(api(q,sizeof(q),true,true,4));
    CHECK(!step(0,760)&&key(4)&&!key(5));fail_save=false;
    CHECK(api(q,sizeof(q),true,true,0)&&!step(0,770)&&!key(4));
    CHECK(!step(16,780)&&!step(0,790)&&key(5));
    CHECK(API(0,KM_TG_CLEAR,1)&&!step(0,800)&&!key(5));
    CHECK(!step(16,810)&&key(6)&&!step(0,820)&&!key(6));
    /* New conflicting MT/SOCD assignments rejected; old firmware conflicts fall back. */
    const uint8_t mtq[14]={0xfa,KM_MT_SET,0,1,0,0,0,0,0xe1,0,4,200,0,1};
    CHECK(km_mt_api(&m,&k,mtq,sizeof(mtq),out,true,true,0,0)==1&&out[5]==4);
    memcpy(m.config.slots[0],mtq+3,11);q[2]=0;q[5]=0;q[8]=4;
    CHECK(api(q,sizeof(q),true,true,2));
    CHECK(!step(1,830)&&m.pending==1&&!key(4)&&!step(0,840)&&m.tap_count==1);
    memset(&m.config,0,sizeof(m.config));
    const uint8_t g[9]={1,0,0,0,1,0,1,0,KM_SOCD_LAST};
    CHECK(!km_socd_set(&k,0,g)&&km_tg_conflict(&m.toggle.config,g));
    CHECK(api(q,sizeof(q),true,true,2));
    CHECK(!step(1,850)&&key(4)&&!km_tg_active(&m.toggle));
    CHECK(!step(0,860)&&!km_socd_clear(&k,KM_SOCD_ALL));
    uint32_t e=0;CHECK(!km_tg_decode(&decoded,&e,record,sizeof(record))&&e==epoch&&!memcmp(&decoded,&m.toggle.config,sizeof(decoded)));
    record[9]^=1;CHECK(km_tg_decode(&decoded,&e,record,sizeof(record))<0&&!memcmp(&decoded,&m.toggle.config,sizeof(decoded)));record[9]^=1;
    CHECK(!step(1,870)&&!step(0,880)&&key(4));km_mt_reset(&m);km_reset(&k);
    CHECK(!step(0,890)&&!key(4)&&!km_tg_active(&m.toggle));
    CHECK(API(0,KM_TG_CLEAR,255)&&API(0,KM_TG_INFO,255)&&!out[7]);
    for(unsigned int i=0;i<KM_TG_COUNT;++i){
        q[2]=(uint8_t)i;q[3]=(uint8_t)(1+i/48);q[4]=0;
        q[5]=(uint8_t)(i%16);q[6]=(uint8_t)((i%48)/16);
        CHECK(api(q,sizeof(q),true,true,0));
    }
    CHECK(API(0,KM_TG_INFO,255)&&out[7]==128);
    CHECK(!km_tg_decode(&decoded,&e,record,sizeof(record))&&!memcmp(&decoded,&m.toggle.config,sizeof(decoded)));
    km_mt_init(&m);CHECK(API(0,KM_TG_INFO,255)&&!out[7]&&!out[9]);
    puts("[TOGGLE_SELFTEST] PASS: press/latch/release, duplicate ownership, context, conflicts, save/CRC, 128 bindings");
    return 0;
}

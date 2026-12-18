#include "mod_tap.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[MODTAP_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
static struct km_state k;
static struct km_modtap mt;
static struct km_output o;
static struct km_mt_table decoded;
static uint8_t record[KM_MT_RECORD_SIZE],out[32];
static unsigned int writes;
static bool fail_save;
static int save(void *ctx,const struct km_mt_table *table)
{
    if(fail_save)return -EIO;
    ++writes;return km_mt_encode(table,*(uint32_t *)ctx,record,sizeof(record));
}
static uint32_t epoch=7;
static int api(const uint8_t *q,size_t n,bool idle,bool ready,unsigned int status)
{
    return km_mt_api(&mt,&k,q,n,out,idle,ready,save,&epoch)==1&&
        !memcmp(out,"MT\1",3)&&out[3]==q[1]&&out[5]==status;
}
#define API(status,...) api((const uint8_t[]){0xfa,__VA_ARGS__},sizeof((const uint8_t[]){0xfa,__VA_ARGS__}),true,true,status)
static int step(uint32_t mask,uint32_t now)
{
    struct nrf54lm20a_matrix_frame f={0};f.s[0]=mask;
    return km_update_modtap(&k,&f,&o,0,&mt,now);
}
static bool key(uint8_t a){return nrf54lm20a_key_pressed(&o.keys,a);}
int main(void)
{
    static const km_layers defaults={
        {{0x2c,6,KM_LAYER(1),KM_PROFILE_NEXT,0xe1}},
        {{KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT}}
    };
    CHECK(!km_selftest()&&!km_init(&k,defaults));km_mt_init(&mt);
    CHECK(KM_MT_RECORD_SIZE==1420u&&km_mt_table_valid(&mt.config));
    CHECK(API(0,KM_MT_INFO,255)&&out[6]==128&&out[7]==0&&out[8]==1);
    uint8_t q[14]={0xfa,KM_MT_SET,0,1,0,0,0,0,0xe1,0,0x2c,200,0,1};
    CHECK(api(q,sizeof(q),true,true,0)&&writes==1&&!memcmp(out+6,q+3,11));
    CHECK(api(q,sizeof(q),true,true,0)&&writes==1);
    CHECK(API(0,KM_MT_GET,0)&&!memcmp(out+6,q+3,11));
    q[2]=1;CHECK(api(q,sizeof(q),true,true,2));q[2]=0;
    q[5]=16;CHECK(api(q,sizeof(q),true,true,1));q[5]=0;
    q[7]=0x10;CHECK(api(q,sizeof(q),true,true,1));q[7]=0;
    q[11]=0;CHECK(api(q,sizeof(q),true,true,1));q[11]=200;
    CHECK(api(q,sizeof(q)-1,true,true,1)&&api(q,sizeof(q),false,true,3)&&api(q,sizeof(q),true,false,4));
    fail_save=true;q[10]=4;CHECK(api(q,sizeof(q),true,true,4)&&mt.config.slots[0][7]==0x2c);fail_save=false;q[10]=0x2c;
    CHECK(!step(1,100)&&!key(0x2c)&&!key(0xe1)&&mt.pending==1);
    CHECK(!step(0,299)&&mt.tap_count==1&&mt.taps[0]==0x2c&&!key(0x2c)&&mt.pending==0);
    CHECK(!step(1,400)&&!step(1,599)&&!key(0xe1));
    CHECK(!step(1,600)&&key(0xe1)&&!key(0x2c)&&!mt.pending);
    CHECK(!step(0,650)&&!key(0xe1)&&!mt.tap_count);
    CHECK(!step(1,700)&&!step(3,710)&&key(0xe1)&&key(6));
    CHECK(!step(2,720)&&!key(0xe1)&&key(6)&&!mt.tap_count);
    CHECK(!step(0,730)&&!key(6));
    CHECK(!step(3,800)&&key(0xe1)&&key(6)&&!mt.pending);
    CHECK(!step(0,810)&&!key(0xe1));
    /* Same usage from another physical key survives releasing the hold. */
    CHECK(!step(1,900)&&!step(17,920)&&key(0xe1));
    CHECK(!step(16,930)&&key(0xe1)&&!mt.tap_count);
    CHECK(!step(0,940)&&!key(0xe1));
    /* Timed release boundary without a tick and unsigned timestamp wrap. */
    CHECK(!step(1,1000)&&!step(0,1200)&&mt.tap_count==1&&mt.taps[0]==0xe1&&mt.late==1);
    CHECK(!step(1,UINT32_MAX-99u)&&!step(1,99u)&&!key(0xe1));
    CHECK(!step(1,100u)&&key(0xe1)&&!step(0,101u)&&!key(0xe1));
    /* Layer binding not inherited through transparent fallback. */
    CHECK(!step(4,2000)&&k.layers==3&&!step(5,2010)&&key(0x2c)&&!mt.pending);
    CHECK(!step(0,2020)&&k.layers==1&&!mt.tap_count);
    q[2]=1;q[4]=1;q[8]=0xe0;q[10]=0x28;q[13]=0;
    CHECK(api(q,sizeof(q),true,true,0));
    CHECK(!step(5,2100)&&k.layers==3&&mt.pending==1&&!key(0xe0));
    CHECK(!step(1,2110)&&k.layers==1&&!step(0,2120)&&mt.tap_count==1&&mt.taps[0]==0x28);
    /* Profile selection during held Mod Tap preserves press-time choice. */
    CHECK(!step(1,2200)&&!step(9,2210)&&k.profile==1&&key(0xe1));
    CHECK(!step(8,2220)&&!key(0xe1)&&!mt.tap_count);
    CHECK(!step(0,2230)&&!step(1,2240)&&key(0x2c));
    CHECK(!step(0,2250));k.profile=0;
    /* Strict timeout mode: other press does not force hold. */
    q[2]=0;q[4]=0;q[8]=0xe1;q[10]=0x2c;q[13]=0;
    CHECK(api(q,sizeof(q),true,true,0));
    CHECK(!step(1,2300)&&!step(3,2310)&&key(6)&&!key(0xe1)&&mt.pending==1);
    CHECK(!step(2,2320)&&mt.tap_count==1&&mt.taps[0]==0x2c&&key(6));
    CHECK(!step(0,2330));
    /* Old firmware can create SOCD conflict; runtime chooses SOCD. */
    const uint8_t g[9]={1,0,0,0,1,0,1,0,KM_SOCD_LAST};
    CHECK(!km_socd_set(&k,0,g)&&km_mt_conflict(&mt.config,g));
    CHECK(api(q,sizeof(q),true,true,2));
    CHECK(!step(1,2400)&&key(0x2c)&&!mt.pending);
    CHECK(!step(3,2410)&&!key(0x2c)&&key(6));
    CHECK(!step(0,2420)&&!km_socd_clear(&k,KM_SOCD_ALL));
    uint32_t e=0;CHECK(!km_mt_decode(&decoded,&e,record,sizeof(record))&&e==epoch&&!memcmp(&decoded,&mt.config,sizeof(decoded)));
    record[9]^=1;CHECK(km_mt_decode(&decoded,&e,record,sizeof(record))<0&&!memcmp(&decoded,&mt.config,sizeof(decoded)));record[9]^=1;
    CHECK(!step(1,2500)&&mt.pending);km_mt_reset(&mt);km_reset(&k);
    CHECK(!step(0,2600)&&!mt.tap_count&&!mt.pending&&!key(0xe1));
    CHECK(API(0,KM_MT_CLEAR,0)&&!memcmp(out+6,(uint8_t[11]){0},11));
    CHECK(API(0,KM_MT_CLEAR,255)&&API(0,KM_MT_INFO,255)&&!out[7]);
    for(unsigned int i=0;i<KM_MT_COUNT;++i){
        q[2]=(uint8_t)i;q[3]=(uint8_t)(1+i/64);q[4]=0;
        q[5]=(uint8_t)(i%16);q[6]=(uint8_t)((i%64)/16);
        CHECK(api(q,sizeof(q),true,true,0));
    }
    CHECK(API(0,KM_MT_INFO,255)&&out[7]==128);
    CHECK(!km_mt_decode(&decoded,&e,record,sizeof(record))&&e==epoch&&!memcmp(&decoded,&mt.config,sizeof(decoded)));
    km_mt_init(&mt);CHECK(API(0,KM_MT_INFO,255)&&out[7]==0);
    puts("[MODTAP_SELFTEST] PASS: Click/Hold, timing/wrap, interruption, layer/profile latch, SOCD, 128 bindings, API/CRC");
    return 0;
}

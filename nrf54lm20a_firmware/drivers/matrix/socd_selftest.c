#include "raw_api.h"
#include "keymap_store.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[SOCD_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
static struct km_state k,restored;
static struct km_store store,reboot;
static uint8_t media[KM_STORE_SIZE];
static int media_len=-ENOENT,fail_write;
static int rd(uint8_t *out,size_t len)
{
    if(media_len<0)return media_len;
    if((size_t)media_len>len)return -EINVAL;
    memcpy(out,media,(size_t)media_len);return media_len;
}
static int wr(const uint8_t *data,size_t len)
{
    if(fail_write)return -EIO;
    if(media_len==(int)len&&!memcmp(data,media,len))return 0;
    memcpy(media,data,len);media_len=(int)len;return media_len;
}
static void fix_crc(uint8_t *data,size_t len)
{
    uint32_t v=UINT32_C(0xffffffff);
    for(size_t i=0;i<len-4u;++i){
        v^=data[i];
        for(unsigned int bit=0;bit<8;++bit)v=(v>>1)^((v&1u)?UINT32_C(0xedb88320):0u);
    }
    v=~v;for(unsigned int i=0;i<4;++i)data[len-4u+i]=(uint8_t)(v>>(8u*i));
}
static int step(uint32_t mask,unsigned int expected)
{
    struct nrf54lm20a_matrix_frame f={0};struct km_output o;
    f.s[0]=mask;
    if(km_update(&k,&f,&o,0))return -1;
    unsigned int actual=(nrf54lm20a_key_pressed(&o.keys,4)?1u:0u)|
                        (nrf54lm20a_key_pressed(&o.keys,7)?2u:0u);
    return actual==expected?0:-1;
}
int main(void)
{
    static const km_layers defaults={{{4,7,KM_LAYER(1),KM_PROFILE_NEXT,4}},
                                     {{KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT}}};
    uint8_t g[9]={1,0,0,0,1,0,1,0,0};
    uint8_t q[32]={0xfa,RAW_API_PROFILE_GET},out[32];
    CHECK(!km_init(&k,defaults)&&!km_socd_present(&k.socd));
    CHECK(KM_STORE_V1_SIZE==2468u&&KM_STORE_SIZE==3548u);
    CHECK(raw_api_dispatch(&k,"0.2.5.12",q,2,out)==1&&!memcmp(out+28,"SC\1",3));
    q[1]=RAW_API_SOCD_GET;q[2]=119;
    CHECK(raw_api_dispatch(&k,"x",q,3,out)==1&&out[0]==0&&out[1]==RAW_API_SOCD_GET&&out[2]==119&&out[11]==4);
    for(unsigned int mode=0;mode<=4;++mode){
        g[8]=(uint8_t)mode;q[1]=RAW_API_SOCD_SET;memcpy(q+3,g,9);
        CHECK(raw_api_dispatch(&k,"x",q,12,out)==1&&!out[0]);
        q[1]=RAW_API_SOCD_GET;CHECK(raw_api_dispatch(&k,"x",q,3,out)==1&&!memcmp(out+3,g,9)&&out[12]==0);
        static const unsigned int ab[]={2,1,2,0,3},ba[]={1,1,2,0,3};
        CHECK(!step(1,1)&&km_socd_state(&k,119)==5);
        CHECK(!step(3,ab[mode])&&km_socd_state(&k,119)==(3u|(ab[mode]<<2)));
        CHECK(!step(1,1)&&!step(0,0));
        CHECK(!step(2,2)&&!step(3,ba[mode])&&!step(2,2)&&!step(0,0));
        CHECK(!step(3,ab[mode])&&!step(3,ab[mode])&&!step(0,0));
    }
    /* Conflict checks and invalid virtual/self endpoints, including raw API. */
    g[8]=0;CHECK(!km_socd_set(&k,119,g));
    uint32_t rev=k.socd.revision;
    CHECK(!km_socd_set(&k,119,g)&&k.socd.revision==rev);
    q[1]=RAW_API_SOCD_SET;q[2]=0;memcpy(q+3,g,9);
    CHECK(raw_api_dispatch(&k,"x",q,12,out)==1&&out[0]==2);
    q[2]=120;CHECK(raw_api_dispatch(&k,"x",q,12,out)==1&&out[0]==1);
    q[2]=119;q[5]=16;CHECK(raw_api_dispatch(&k,"x",q,12,out)==1&&out[0]==1);
    memcpy(q+3,g,9);q[9]=0;CHECK(raw_api_dispatch(&k,"x",q,12,out)==1&&out[0]==1);
    CHECK(!step(1,1));q[1]=RAW_API_SOCD_CLEAR;CHECK(raw_api_dispatch(&k,"x",q,3,out)==1&&out[0]==3);
    CHECK(!step(0,0));
    /* Duplicate usage on an unrelated physical key remains in NKRO. */
    CHECK(!step(1,1)&&!step(19,3)&&!step(0,0));
    /* Profile/layer context: transparent upper layer is still a distinct
     * context, and controls never enter the SOCD filter. */
    CHECK(!step(4,0)&&k.layers==3&&!step(7,3)&&!step(0,0));
    g[1]=g[5]=1;CHECK(!km_socd_set(&k,119,g));
    CHECK(!step(4,0)&&!step(5,1)&&!step(7,2)&&!step(5,1)&&!step(0,0));
    CHECK(!step(3,3)&&!step(0,0));
    k.profile=1;CHECK(!step(4,0)&&!step(7,3)&&!step(0,0));k.profile=0;
    CHECK(!km_socd_clear(&k,KM_SOCD_ALL)&&!km_socd_present(&k.socd));
    /* Start with a legacy KMP1 record. Keep maps/profile on migration. */
    CHECK(!km_set(&k,2,2,0,5,KM_CONSUMER(0xe9)));k.profile=2;
    CHECK(!km_store_encode(&k,media,KM_STORE_V1_SIZE));media_len=KM_STORE_V1_SIZE;
    CHECK(!memcmp(media,"KMP1\1",5));
    CHECK(!km_init(&restored,defaults));
    CHECK(!km_store_init(&store,&restored,0,rd,wr)&&store.load==1&&!store.dirty&&restored.profile==2);
    CHECK(!memcmp(k.map,restored.map,sizeof(k.map))&&!km_socd_present(&restored.socd));
    /* Full 120 independent groups using distinct endpoint tuples. */
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i){
        unsigned int n=i*2,p=1+n/120,l=(n%120)/40,r=(n%40)/2,s=(r/16)*2;
        r%=16;
        uint8_t pair[9]={(uint8_t)p,(uint8_t)l,(uint8_t)r,(uint8_t)s,(uint8_t)p,(uint8_t)l,(uint8_t)r,(uint8_t)(s+1),(uint8_t)(i%5)};
        CHECK(!km_socd_set(&restored,i,pair));
    }
    CHECK(km_socd_table_valid((const uint8_t *)restored.socd.groups));
    km_store_changed(&store,0);CHECK(km_store_service(&store,&restored,1999,true)==0);
    CHECK(km_store_service(&store,&restored,2000,false)==0);
    CHECK(km_store_service(&store,&restored,2000,true)==1&&media_len==KM_STORE_SIZE&&!memcmp(media,"KMP2\2",5));
    CHECK(!km_store_init(&reboot,&k,0,rd,wr)&&reboot.load==1&&!memcmp(k.map,restored.map,sizeof(k.map))&&k.profile==2);
    CHECK(!memcmp(k.socd.groups,restored.socd.groups,KM_SOCD_TABLE_SIZE));
    /* Reject a CRC-valid invalid table before applying any keymap data. */
    media[16]=5;media[16+KM_STORE_DATA_SIZE+8]=9;fix_crc(media,sizeof(media));
    CHECK(km_store_decode(&k,media,sizeof(media))<0&&k.map[0][0][0][0]==4&&k.socd.groups[0][8]==0);
    /* Logical factory reset replaces both maps and groups; failed write
     * leaves previous saved state, success produces downgrade-safe KMP1. */
    CHECK(!km_init(&restored,defaults));fail_write=1;
    CHECK(km_store_factory(&reboot,&restored)<0);fail_write=0;
    CHECK(!km_store_factory(&reboot,&restored)&&media_len==KM_STORE_V1_SIZE);
    CHECK(!km_store_init(&store,&k,0,rd,wr)&&k.profile==0&&!km_socd_present(&k.socd));
    CHECK(!memcmp(k.map,restored.map,sizeof(k.map)));
    puts("[SOCD_SELFTEST] PASS: five modes, ties, restoration, context, API, 120 groups, KMP1/KMP2, reset");
    return 0;
}

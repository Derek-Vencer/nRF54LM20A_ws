#include "keymap_store.h"
#include <errno.h>
#include <string.h>
#define CHECK(x) do { if(!(x))return __LINE__; }while(0)
static uint8_t media[KM_STORE_SIZE];
static int media_len,fail_write;
static int rd(uint8_t *b,size_t n)
{
    if(media_len<0)return media_len;
    if((size_t)media_len>n)return -EINVAL;
    memcpy(b,media,(size_t)media_len);return media_len;
}
static int wr(const uint8_t *b,size_t n)
{
    if(fail_write)return -EIO;
    if(media_len==(int)n&&!memcmp(media,b,n))return 0;
    memcpy(media,b,n);media_len=(int)n;return media_len;
}
int km_store_selftest(void)
{
    static struct km_state a,b;
    static struct km_store s,t;
    static const km_layers defaults={{{4,KM_LAYER(1)}},{{5,KM_TRANSPARENT}},{{6,KM_TRANSPARENT}}};
    CHECK(!km_init(&a,defaults));CHECK(!km_init(&b,defaults));
    media_len=-ENOENT;fail_write=0;
    CHECK(!km_store_init(&s,&a,0,rd,wr)&&s.ready&&!s.dirty&&!s.stored_profile);
    CHECK(KM_STORE_V1_SIZE==2468u&&KM_STORE_SIZE==3548u);
    for(unsigned int p=0;p<3;++p)
        for(unsigned int l=0;l<3;++l)
            CHECK(!km_set(&a,p,l,0,0,(km_action)(4+3*p+l)));
    /* Exercise native multi-byte Consumer actions and virtual rotary slots
     * in the unchanged version-1 snapshot, across all nine maps. */
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l){
            CHECK(!km_set(&a,p,l,1,1,KM_CONSUMER(0x192)));
            CHECK(!km_set(&a,p,l,0,16,KM_CONSUMER(0x22a)));
            CHECK(!km_set(&a,p,l,2,16,KM_CONSUMER(0x196)));
        }
    a.profile=2;CHECK(!km_set_active_layer(&a,2));
    km_store_changed(&s,100);km_store_changed(&s,500);
    CHECK(km_store_service(&s,&a,2499,true)==0&&media_len==-ENOENT);
    CHECK(km_store_service(&s,&a,2500,false)==0&&s.dirty);
    CHECK(km_store_service(&s,&a,2500,true)==1&&s.writes==1&&!s.dirty&&s.stored_profile==3);
    CHECK(!km_store_init(&t,&b,0,rd,wr)&&t.load==1&&b.profile==2);
    CHECK(!memcmp(a.map,b.map,sizeof(a.map))&&b.layers==1&&b.forced_layer==KM_LAYER_AUTO);
    km_store_changed(&s,3000);CHECK(km_store_service(&s,&a,5000,true)==1&&s.writes==1);
    /* CRC failure or incompatible record must not partially replace defaults. */
    media[16]^=1;CHECK(!km_init(&b,defaults));
    CHECK(km_store_init(&t,&b,0,rd,wr)<0&&t.blocked&&t.load==2&&b.profile==0&&b.map[2][2][0][0]==6);
    km_store_changed(&t,0);CHECK(km_store_service(&t,&b,10000,true)==0);
    CHECK(!km_store_factory(&t,&b)&&!t.blocked&&t.stored_profile==1);
    CHECK(!km_store_init(&s,&a,0,rd,wr)&&a.profile==0&&a.map[2][2][0][0]==6);
    /* Save failure does not discard dirty RAM, retry at bounded intervals. */
    a.profile=1;km_store_changed(&s,0);fail_write=1;
    CHECK(km_store_service(&s,&a,2000,true)<0&&s.dirty&&s.failures==1);
    CHECK(km_store_service(&s,&a,6999,true)==0);
    CHECK(km_store_service(&s,&a,7000,true)<0);
    CHECK(km_store_service(&s,&a,12000,true)<0&&s.blocked&&s.failures==3);
    CHECK(km_store_service(&s,&a,20000,true)==0);
    CHECK(km_store_factory(&s,&b)<0&&s.dirty&&s.stored_profile==1);
    fail_write=0;CHECK(!km_store_factory(&s,&b)&&!s.dirty&&!s.blocked);
    CHECK(km_store_init(&t,&a,-EIO,rd,wr)<0&&!t.ready&&t.blocked);
    CHECK(km_store_factory(&t,&b)<0);
    CHECK(km_store_decode(&a,media,KM_STORE_SIZE-1u)<0);
    CHECK(!km_init(&a,defaults)&&!km_init(&b,defaults));
    a.macro_epoch=b.macro_epoch=42;
    CHECK(!km_set_active_layer(&a,1)&&!km_select_profile(&a,1)&&!km_set_active_layer(&a,2));
    uint8_t record[KM_LAYER_RECORD_SIZE];
    CHECK(!km_layer_record_encode(&a,record));
    CHECK(!km_select_profile(&b,1)&&!km_layer_record_decode(&b,record,sizeof(record)));
    CHECK(b.forced_layer==2&&b.layers==7&&b.preferred_layer[0]==1&&b.preferred_layer[2]==KM_LAYER_AUTO);
    CHECK(!km_select_profile(&b,0)&&b.layers==3);
    record[7]=3;
    CHECK(km_layer_record_decode(&b,record,sizeof(record))<0&&b.preferred_layer[2]==KM_LAYER_AUTO);
    record[7]=KM_LAYER_AUTO;b.macro_epoch++;
    CHECK(km_layer_record_decode(&b,record,sizeof(record))==-ESTALE);
    CHECK(km_layer_record_decode(&b,record,sizeof(record)-1)<0);
    return 0;
}

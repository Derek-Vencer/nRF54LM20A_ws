#include "profile_keymap.h"
#include <string.h>
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int km_selftest(void)
{
    static struct km_state k;
    static const km_layers defaults={
        {{4,KM_LAYER(1),KM_PROFILE_NEXT,4,KM_CONSUMER(0xcd),0}},
        {{5,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_LAYER(2)}},
        {{6,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT,KM_TRANSPARENT}}
    };
    struct nrf54lm20a_matrix_frame f={0};
    struct km_output o;
    CHECK(!km_init(&k,defaults));
    CHECK(!km_set(&k,1,0,0,0,7));
    CHECK(k.map[0][0][0][0]==4 && k.map[2][0][0][0]==4);
    CHECK(km_set(&k,3,0,0,0,4)<0 && km_set(&k,0,0,0,0,KM_TRANSPARENT)<0);
    f.s[0]=1;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=3;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4)&&k.layers==3);
    f.s[0]=2;CHECK(!km_update(&k,&f,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=3;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,5));
    f.s[0]=34;CHECK(!km_update(&k,&f,&o,0)&&k.layers==7);
    f.s[0]=35;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,6));
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&k.layers==1&&!nrf54lm20a_key_pressed(&o.keys,6));
    f.s[0]=9;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=8;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=12;CHECK(!km_update(&k,&f,&o,0)&&k.profile==1&&nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&!nrf54lm20a_key_pressed(&o.keys,4));
    f.s[0]=17;CHECK(!km_update(&k,&f,&o,0)&&nrf54lm20a_key_pressed(&o.keys,7)&&o.media==4);
    km_reset(&k);f.s[0]=0;
    CHECK(!km_update(&k,&f,&o,0)&&!o.media&&k.profile==1);
    f.s[0]=4;CHECK(!km_update(&k,&f,&o,0)&&k.profile==2);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0));
    f.s[0]=4;CHECK(!km_update(&k,&f,&o,0)&&k.profile==0);
    /* All 28 Consumer codes, including usages above FF. Verify real
     * matrix press/release and held-usage arbitration at high mask bits. */
    static const uint16_t usages[KM_CONSUMER_COUNT]={
        0xb5,0xb6,0xcd,0xe2,0xe9,0xea,0x6f,0x70,
        0xb7,0xb3,0xb4,0xcc,0x183,0x18a,0x192,0x194,
        0x221,0x223,0x224,0x225,0x226,0x227,0x22a,0x19f,
        0x1cb,0x29f,0x2a0,0x196
    };
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0));
    for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i){
        CHECK(km_consumer_bit(KM_CONSUMER(usages[i]))==(int)i);
        CHECK(!km_set(&k,0,0,0,0,KM_CONSUMER(usages[i])));
        f.s[0]=1;
        CHECK(!km_update(&k,&f,&o,0)&&o.media==(UINT32_C(1)<<i));
        CHECK(km_consumer_select(o.media,0)==usages[i]);
        f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&!o.media);
    }
    CHECK(!km_set(&k,0,0,0,1,KM_CONSUMER(0xe9)));
    CHECK(!km_set(&k,0,0,0,2,KM_CONSUMER(0x196)));
    f.s[0]=6;CHECK(!km_update(&k,&f,&o,0)&&o.media==(UINT32_C(1)<<4|UINT32_C(1)<<27));
    CHECK(km_consumer_select(o.media,0x196)==0x196);
    f.s[0]=2;CHECK(!km_update(&k,&f,&o,0)&&km_consumer_select(o.media,0x196)==0xe9);
    f.s[0]=0;CHECK(!km_update(&k,&f,&o,0)&&km_consumer_select(o.media,0xe9)==0);
    CHECK(km_consumer_select(0x90,0x70)==0x70);
    CHECK(km_consumer_select(0x10,0x70)==0xe9);
    CHECK(km_consumer_select(0xc0,0)==0x6f);
    CHECK(km_consumer_bit(0x106e)<0);
    /* Wireless factory defaults must affect only Layer 1, all three profiles.
     * Reject a missing/duplicate base number without mutating another profile. */
    CHECK(!km_init(&k,defaults));
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i)
            CHECK(!km_set(&k,p,0,1,i,(km_action)(0x1eu+i)));
    CHECK(!km_wireless_factory_defaults(&k));
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i){
            CHECK(k.map[p][0][1][i]==0x1eu+i);
            CHECK(k.map[p][1][1][i]==KM_BT1+i);
            CHECK(k.map[p][2][1][i]==KM_NONE);
        }
    CHECK(!km_set(&k,0,1,1,0,KM_TRANSPARENT));
    CHECK(!km_set(&k,2,0,1,4,KM_NONE));
    CHECK(km_wireless_factory_defaults(&k)<0);
    CHECK(k.map[0][1][1][0]==KM_TRANSPARENT);
    CHECK(!km_set(&k,2,0,1,4,0x22));
    CHECK(!km_set(&k,2,0,1,5,0x22));
    CHECK(km_wireless_factory_defaults(&k)<0);
    CHECK(k.map[0][1][1][0]==KM_TRANSPARENT);
    /* Upgrade uses immutable board coordinates rather than mutable Layer 0. */
    static km_layers migration_defaults[KM_PROFILES];
    CHECK(!km_init(&k,defaults));
    for(unsigned int p=0;p<KM_PROFILES;++p){
        memcpy(migration_defaults[p],defaults,sizeof(km_layers));
        for(unsigned int i=0;i<5;++i){
            migration_defaults[p][0][1][i]=(km_action)(0x1eu+i);
            CHECK(!km_set(&k,p,0,1,i,(km_action)(0x1eu+i)));
            CHECK(!km_set(&k,p,1,1,i,KM_TRANSPARENT));
        }
    }
    CHECK(km_wireless_migrate_defaults(&k,(const km_layers *)migration_defaults)==15);
    CHECK(km_wireless_migrate_defaults(&k,(const km_layers *)migration_defaults)==0);
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i)
            CHECK(k.map[p][1][1][i]==KM_BT1+i);
    /* Preserve explicit remaps and moved channel functions. */
    CHECK(!km_set(&k,0,1,1,0,KM_TRANSPARENT));
    CHECK(!km_set(&k,0,1,2,0,KM_BT1));
    CHECK(!km_set(&k,1,1,1,1,0x04));
    CHECK(!km_set(&k,2,0,1,2,0x04));
    CHECK(!km_set(&k,2,1,1,2,KM_TRANSPARENT));
    CHECK(km_wireless_migrate_defaults(&k,(const km_layers *)migration_defaults)==1);
    CHECK(k.map[0][1][1][0]==KM_TRANSPARENT&&k.map[0][1][2][0]==KM_BT1);
    CHECK(k.map[1][1][1][1]==0x04);
    CHECK(k.map[2][0][1][2]==0x04&&k.map[2][1][1][2]==KM_BT3);
    CHECK(!km_set(&k,0,1,1,4,KM_TRANSPARENT));
    migration_defaults[2][0][1][4]=KM_NONE;
    CHECK(km_wireless_migrate_defaults(&k,(const km_layers *)migration_defaults)<0);
    CHECK(k.map[0][1][1][4]==KM_TRANSPARENT);
    return 0;
}

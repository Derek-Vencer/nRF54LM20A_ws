#include "bt_settings_record.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static uint8_t a[BT_SETTINGS_MAX_BYTES], b[BT_SETTINGS_MAX_BYTES], large[BT_SETTINGS_MAX_BYTES];
static size_t n;
static void set(const char *key,const uint8_t *v,size_t len)
{
    int rc=bt_settings_record_update(a,n,key,v,len,b,sizeof(b));
    assert(rc>0); n=(size_t)rc; memcpy(a,b,n);
    assert(bt_settings_record_validate(a,n)==0);
}
static int count(const char *name,const uint8_t *value,size_t len,void *ctx)
{
    assert(name&&value&&len); (*(unsigned *)ctx)++; return 0;
}
int main(void)
{
    static const char *keys[]={"bt/keys/peer1/1","bt/keys/peer2/2",
                              "bt/keys/peer3/3","bt/keys/peer4/4"};
    uint8_t v[64], out[64], ids[35];
    memset(ids,0x55,sizeof(ids));
    bt_settings_record_empty(a); n=BT_SETTINGS_HEADER_BYTES;
    assert(bt_settings_record_validate(a,n)==0);
    set("bt/id",ids,sizeof(ids));
    for(unsigned i=0;i<4;i++){memset(v,(int)i+1,sizeof(v)); set(keys[i],v,sizeof(v));}
    set(keys[1],NULL,0);
    assert(bt_settings_record_get(a,n,keys[1],out,sizeof(out))==-ENOENT);
    memset(v,0xa5,sizeof(v));set(keys[1],v,sizeof(v));
    for(unsigned i=0;i<4;i++){
        assert(bt_settings_record_get(a,n,keys[i],out,sizeof(out))==(int)sizeof(out));
        for(unsigned j=0;j<sizeof(out);j++)assert(out[j]==(i==1?0xa5:i+1));
    }
    assert(bt_settings_record_get(a,n,"bt/id",out,sizeof(out))==(int)sizeof(ids));
    assert(!memcmp(out,ids,sizeof(ids)));
    unsigned c=0; assert(!bt_settings_record_visit(a,n,count,&c)&&c==5);
    assert(bt_settings_record_update(a,n,"bt/id",ids,sizeof(ids),b,sizeof(b))==(int)n);
    assert(!memcmp(a,b,n));
    memset(b,0xcc,sizeof(b));
    assert(bt_settings_record_update(a,n,"bt/overflow",large,sizeof(large),b,sizeof(b))==-ENOSPC);
    for(size_t i=0;i<sizeof(b);i++)assert(b[i]==0xcc);
    assert(bt_settings_record_update(a,n,"other/key",v,sizeof(v),b,sizeof(b))==-EINVAL);
    assert(bt_settings_record_validate(a,n-1)==-EINVAL);
    memcpy(b,a,n);b[3]=2;assert(bt_settings_record_validate(b,n)==-EINVAL);
    /* Duplicate exact first key in an otherwise valid record. */
    size_t first=4+strlen("bt/id")+sizeof(ids);
    memcpy(b,a,n);memcpy(b+n,a+4,first);
    assert(bt_settings_record_validate(b,n+first)==-EINVAL);
    set("bt/not-present",NULL,0);
    assert(bt_settings_record_get(a,n,"bt/id",out,1)==(int)sizeof(ids)&&out[0]==0x55);
    puts("BT_SETTINGS_RECORD_SELFTEST PASS: 4 independent keys, scoped delete, replacement, validation, overflow");
    return 0;
}

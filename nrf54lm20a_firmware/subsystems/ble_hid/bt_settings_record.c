#include "bt_settings_record.h"
#include <errno.h>
#include <string.h>

static const uint8_t magic[] = {'B','T','S',1};
struct entry { const uint8_t *name, *value; size_t namesz, valuesz, next; };

static size_t get16(const uint8_t *p)
{ return (size_t)p[0] | ((size_t)p[1] << 8); }

static void put16(uint8_t *p, size_t n)
{ p[0]=(uint8_t)n; p[1]=(uint8_t)(n>>8); }

static int valid_name(const uint8_t *s, size_t n)
{
    if (!s || n<4 || n>BT_SETTINGS_NAME_MAX || memcmp(s,"bt/",3)) return 0;
    for (size_t i=0;i<n;i++)
        if (s[i]<0x21 || s[i]>0x7e ||
            (s[i]=='/' && (i+1==n || s[i+1]=='/'))) return 0;
    return 1;
}

static int parse(const uint8_t *src, size_t len, size_t off, struct entry *e)
{
    if (off>len || len-off<4) return -EINVAL;
    e->namesz=get16(src+off); e->valuesz=get16(src+off+2);
    if (!e->valuesz || e->namesz>len-off-4 ||
        e->valuesz>len-off-4-e->namesz) return -EINVAL;
    e->name=src+off+4; e->value=e->name+e->namesz;
    e->next=off+4+e->namesz+e->valuesz;
    return valid_name(e->name,e->namesz)?0:-EINVAL;
}

static int same(const struct entry *e, const uint8_t *name, size_t n)
{ return e->namesz==n && !memcmp(e->name,name,n); }

void bt_settings_record_empty(uint8_t *dst)
{ memcpy(dst,magic,sizeof(magic)); }

int bt_settings_record_validate(const uint8_t *src,size_t len)
{
    if (!src || len<sizeof(magic) || len>BT_SETTINGS_MAX_BYTES ||
        memcmp(src,magic,sizeof(magic))) return -EINVAL;
    for (size_t off=sizeof(magic);off<len;) {
        struct entry e;
        if (parse(src,len,off,&e)) return -EINVAL;
        for (size_t prior=sizeof(magic);prior<off;) {
            struct entry p;
            if (parse(src,len,prior,&p)||same(&p,e.name,e.namesz)) return -EINVAL;
            prior=p.next;
        }
        off=e.next;
    }
    return 0;
}

int bt_settings_record_visit(const uint8_t *src,size_t len,
                             bt_settings_visit_fn visit,void *ctx)
{
    if (!visit || bt_settings_record_validate(src,len)) return -EINVAL;
    for (size_t off=sizeof(magic);off<len;) {
        struct entry e; char name[BT_SETTINGS_NAME_MAX+1];
        if (parse(src,len,off,&e)) return -EINVAL;
        memcpy(name,e.name,e.namesz); name[e.namesz]=0;
        int rc=visit(name,e.value,e.valuesz,ctx);
        if (rc) return rc;
        off=e.next;
    }
    return 0;
}

int bt_settings_record_get(const uint8_t *src,size_t len,const char *name,
                           uint8_t *dst,size_t cap)
{
    if (!name || !valid_name((const uint8_t *)name,strlen(name)) ||
        bt_settings_record_validate(src,len)) return -EINVAL;
    for (size_t off=sizeof(magic);off<len;) {
        struct entry e;
        if (parse(src,len,off,&e)) return -EINVAL;
        if (same(&e,(const uint8_t *)name,strlen(name))) {
            if(dst) memcpy(dst,e.value,cap<e.valuesz?cap:e.valuesz);
            return (int)e.valuesz;
        }
        off=e.next;
    }
    return -ENOENT;
}

int bt_settings_record_update(const uint8_t *src,size_t len,const char *name,
                              const uint8_t *value,size_t value_len,
                              uint8_t *dst,size_t cap)
{
    if (!dst || dst==src || !name || (!value && value_len) ||
        !valid_name((const uint8_t *)name,strlen(name)) ||
        bt_settings_record_validate(src,len)) return -EINVAL;
    size_t n=strlen(name), result=len;
    if (value_len>BT_SETTINGS_MAX_BYTES) return -ENOSPC;
    for (size_t off=sizeof(magic);off<len;) {
        struct entry e;
        if (parse(src,len,off,&e)) return -EINVAL;
        if (same(&e,(const uint8_t *)name,n)) {
            // Preserve record order on identical save, avoiding needless writes.
            if (value_len==e.valuesz && !memcmp(e.value,value,value_len)) {
                if(len>cap)return -ENOSPC;
                memcpy(dst,src,len);return (int)len;
            }
            result-=e.next-off;
        }
        off=e.next;
    }
    if (value_len) result+=4+n+value_len;
    if (result>cap || result>BT_SETTINGS_MAX_BYTES) return -ENOSPC;
    memcpy(dst,magic,sizeof(magic));
    size_t pos=sizeof(magic);
    for (size_t off=sizeof(magic);off<len;) {
        struct entry e;
        if (parse(src,len,off,&e)) return -EINVAL;
        if (!same(&e,(const uint8_t *)name,n)) {
            memcpy(dst+pos,src+off,e.next-off); pos+=e.next-off;
        }
        off=e.next;
    }
    if (value_len) {
        put16(dst+pos,n); put16(dst+pos+2,value_len);
        memcpy(dst+pos+4,name,n); memcpy(dst+pos+4+n,value,value_len);
    }
    return (int)result;
}

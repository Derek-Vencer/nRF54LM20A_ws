/* Development backend, deliberately not enabled until product BLE init is
 * integrated and verified against the NCS target. */
#include "bt_settings_shared.h"
#include "bt_settings_record.h"
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/settings/settings.h>

K_MUTEX_DEFINE(bt_settings_lock);
K_MUTEX_DEFINE(bt_settings_load_lock);
static _Alignas(16) uint8_t current[BT_SETTINGS_MAX_BYTES];
static _Alignas(16) uint8_t staged[BT_SETTINGS_MAX_BYTES];
static _Alignas(16) uint8_t loading[BT_SETTINGS_MAX_BYTES];
static bool registered;
static atomic_t storage_fault;
bool bt_settings_shared_healthy(void){return !atomic_get(&storage_fault);}
/* Custom backend hook: registration waits for the application ZMS owner. */
int settings_backend_init(void){return 0;}

/* Caller holds bt_settings_lock. Never treat a storage/format error as blank. */
static int refresh(void)
{
    int n=km_nv_bt_blob_read(current,sizeof(current));
    if(n==-ENOENT){
        bt_settings_record_empty(current);
        return BT_SETTINGS_HEADER_BYTES;
    }
    if(n<0)return n;
    return bt_settings_record_validate(current,(size_t)n)?-EINVAL:n;
}
struct read_value { const uint8_t *value; size_t len; };
static ssize_t read_cb(void *arg,void *buf,size_t len)
{
    const struct read_value *r=arg;
    size_t n=len<r->len?len:r->len;
    memcpy(buf,r->value,n);
    return (ssize_t)n;
}
static int load_entry(const char *name,const uint8_t *val,size_t len,void *ctx)
{
    struct read_value r={val,len};
    return settings_call_set_handler(name,len,read_cb,&r,ctx);
}
static int load(struct settings_store *cs,const struct settings_load_arg *arg)
{
    ARG_UNUSED(cs);
    /* A settings handler may save while being called: use an independent
     * immutable snapshot; do not hold the writer mutex across the callback. */
    k_mutex_lock(&bt_settings_load_lock,K_FOREVER);
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    int n=refresh();
    if(n>0)memcpy(loading,current,(size_t)n);
    k_mutex_unlock(&bt_settings_lock);
    int rc=n<0?n:bt_settings_record_visit(loading,(size_t)n,load_entry,(void *)arg);
    k_mutex_unlock(&bt_settings_load_lock);
    return rc;
}
static ssize_t get(struct settings_store *cs,const char *name,char *buf,size_t cap)
{
    ARG_UNUSED(cs);
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    int n=refresh();
    int rc=n<0?n:bt_settings_record_get(current,(size_t)n,name,(uint8_t *)buf,cap);
    k_mutex_unlock(&bt_settings_lock);
    return rc;
}
static ssize_t get_len(struct settings_store *cs,const char *name)
{
    ssize_t rc=get(cs,name,NULL,0);
    return rc==-ENOENT?0:rc;
}
int bt_settings_shared_read(const char *name,uint8_t *data,size_t cap)
{ return (int)get(NULL,name,(char *)data,cap); }
static int count_bond(const char *name,const uint8_t *value,size_t len,void *ctx)
{
    ARG_UNUSED(value);ARG_UNUSED(len);
    if(!strncmp(name,"bt/keys/",8))++*(int *)ctx;
    return 0;
}
int bt_settings_shared_count_bonds(void)
{
    int count=0;
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    int n=refresh();
    int rc=n<0?n:bt_settings_record_visit(current,(size_t)n,count_bond,&count);
    k_mutex_unlock(&bt_settings_lock);
    return rc<0?rc:count;
}
static int save(struct settings_store *cs,const char *name,const char *val,size_t len)
{
    ARG_UNUSED(cs);
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    int n=refresh(),rc=n;
    if(n>=0){
        rc=bt_settings_record_update(current,(size_t)n,name,(const uint8_t *)val,
                                     len,staged,sizeof(staged));
        if(rc>=0){
            if(rc==n&&!memcmp(current,staged,(size_t)n))rc=0;
            else {
                int expected=rc;
                rc=km_nv_bt_blob_write(staged,(size_t)expected);
                if(!rc){
                    n=refresh();
                    if(n!=expected||memcmp(current,staged,(size_t)expected))
                        rc=n<0?n:-EIO;
                }
            }
        }
    }
    if(rc<0)atomic_set(&storage_fault,1);
    k_mutex_unlock(&bt_settings_lock);
    return rc;
}
static const struct settings_store_itf itf={
    .csi_load=load,.csi_load_one=get,.csi_get_val_len=get_len,.csi_save=save
};
static struct settings_store backend={.cs_itf=&itf};
int bt_settings_shared_register(void)
{
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    int rc=refresh();
    if(rc>=0&&!registered){
        settings_src_register(&backend);
        settings_dst_register(&backend);
        registered=true;
    }
    k_mutex_unlock(&bt_settings_lock);
    return rc<0?rc:0;
}

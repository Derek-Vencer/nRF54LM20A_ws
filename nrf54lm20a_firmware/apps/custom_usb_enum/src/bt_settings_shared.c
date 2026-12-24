/* Development backend, deliberately not enabled until product BLE init is
 * integrated and verified against the NCS target. */
#include "bt_settings_shared.h"
#include "bt_settings_record.h"
#include "dfu_usb.h"
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>

K_MUTEX_DEFINE(bt_settings_lock);
K_MUTEX_DEFINE(bt_settings_load_lock);
static _Alignas(16) uint8_t current[BT_SETTINGS_MAX_BYTES];
static _Alignas(16) uint8_t staged[BT_SETTINGS_MAX_BYTES];
static _Alignas(16) uint8_t loading[BT_SETTINGS_MAX_BYTES];
static bool registered;
static atomic_t storage_fault,hard_fault,retry_pending;
static _Alignas(16) uint8_t retry_record[BT_SETTINGS_MAX_BYTES];
static size_t retry_len;
static int64_t retry_at;
static bool retryable(int rc){return rc==-EBUSY||rc==-EAGAIN;}
int bt_settings_shared_error(void){return (int)atomic_get(&storage_fault);}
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
// Only exact, verified durable replay can clear a transient write fault.
// Permanent errors stay latched; never log keys or values.
static int commit_record(const uint8_t *record,size_t len)
{
    int rc=km_nv_bt_blob_write(record,len);
    if(!rc){
        int n=refresh();
        if(n!=(int)len||memcmp(current,record,len))rc=n<0?n:-EIO;
    }
    return rc;
}
static void record_failure(int rc,const char *stage,bool replayable)
{
    atomic_set(&storage_fault,rc);
    if(!replayable)atomic_set(&hard_fault,rc);
    printk("[BT_STORAGE] stage=%s rc=%d pending=%u hard=%d\n",stage,rc,
           (unsigned)atomic_get(&retry_pending),(int)atomic_get(&hard_fault));
}
static void commit_success(void)
{
    retry_len=0;atomic_clear(&retry_pending);
    atomic_set(&storage_fault,atomic_get(&hard_fault));
}
static int save(struct settings_store *cs,const char *name,const char *val,size_t len)
{
    ARG_UNUSED(cs);
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    bool pending=atomic_get(&retry_pending)!=0;
    int n=refresh(),rc=n;
    const char *stage="read";
    bool replayable=false;
    if(n>=0){
        if(pending){n=(int)retry_len;memcpy(current,retry_record,retry_len);}
        stage="update";
        rc=bt_settings_record_update(current,(size_t)n,name,(const uint8_t *)val,
                                     len,staged,sizeof(staged));
        if(rc>=0){
            if(!pending&&rc==n&&!memcmp(current,staged,(size_t)n))rc=0;
            else {
                if(dfu_usb_locked()){k_mutex_unlock(&bt_settings_lock);return -EBUSY;} int expected=rc;
                stage="commit";
                rc=commit_record(staged,(size_t)expected);
                if(retryable(rc)){
                    memcpy(retry_record,staged,(size_t)expected);
                    retry_len=(size_t)expected;retry_at=k_uptime_get()+250;
                    atomic_set(&retry_pending,1);replayable=true;
                }else if(!rc)commit_success();
                else {retry_len=0;atomic_clear(&retry_pending);}
            }
        }
    }
    if(rc<0)record_failure(rc,stage,replayable);
    k_mutex_unlock(&bt_settings_lock);
    return rc;
}
void bt_settings_shared_service(void)
{
    if(dfu_usb_locked()||!atomic_get(&retry_pending))return;
    k_mutex_lock(&bt_settings_lock,K_FOREVER);
    if(atomic_get(&retry_pending)&&k_uptime_get()>=retry_at){
        int rc=commit_record(retry_record,retry_len);
        if(!rc){
            commit_success();
            printk("[BT_STORAGE] RETRY_VERIFIED healthy=%u\n",
                   (unsigned)bt_settings_shared_healthy());
        }else if(retryable(rc))retry_at=k_uptime_get()+1000;
        else{
            retry_len=0;atomic_clear(&retry_pending);
            record_failure(rc,"retry",false);
        }
    }
    k_mutex_unlock(&bt_settings_lock);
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

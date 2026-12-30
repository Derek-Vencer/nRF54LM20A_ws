#include "keymap_nv.h"
#include "nkro_policy.h"
#include "debug_hid.h"
#if NRF54LM20A_RGB_LAB
#include "rgb_fx.h"
static struct km_state *rgb_nv_owner;
#endif
#if NRF54LM20A_USB_DFU
#include "dfu_usb.h"
#endif
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#define SECTOR_SIZE 4096u
#define RECORD_ID UINT32_C(0x4b4d0001)
#define MACRO_ID(i) (UINT32_C(0x4d410001)+(i))
#define MT_ID UINT32_C(0x4d540001)
#define TG_ID UINT32_C(0x54470001)
#define LAYER_ID UINT32_C(0x4c590001)
#define NKRO_ID UINT32_C(0x4e4b0001)
#define NV_PART DT_NODELABEL(storage_partition)
BUILD_ASSERT(DT_SAME_NODE(DT_PARENT(DT_PARENT(NV_PART)),DT_NODELABEL(cpuapp_rram)));
BUILD_ASSERT(PARTITION_OFFSET(storage_partition)==0x1f4000u);
BUILD_ASSERT(PARTITION_SIZE(storage_partition)==36u*1024u);
BUILD_ASSERT(PARTITION_OFFSET(storage_partition)%SECTOR_SIZE==0u);
BUILD_ASSERT(PARTITION_SIZE(storage_partition)%SECTOR_SIZE==0u);
BUILD_ASSERT(PARTITION_OFFSET(storage_partition)+PARTITION_SIZE(storage_partition)<=
             DT_REG_SIZE(DT_NODELABEL(cpuapp_rram)));
BUILD_ASSERT(IS_ENABLED(CONFIG_SOC_FLASH_NRF_RRAM));
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMS_DATA_CRC));
BUILD_ASSERT(!IS_ENABLED(CONFIG_SOC_FLASH_NRF_RRAM_UICR));
#if NRF54LM20A_USB_DFU
BUILD_ASSERT(IS_ENABLED(CONFIG_BOOTLOADER_MCUBOOT));
BUILD_ASSERT(DT_SAME_NODE(DT_CHOSEN(zephyr_code_partition),DT_NODELABEL(slot0_partition)));
BUILD_ASSERT(PARTITION_OFFSET(slot0_partition)+PARTITION_SIZE(slot0_partition)<=PARTITION_OFFSET(storage_partition));
#else
BUILD_ASSERT(!IS_ENABLED(CONFIG_USE_DT_CODE_PARTITION));
BUILD_ASSERT(CONFIG_FLASH_LOAD_OFFSET==0);
BUILD_ASSERT(CONFIG_FLASH_LOAD_SIZE==PARTITION_OFFSET(storage_partition));
#endif
BUILD_ASSERT(KM_STORE_SIZE+256u<SECTOR_SIZE);

static struct zms_fs fs;
static struct km_store store;
static bool layer_dirty;
static unsigned int layer_failures;
static int64_t layer_due;
static _Alignas(16) uint8_t verify[KM_STORE_SIZE];
static _Alignas(16) uint8_t macro_record[KM_MACRO_RECORD_MAX];
static struct km_macro_slot macro_read;
static uint32_t max_epoch;
static _Alignas(16) uint8_t mt_record[KM_MT_RECORD_SIZE];
static _Alignas(16) uint8_t tg_record[KM_TG_RECORD_SIZE];
BUILD_ASSERT(KM_TG_RECORD_SIZE+256u<SECTOR_SIZE);
BUILD_ASSERT(KM_TG_RECORD_SIZE<=KM_STORE_SIZE);
BUILD_ASSERT(KM_MT_RECORD_SIZE+256u<SECTOR_SIZE);
BUILD_ASSERT(KM_MACRO_RECORD_MAX+256u<SECTOR_SIZE);
/* Live data <= one map record + ten macro records; ZMS needs free GC sectors.
 * Only this main-loop owner uses the mounted filesystem. */
void km_nv_macro_load(struct km_state *k,struct km_macro *m)
{
    if(k->macro_epoch>max_epoch)max_epoch=k->macro_epoch;
    if(!store.ready)return;
    for(unsigned int i=0;i<KM_MACRO_COUNT;++i){
        ssize_t n=zms_get_data_length(&fs,MACRO_ID(i));uint32_t gen=0;
        if(n==-ENOENT)continue;
        if(n<16||n>(ssize_t)sizeof(macro_record)||
           zms_read(&fs,MACRO_ID(i),macro_record,(size_t)n)!=n||
           km_macro_decode(&macro_read,i,&gen,macro_record,(size_t)n)){
            nrf54lm20a_usb_debug_printf("[MACRO] LOAD INVALID M%u",i+1);continue;
        }
        if(gen>max_epoch)max_epoch=gen;
        if(!store.blocked&&k->macro_epoch&&gen==k->macro_epoch)m->slots[i]=macro_read;
    }
    nrf54lm20a_usb_debug_printf("[MACRO] INIT epoch=%u", (unsigned int)k->macro_epoch);
}
static int ensure_epoch(struct km_state *k)
{
    if(!k||!store.ready||store.blocked)return -EIO;
    if(!k->macro_epoch){
        if(max_epoch==UINT32_MAX)return -ERANGE;
        k->macro_epoch=max_epoch+1u;
        /* Establish durable generation before any macro record is visible. */
        int rc=km_store_factory(&store,k);
        if(rc){k->macro_epoch=0;return rc;}
        max_epoch=k->macro_epoch;
    }
    return 0;
}
/* Six-byte version/epoch/preference record. Separate from keymap profiles
 * and RGB; factory epoch invalidates it without extra writes on reset. */
int km_nv_nkro_load(const struct km_state *k,bool *enabled)
{
    if(!k||!enabled)return -EINVAL;
    *enabled=true;
    if(!store.ready||store.blocked)return -EIO;
    _Alignas(16) uint8_t record[NKRO_NV_BYTES];
    ssize_t len=zms_get_data_length(&fs,NKRO_ID);
    if(len==-ENOENT)return 0;
    if(len!=(ssize_t)sizeof(record))return len<0?(int)len:-EINVAL;
    if(zms_read(&fs,NKRO_ID,record,sizeof(record))!=len)return -EIO;
    uint32_t gen;bool value;
    int rc=nkro_nv_decode(record,&gen,&value);
    if(rc)return rc;
    if(gen>max_epoch)max_epoch=gen;
    if(k->macro_epoch&&k->macro_epoch==gen)*enabled=value;
    return 0;
}
int km_nv_nkro_save(struct km_state *k,bool enabled)
{
    if(!k||!store.ready||store.blocked||store.error)return -EIO;
    if(store.dirty)return -EBUSY;
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return -EBUSY;
#endif
    int rc=ensure_epoch(k);if(rc)return rc;
    _Alignas(16) uint8_t record[NKRO_NV_BYTES],check[NKRO_NV_BYTES];
    nkro_nv_encode(record,k->macro_epoch,enabled);
    ssize_t len=zms_write(&fs,NKRO_ID,record,sizeof(record));
    if(len<0)return (int)len;
    if(len&&len!=(ssize_t)sizeof(record))return -EIO;
    if(zms_get_data_length(&fs,NKRO_ID)!=(ssize_t)sizeof(record)||
       zms_read(&fs,NKRO_ID,check,sizeof(check))!=(ssize_t)sizeof(check)||
       memcmp(record,check,sizeof(record)))return -EIO;
    return 0;
}
int km_nv_macro_save(void *ctx,unsigned int i,const struct km_macro_slot *slot)
{
    struct km_state *k=ctx;
    if(i>=KM_MACRO_COUNT)return -EINVAL;
    int rc_epoch=ensure_epoch(k);if(rc_epoch)return rc_epoch;
    int n=km_macro_encode(slot,i,k->macro_epoch,macro_record,sizeof(macro_record));
    if(n<0)return n;
    ssize_t rc=zms_write(&fs,MACRO_ID(i),macro_record,(size_t)n);
    if(rc<0)return (int)rc;
    if(rc&&rc!=n)return -EIO;
    if(zms_get_data_length(&fs,MACRO_ID(i))!=n||
       zms_read(&fs,MACRO_ID(i),verify,(size_t)n)!=n||
       memcmp(verify,macro_record,(size_t)n))return -EIO;
    nrf54lm20a_usb_debug_printf("[MACRO] SAVE OK M%u count=%u epoch=%u",i+1,slot->count,(unsigned int)k->macro_epoch);
    return 0;
}
void km_nv_mt_load(const struct km_state *k,struct km_modtap *m)
{
    if(!store.ready)return;
    ssize_t n=zms_get_data_length(&fs,MT_ID);
    if(n==-ENOENT)return;
    uint32_t epoch=0;
    if(n!=(ssize_t)sizeof(mt_record)||zms_read(&fs,MT_ID,mt_record,sizeof(mt_record))!=n||
       km_mt_decode(&m->stage,&epoch,mt_record,sizeof(mt_record))){
        nrf54lm20a_usb_debug_printf("[MODTAP] LOAD INVALID; explicit SET/CLEAR to repair");return;
    }
    if(epoch>max_epoch)max_epoch=epoch;
    if(!store.blocked&&k->macro_epoch&&epoch==k->macro_epoch)m->config=m->stage;
    nrf54lm20a_usb_debug_printf("[MODTAP] INIT epoch=%u match=%d",(unsigned int)epoch,(int)(epoch==k->macro_epoch));
}
bool km_nv_mt_ready(void)
{
    return store.ready&&!store.blocked&&!store.dirty&&!layer_dirty&&!store.error;
}
int km_nv_mt_save(void *ctx,const struct km_mt_table *table)
{
    struct km_state *k=ctx;
    if(!km_nv_mt_ready())return -EIO;
    int rc=ensure_epoch(k);if(rc)return rc;
    rc=km_mt_encode(table,k->macro_epoch,mt_record,sizeof(mt_record));if(rc)return rc;
    ssize_t n=zms_write(&fs,MT_ID,mt_record,sizeof(mt_record));
    if(n<0)return (int)n;
    if(n&&n!=(ssize_t)sizeof(mt_record))return -EIO;
    if(zms_get_data_length(&fs,MT_ID)!=(ssize_t)sizeof(mt_record)||
       zms_read(&fs,MT_ID,verify,sizeof(mt_record))!=(ssize_t)sizeof(mt_record)||
       memcmp(verify,mt_record,sizeof(mt_record)))return -EIO;
    nrf54lm20a_usb_debug_printf("[MODTAP] SAVE OK epoch=%u",(unsigned int)k->macro_epoch);
    return 0;
}
void km_nv_tg_load(const struct km_state *k,struct km_toggle *t)
{
    if(!store.ready)return;
    ssize_t n=zms_get_data_length(&fs,TG_ID);
    if(n==-ENOENT)return;
    uint32_t epoch=0;
    if(n!=(ssize_t)sizeof(tg_record)||zms_read(&fs,TG_ID,tg_record,sizeof(tg_record))!=n||
       km_tg_decode(&t->stage,&epoch,tg_record,sizeof(tg_record))){
        nrf54lm20a_usb_debug_printf("[TOGGLE] LOAD INVALID; explicit SET/CLEAR to repair");return;
    }
    if(epoch>max_epoch)max_epoch=epoch;
    if(!store.blocked&&k->macro_epoch&&epoch==k->macro_epoch)t->config=t->stage;
    km_tg_reset(t);
    nrf54lm20a_usb_debug_printf("[TOGGLE] INIT epoch=%u match=%d",(unsigned int)epoch,(int)(epoch==k->macro_epoch));
}
int km_nv_tg_save(void *ctx,const struct km_tg_table *table)
{
    struct km_state *k=ctx;
    if(!km_nv_mt_ready())return -EIO;
    int rc=ensure_epoch(k);if(rc)return rc;
    rc=km_tg_encode(table,k->macro_epoch,tg_record,sizeof(tg_record));if(rc)return rc;
    ssize_t n=zms_write(&fs,TG_ID,tg_record,sizeof(tg_record));
    if(n<0)return (int)n;
    if(n&&n!=(ssize_t)sizeof(tg_record))return -EIO;
    if(zms_get_data_length(&fs,TG_ID)!=(ssize_t)sizeof(tg_record)||
       zms_read(&fs,TG_ID,verify,sizeof(tg_record))!=(ssize_t)sizeof(tg_record)||
       memcmp(verify,tg_record,sizeof(tg_record)))return -EIO;
    nrf54lm20a_usb_debug_printf("[TOGGLE] SAVE OK epoch=%u",(unsigned int)k->macro_epoch);
    return 0;
}
static int read_record(uint8_t *data,size_t len)
{
    ssize_t n=zms_get_data_length(&fs,RECORD_ID);
    if(n<0)return (int)n;
    if((n!=(ssize_t)KM_STORE_V1_SIZE&&n!=(ssize_t)KM_STORE_SIZE)||(size_t)n>len)return -EINVAL;
    return (int)zms_read(&fs,RECORD_ID,data,(size_t)n);
}
static int write_record(const uint8_t *data,size_t len)
{
    ssize_t n=zms_write(&fs,RECORD_ID,data,len);
    if(n<0)return (int)n;
    if(n!=0&&(size_t)n!=len)return -EIO;
    /* Verify the committed record and ZMS data CRC before reporting saved. */
    int rc=read_record(verify,len);
    if(rc!=(int)len)return rc<0?rc:-EIO;
    if(memcmp(data,verify,len))return -EIO;
    return (int)n;
}
void km_nv_init(struct km_state *k)
{
#if NRF54LM20A_RGB_LAB
    rgb_nv_owner=k;
#endif
    fs.flash_device=PARTITION_DEVICE(storage_partition);
    fs.offset=PARTITION_OFFSET(storage_partition);
    fs.sector_size=SECTOR_SIZE;
    fs.sector_count=PARTITION_SIZE(storage_partition)/SECTOR_SIZE;
    int rc=-ENODEV;
    if(device_is_ready(fs.flash_device)){
        const struct flash_parameters *p=flash_get_parameters(fs.flash_device);
        if(p&&p->write_block_size==16u)rc=zms_mount(&fs);
        else rc=-EINVAL;
    }
    rc=km_store_init(&store,k,rc,read_record,write_record);
    int lr=-ENOENT;
    if(store.ready){
        uint8_t record[KM_LAYER_RECORD_SIZE];
        ssize_t len=zms_get_data_length(&fs,LAYER_ID);
        if(len==(ssize_t)sizeof(record)){
            if(zms_read(&fs,LAYER_ID,record,sizeof(record))==len){
                /* Track even stale generations, so factory recovery cannot
                 * accidentally make an orphaned preference current again. */
                if(record[0]==1&&sys_get_le32(record+1)>max_epoch)
                    max_epoch=sys_get_le32(record+1);
                lr=rc?-EIO:km_layer_record_decode(k,record,sizeof(record));
            }else lr=-EIO;
        }else lr=len<0?(int)len:-EINVAL;
    }
    nrf54lm20a_usb_debug_printf("[LAYER_NV] LOAD rc=%d P%u force=%02x prefs=%02x/%02x/%02x",
        lr,k->profile+1,k->forced_layer,k->preferred_layer[0],k->preferred_layer[1],k->preferred_layer[2]);
    nrf54lm20a_usb_debug_printf("[STORAGE] INIT ready=%d load=%u P%u rc=%d offset=0x%x size=%u",
        (int)store.ready,store.load,k->profile+1,rc,(unsigned int)fs.offset,
        (unsigned int)PARTITION_SIZE(storage_partition));
}
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
/* Separate migration marker preserves the existing KMP1/2/3 record format.
 * Commit map first; on interrupted migration, filling transparent slots is
 * idempotent. Never re-seed after the marker is durable. */
#define WL_DEFAULTS_ID UINT32_C(0x574c4401)
static bool wl_marker_pending;
static unsigned int wl_marker_failures;
static int64_t wl_marker_due;
static void wl_marker_save(void)
{
    if(!wl_marker_pending||!store.ready||store.blocked||store.dirty||store.error||
       wl_marker_failures>=3u||k_uptime_get()<wl_marker_due)return;
    const uint8_t marker=1;
    uint8_t check=0;
    ssize_t n=zms_write(&fs,WL_DEFAULTS_ID,&marker,sizeof(marker));
    if((n==0||n==(ssize_t)sizeof(marker))&&
       zms_get_data_length(&fs,WL_DEFAULTS_ID)==(ssize_t)sizeof(marker)&&
       zms_read(&fs,WL_DEFAULTS_ID,&check,sizeof(check))==(ssize_t)sizeof(check)&&check==marker){
        wl_marker_pending=false;
        printk("[BT_DEFAULTS] MIGRATION SAVED\n");
    }else{
        ++wl_marker_failures;wl_marker_due=k_uptime_get()+KM_STORE_RETRY_MS;
        printk("[BT_DEFAULTS] MARKER WRITE FAIL rc=%d\n",(int)n);
    }
}
void km_nv_wireless_defaults(struct km_state *k,const km_layers defaults[KM_PROFILES])
{
    if(!store.ready||store.blocked||store.error)return;
    uint8_t marker=0;
    ssize_t n=zms_get_data_length(&fs,WL_DEFAULTS_ID);
    if(n!=-ENOENT){
        if(n!=1||zms_read(&fs,WL_DEFAULTS_ID,&marker,1)!=1||marker!=1)
            printk("[BT_DEFAULTS] INVALID MARKER; preserve stored remaps\n");
        return;
    }
    int changed=km_wireless_migrate_defaults(k,defaults);
    if(changed<0){printk("[BT_DEFAULTS] MAP INVALID rc=%d\n",changed);return;}
    printk("[BT_DEFAULTS] MIGRATION added=%d\n",changed);
    /* The existing commit function does not change the macro/factory epoch. */
    if(changed&&km_store_factory(&store,k)){
        km_store_changed(&store,k_uptime_get());
        printk("[BT_DEFAULTS] MAP SAVE PENDING\n");
    }
    wl_marker_pending=true;
    wl_marker_save();
}
#endif
void km_nv_changed(void)
{
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return;
#endif
    km_store_changed(&store,k_uptime_get());
}
void km_nv_layer_changed(void)
{
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return;
#endif
    layer_dirty=true;layer_due=k_uptime_get()+KM_STORE_DELAY_MS;layer_failures=0;
}
static int layer_save(struct km_state *k)
{
    int rc=ensure_epoch(k);if(rc)return rc;
    uint8_t data[KM_LAYER_RECORD_SIZE],check[KM_LAYER_RECORD_SIZE];
    rc=km_layer_record_encode(k,data);if(rc)return rc;
    ssize_t n=zms_write(&fs,LAYER_ID,data,sizeof(data));
    if(n<0)return (int)n;
    if(n!=0&&n!=(ssize_t)sizeof(data))return -EIO;
    if(zms_get_data_length(&fs,LAYER_ID)!=(ssize_t)sizeof(check)||
       zms_read(&fs,LAYER_ID,check,sizeof(check))!=(ssize_t)sizeof(check)||
       memcmp(data,check,sizeof(data)))return -EIO;
    return 0;
}
void km_nv_service(struct km_state *k,bool idle)
{
    int64_t start=k_uptime_get();
    int rc=km_store_service(&store,k,start,idle);
    if(rc>0)nrf54lm20a_usb_debug_printf("[STORAGE] SAVE OK P%u writes=%u ms=%u",
        k->profile+1,(unsigned int)store.writes,(unsigned int)(k_uptime_get()-start));
    else if(rc<0)nrf54lm20a_usb_debug_printf("[STORAGE] SAVE FAIL rc=%d attempts=%u blocked=%d",
        rc,store.failures,(int)store.blocked);
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return;
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(idle)wl_marker_save();
#endif
    if(idle&&layer_dirty&&store.ready&&!store.blocked&&!store.dirty&&layer_failures<3&&start>=layer_due){
        rc=layer_save(k);
        if(!rc){layer_dirty=false;layer_failures=0;}
        else{++layer_failures;layer_due=k_uptime_get()+KM_STORE_RETRY_MS;}
        nrf54lm20a_usb_debug_printf("[LAYER_NV] SAVE rc=%d prefs=%02x/%02x/%02x attempts=%u",
            rc,k->preferred_layer[0],k->preferred_layer[1],k->preferred_layer[2],layer_failures);
    }
}
int km_nv_factory(struct km_state *defaults)
{
    if(max_epoch==UINT32_MAX)return -ERANGE;
    defaults->macro_epoch=max_epoch+1u;
    int rc=km_store_factory(&store,defaults);
    if(!rc){max_epoch=defaults->macro_epoch;layer_dirty=false;layer_failures=0;}
    nrf54lm20a_usb_debug_printf("[STORAGE] FACTORY_RESET rc=%d writes=%u",rc,(unsigned int)store.writes);
    return rc;
}
void km_nv_reply(const struct km_state *k,int operation_rc,uint8_t out[32])
{
    memset(out,0,32);
    out[0]='N';out[1]='V';out[2]=1;
    out[3]=(store.ready?1u:0u)|(store.dirty?2u:0u)|(store.blocked?4u:0u);
    out[4]=store.load;out[5]=(uint8_t)(k->profile+1u);out[6]=store.stored_profile;
    out[7]=store.failures;
    sys_put_le32(store.writes,out+8);
    sys_put_le32((uint32_t)store.error,out+12);
    sys_put_le32((uint32_t)operation_rc,out+16);
    out[20]='M';out[21]='T';out[22]=1;
    out[23]='T';out[24]='G';out[25]=1;
#if NRF54LM20A_RGB_LAB
    out[26]='R';out[27]='G';out[28]=1;
    out[29]='R';out[30]='S';out[31]=1;
#endif
}
void km_nv_status(void)
{
    nrf54lm20a_usb_debug_printf("[STORAGE] ready=%d dirty=%d blocked=%d load=%u savedP=%u writes=%u rc=%d",
        (int)store.ready,(int)store.dirty,(int)store.blocked,store.load,
        store.stored_profile,(unsigned int)store.writes,store.error);
}

#if NRF54LM20A_USB_DFU
#ifdef NRF54LM20A_WIRELESS_FULL
/* Retain the diagnostic SKU's signed trial manifest across 0.3.0.3 -> full.
 * One ZMS owner only; no second mount of this partition. */
#define DFU_META_ID UINT32_C(0x57444631)
#else
#define DFU_META_ID UINT32_C(0x4b444631)
#endif
bool km_nv_dfu_ready(void)
{
    return store.ready&&!store.blocked&&!store.dirty&&!store.error;
}
int km_nv_dfu_read(uint8_t *data,size_t n)
{
    if(!km_nv_dfu_ready()||n!=KDF_MANIFEST)return -EIO;
    ssize_t len=zms_get_data_length(&fs,DFU_META_ID);
    if(len!=(ssize_t)n)return len<0?(int)len:-EINVAL;
    return zms_read(&fs,DFU_META_ID,data,n)==(ssize_t)n?0:-EIO;
}
int km_nv_dfu_write(const uint8_t *data,size_t n)
{
    if(!km_nv_dfu_ready()||n!=KDF_MANIFEST)return -EIO;
    ssize_t rc=zms_write(&fs,DFU_META_ID,data,n);
    if(rc<0)return (int)rc;
    if(rc&&rc!=(ssize_t)n)return -EIO;
    rc=km_nv_dfu_read(verify,n);
    return rc<0?(int)rc:memcmp(data,verify,n)?-EIO:0;
}
/* Separate record, bound to the exact signed manifest; USB marks slot zero. */
#define DFU_BLE_SLOT_ID UINT32_C(0x57444632)
int km_nv_dfu_slot_read(const uint8_t *manifest,uint8_t *slot)
{
    uint8_t record[KDF_MANIFEST+1u];
    if(!km_nv_dfu_ready()||!manifest||!slot)return -EIO;
    if(zms_get_data_length(&fs,DFU_BLE_SLOT_ID)!=(ssize_t)sizeof(record)||
       zms_read(&fs,DFU_BLE_SLOT_ID,record,sizeof(record))!=(ssize_t)sizeof(record)||
       memcmp(record,manifest,KDF_MANIFEST)||record[KDF_MANIFEST]>4u)return -EINVAL;
    *slot=record[KDF_MANIFEST];return 0;
}
int km_nv_dfu_slot_write(const uint8_t *manifest,uint8_t slot)
{
    uint8_t record[KDF_MANIFEST+1u],saved=0xff;
    if(!km_nv_dfu_ready()||!manifest||slot>4u)return -EINVAL;
    memcpy(record,manifest,KDF_MANIFEST);record[KDF_MANIFEST]=slot;
    ssize_t rc=zms_write(&fs,DFU_BLE_SLOT_ID,record,sizeof(record));
    if(rc<0)return (int)rc;
    if(rc&&rc!=(ssize_t)sizeof(record))return -EIO;
    return km_nv_dfu_slot_read(manifest,&saved)||saved!=slot?-EIO:0;
}
#endif

#if NRF54LM20A_RGB_LAB
#define RGB_SETTINGS_ID UINT32_C(0x52474201)
#define RGB_FULL_ID UINT32_C(0x52474202)
#define RGB_FULL_RECORD (5u+FX_SETTINGS_BYTES)
BUILD_ASSERT(RGB_FULL_RECORD+256u<SECTOR_SIZE);
/* Main-loop-only buffers. ZMS CRC plus exact length/version/epoch and codec
 * validation prevent partially applying an invalid record. */
static _Alignas(16) uint8_t rgb_record[RGB_FULL_RECORD],rgb_check[FX_SETTINGS_BYTES];
int km_nv_rgb_full_read(uint8_t *data,size_t n)
{
    if(!data||n!=FX_SETTINGS_BYTES||!rgb_nv_owner)return -EINVAL;
    if(!store.ready||store.blocked)return -EIO;
    ssize_t len=zms_get_data_length(&fs,RGB_FULL_ID);
    if(len!=(ssize_t)sizeof(rgb_record))return len<0?(int)len:-EINVAL;
    if(zms_read(&fs,RGB_FULL_ID,rgb_record,sizeof(rgb_record))!=len)return -EIO;
    if(rgb_record[0]!=2)return -EINVAL;
    if(!rgb_nv_owner->macro_epoch||sys_get_le32(rgb_record+1)!=rgb_nv_owner->macro_epoch)return -ESTALE;
    memcpy(data,rgb_record+5,n);return 0;
}
int km_nv_rgb_full_write(const uint8_t *data,size_t n)
{
    if(!data||n!=FX_SETTINGS_BYTES||!rgb_nv_owner)return -EINVAL;
    if(!km_nv_mt_ready()||dfu_usb_locked())return -EBUSY;
    /* Establish a nonzero durable epoch now, not on first later Macro save. */
    int rc=ensure_epoch(rgb_nv_owner);if(rc)return rc;
    rgb_record[0]=2;sys_put_le32(rgb_nv_owner->macro_epoch,rgb_record+1);memcpy(rgb_record+5,data,n);
    ssize_t len=zms_write(&fs,RGB_FULL_ID,rgb_record,sizeof(rgb_record));
    if(len<0)return (int)len;
    if(len&&len!=(ssize_t)sizeof(rgb_record))return -EIO;
    rc=km_nv_rgb_full_read(rgb_check,n);
    return rc?rc:memcmp(data,rgb_check,n)?-EIO:0;
}
/* Keep each profile below one sector. Existing v27/v28 record remains a
 * read-only migration seed; all v29 records carry the keymap factory epoch. */
#define RGB_PROFILE_ID(p) (UINT32_C(0x52474210)+(p))
#define RGB_SHARED_ID UINT32_C(0x52474213)
static int rgb_v29_read(uint32_t id,uint8_t *data,size_t n)
{
    if(!rgb_nv_owner||!data||n>FX_SETTINGS_BYTES)return -EINVAL;
    if(!store.ready||store.blocked)return -EIO;
    ssize_t len=zms_get_data_length(&fs,id);
    if(len!=(ssize_t)(5u+n))return len<0?(int)len:-EINVAL;
    if(zms_read(&fs,id,rgb_record,(size_t)len)!=len)return -EIO;
    if(rgb_record[0]!=3)return -EINVAL;
    if(!rgb_nv_owner->macro_epoch||sys_get_le32(rgb_record+1)!=rgb_nv_owner->macro_epoch)return -ESTALE;
    memcpy(data,rgb_record+5,n);return 0;
}
static int rgb_v29_write(uint32_t id,const uint8_t *data,size_t n)
{
    if(!rgb_nv_owner||!data||n>FX_SETTINGS_BYTES)return -EINVAL;
    if(!km_nv_mt_ready()||dfu_usb_locked())return -EBUSY;
    int rc=ensure_epoch(rgb_nv_owner);if(rc)return rc;
    rgb_record[0]=3;sys_put_le32(rgb_nv_owner->macro_epoch,rgb_record+1);memcpy(rgb_record+5,data,n);
    ssize_t len=zms_write(&fs,id,rgb_record,n+5u);
    if(len<0)return (int)len;
    if(len&&len!=(ssize_t)(n+5u))return -EIO;
    rc=rgb_v29_read(id,rgb_check,n);
    return rc?rc:memcmp(data,rgb_check,n)?-EIO:0;
}
int km_nv_rgb_profile_read(unsigned int p,uint8_t *data,size_t n)
{
    return p<3u&&n==FX_SETTINGS_BYTES?rgb_v29_read(RGB_PROFILE_ID(p),data,n):-EINVAL;
}
int km_nv_rgb_profile_write(unsigned int p,const uint8_t *data,size_t n)
{
    return p<3u&&n==FX_SETTINGS_BYTES?rgb_v29_write(RGB_PROFILE_ID(p),data,n):-EINVAL;
}
/* Separate versioned records preserve existing RGB/keymap settings. */
int km_nv_lock_read(unsigned int p,uint8_t data[3])
{
    return p<3u?rgb_v29_read(UINT32_C(0x52474214)+p,data,3):-EINVAL;
}
int km_nv_lock_write(unsigned int p,const uint8_t data[3])
{
    return p<3u?rgb_v29_write(UINT32_C(0x52474214)+p,data,3):-EINVAL;
}
int km_nv_rgb_shared_read(uint8_t data[7]){return rgb_v29_read(RGB_SHARED_ID,data,7);}
int km_nv_rgb_shared_write(const uint8_t data[7]){return rgb_v29_write(RGB_SHARED_ID,data,7);}
/* Independent record; keymap factory epoch invalidates previous RGB settings. */
int km_nv_rgb_read(uint8_t data[7])
{
    _Alignas(16) uint8_t record[12];
    if(!store.ready||store.blocked)return -EIO;
    ssize_t n=zms_get_data_length(&fs,RGB_SETTINGS_ID);
    if(n!=(ssize_t)sizeof(record))return n<0?(int)n:-EINVAL;
    if(zms_read(&fs,RGB_SETTINGS_ID,record,sizeof(record))!=n)return -EIO;
    if(record[0]!=1||sys_get_le32(record+1)!=max_epoch)return -ENOENT;
    memcpy(data,record+5,7);return 0;
}
int km_nv_rgb_write(const uint8_t data[7])
{
    _Alignas(16) uint8_t record[12];uint8_t check[7];
    if(!km_nv_mt_ready()||dfu_usb_locked())return -EBUSY;
    record[0]=1;sys_put_le32(max_epoch,record+1);memcpy(record+5,data,7);
    ssize_t n=zms_write(&fs,RGB_SETTINGS_ID,record,sizeof(record));
    if(n<0)return (int)n;
    if(n&&n!=(ssize_t)sizeof(record))return -EIO;
    int rc=km_nv_rgb_read(check);return rc?rc:memcmp(check,data,7)?-EIO:0;
}
#endif

#if defined(NRF54LM20A_WIRELESS_FULL) && defined(CONFIG_SETTINGS_CUSTOM)
#include "bt_settings_shared.h"
#include "bt_settings_record.h"
BUILD_ASSERT(BT_SETTINGS_MAX_BYTES+256u<SECTOR_SIZE);
/* Separate, versioned last-BT-slot record; no modifications to bond data,
 * keymap profiles or the DFU manifest. Zero-based slot (BT1..BT4). */
#define WL_LAST_BT_SLOT_ID UINT32_C(0x574c5301)
int km_nv_bt_slot_read(uint8_t *slot)
{
    uint8_t record[2];
    if(!store.ready||!slot)return -EIO;
    ssize_t n=zms_get_data_length(&fs,WL_LAST_BT_SLOT_ID);
    if(n<0)return (int)n;
    if(n!=(ssize_t)sizeof(record)||
       zms_read(&fs,WL_LAST_BT_SLOT_ID,record,sizeof(record))!=n||
       record[0]!=1u||record[1]>=4u)return -EINVAL;
    *slot=record[1];return 0;
}
int km_nv_bt_slot_write(uint8_t slot)
{
    if(!store.ready||store.blocked||slot>=4u)return -EIO;
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return -EBUSY;
#endif
    uint8_t check=0xff;
    if(!km_nv_bt_slot_read(&check)&&check==slot)return 0;
    uint8_t record[2]={1u,slot};
    ssize_t rc=zms_write(&fs,WL_LAST_BT_SLOT_ID,record,sizeof(record));
    if(rc<0)return (int)rc;
    if(rc&&rc!=(ssize_t)sizeof(record))return -EIO;
    return km_nv_bt_slot_read(&check)||check!=slot?-EIO:0;
}
/* Optional host display metadata, separate from Zephyr bond keys. */
#define WL_BT_HOST_ID UINT32_C(0x574c4801)
int km_nv_bt_host_read(uint8_t slot,uint8_t data[KM_BT_HOST_BYTES])
{
    if(!store.ready||slot<1u||slot>4u||!data)return -EIO;
    uint32_t id=WL_BT_HOST_ID+slot-1u;
    ssize_t n=zms_get_data_length(&fs,id);
    if(n<0)return (int)n;
    if(n!=KM_BT_HOST_BYTES||zms_read(&fs,id,data,KM_BT_HOST_BYTES)!=n)return -EIO;
    return 0;
}
int km_nv_bt_host_write(uint8_t slot,const uint8_t data[KM_BT_HOST_BYTES])
{
    if(!store.ready||store.blocked||slot<1u||slot>4u||!data)return -EIO;
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return -EBUSY;
#endif
    uint8_t check[KM_BT_HOST_BYTES];
    int rc=km_nv_bt_host_read(slot,check);
    if(!rc&&!memcmp(check,data,sizeof(check)))return 0;
    ssize_t n=zms_write(&fs,WL_BT_HOST_ID+slot-1u,data,KM_BT_HOST_BYTES);
    if(n<0)return (int)n;
    if(n&&n!=KM_BT_HOST_BYTES)return -EIO;
    return km_nv_bt_host_read(slot,check)||memcmp(check,data,sizeof(check))?-EIO:0;
}
int km_nv_bt_host_clear(uint8_t slot)
{
    uint8_t blank[KM_BT_HOST_BYTES]={0},check[KM_BT_HOST_BYTES];
    if(km_nv_bt_host_read(slot,check)==-ENOENT)return 0;
    return km_nv_bt_host_write(slot,blank);
}
/* Only the Bluetooth settings backend accesses this unique record ID.
 * Its mutex protects the compound read/modify/write; ZMS serializes individual
 * operations across the different application record IDs. Mount once only. */
int km_nv_bt_blob_read(uint8_t *data,size_t cap)
{
    if(!store.ready||!data)return -EIO;
    ssize_t n=zms_get_data_length(&fs,BT_SETTINGS_RECORD_ID);
    if(n<0)return (int)n;
    if(n<(ssize_t)BT_SETTINGS_HEADER_BYTES||(size_t)n>cap)return -EINVAL;
    ssize_t rc=zms_read(&fs,BT_SETTINGS_RECORD_ID,data,(size_t)n);
    return rc==n?(int)n:rc<0?(int)rc:-EIO;
}
int km_nv_bt_blob_write(const uint8_t *data,size_t n)
{
    if(!store.ready||store.blocked)return -EIO;
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return -EBUSY;
#endif
    if(bt_settings_record_validate(data,n))return -EINVAL;
    ssize_t rc=zms_write(&fs,BT_SETTINGS_RECORD_ID,data,n);
    return rc<0?(int)rc:(rc==0||rc==(ssize_t)n)?0:-EIO;
}
#endif

#include "dfu_usb.h"
#ifdef NRF54LM20A_WIRELESS_DFU
#include "wireless_dfu_nv.h"
#else
#include "keymap_hid_lab.h"
#include "keymap_nv.h"
#define dfu_nv_ready km_nv_dfu_ready
#define dfu_nv_read km_nv_dfu_read
#define dfu_nv_write km_nv_dfu_write
#endif
#include "debug_hid.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#define BLE_DFU 1
#include "wireless_ble.h"
#include "wireless_power.h"
#include "dfu_page_work.h"
#else
#define BLE_DFU 0
#endif
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>
#include <psa/crypto.h>
#include NRF54LM20A_DFU_PUBLIC_KEY_HEADER

BUILD_ASSERT(IS_ENABLED(CONFIG_BOOTLOADER_MCUBOOT));
BUILD_ASSERT(IS_ENABLED(CONFIG_MCUBOOT_BOOTLOADER_MODE_SWAP_USING_OFFSET));
BUILD_ASSERT(DT_SAME_NODE(DT_CHOSEN(zephyr_code_partition),DT_NODELABEL(slot0_partition)));
BUILD_ASSERT(PARTITION_OFFSET(boot_partition)==0 && PARTITION_SIZE(boot_partition)==62u*1024u);
BUILD_ASSERT(PARTITION_OFFSET(slot0_partition)==0x10000u);
BUILD_ASSERT(PARTITION_OFFSET(slot1_partition)==0x102000u);
BUILD_ASSERT(PARTITION_SIZE(slot0_partition)==968u*1024u);
BUILD_ASSERT(PARTITION_SIZE(slot1_partition)==968u*1024u);
BUILD_ASSERT(PARTITION_OFFSET(slot1_partition)+PARTITION_SIZE(slot1_partition)==PARTITION_OFFSET(storage_partition));
BUILD_ASSERT(sizeof(kdf_public_key)==65);
static struct nrf54lm20a_dfu_policy policy;
static const struct flash_area *primary,*secondary;
static uint8_t manifest[KDF_MANIFEST];
static unsigned int manifest_used;
static size_t start_offset,capacity;
static bool ready,confirmed,trial_verified,reboot_pending,session_link;
static uint32_t session_epoch;
static int64_t deadline,reboot_at;
static int init_error;
static psa_key_id_t verify_key;
static uint8_t hash_buf[512];
static uint8_t ble_owner,ble_trial,ble_marked;
static uint32_t ble_owner_epoch;
static bool ble_dispatch;
static bool verified_power_wait;
#define DFU_TRANSFER_TIMEOUT_MS 30000
#define DFU_USB_VERIFIED_TIMEOUT_MS 300000
#define DFU_BLE_VERIFIED_TIMEOUT_MS 600000
bool dfu_ble_keep_radio(void){return ble_owner||ble_trial||ble_marked;}
uint8_t dfu_ble_trial_slot(void){return ble_trial;}
static bool live(void)
{
#if BLE_DFU
    if(ble_owner||ble_dispatch)return ble_owner&&wireless_ble_dfu_link(ble_owner_epoch,ble_owner)&&wireless_power_dfu_allowed();
#endif
    return session_link&&dfu_lab_link_ok(session_epoch);
}
static bool dfu_io_idle(void)
{
#ifdef NRF54LM20A_WIRELESS_DFU
    return true; /* no physical key, macro, LED or LCD work exists */
#else
    return km_lab_dfu_idle();
#endif
}
static struct nrf54lm20a_dfu_gate gate(void)
{
    return (struct nrf54lm20a_dfu_gate){
        .authorized=ready,.power_ok=live(),.io_quiet=dfu_io_idle()&&dfu_lab_keyboard_idle(),
        .storage_ok=dfu_nv_ready(),.current_confirmed=confirmed&&boot_is_img_confirmed(),
        .revert_supported=ready
    };
}
#if BLE_DFU
/* D2/D4 remain synchronous to the existing GATT RPC. Only the real power
 * sampling path is serviced between bounded work units. No recursive BLE
 * dispatch, no stale-sample exemption, and no extension of the App timeout. */
#define BLE_WORK_LIMIT_MS 90000
#define BLE_POWER_SERVICE_MS 50
struct ble_work {
    int64_t started,next_service;
    const char *phase;
    size_t total;
};
static int ble_work_gate(const struct ble_work *w,size_t pos)
{
    int rc=0;const char *reason="ok";
    if(k_uptime_get()-w->started>=BLE_WORK_LIMIT_MS){rc=-ETIMEDOUT;reason="deadline";}
    else if(!ble_owner||!wireless_ble_dfu_link(ble_owner_epoch,ble_owner)){
        rc=-ENOTCONN;reason="link";
    }else if(!wireless_power_dfu_allowed()){
        rc=-EAGAIN;reason="power";wireless_power_dfu_diagnose();
    }else if(!dfu_io_idle()||!dfu_lab_keyboard_idle()||!dfu_nv_ready()||
             !confirmed||!boot_is_img_confirmed()||mcuboot_swap_type()!=BOOT_SWAP_TYPE_NONE){
        rc=-EBUSY;reason="interlock";
    }
    if(rc)nrf54lm20a_usb_debug_printf("[DFU_WORK] %s stop pos=%u reason=%s rc=%d",
        w->phase,(unsigned int)pos,reason,rc);
    return rc;
}
static int ble_work_checkpoint(struct ble_work *w,size_t pos,bool force)
{
    /* Check before refreshing as well: an overlong flash operation or
     * genuinely stale sample must fail closed, not be hidden by a new read. */
    int rc=ble_work_gate(w,pos);if(rc)return rc;
    if(force||k_uptime_get()>=w->next_service){
        k_sleep(K_MSEC(1));
        dfu_lab_power_service();
        w->next_service=k_uptime_get()+BLE_POWER_SERVICE_MS;
        rc=ble_work_gate(w,pos);
    }
    return rc;
}
static int ble_erase_checkpoint(void *ctx,size_t pos)
{
    struct ble_work *w=ctx;
    int rc=ble_work_checkpoint(w,pos,pos==0||pos==w->total);
    if(!rc&&(pos==0||pos==w->total||pos%(64u*1024u)==0))
        nrf54lm20a_usb_debug_printf("[DFU_ERASE] %u/%u elapsed_ms=%u",
            (unsigned int)pos,(unsigned int)w->total,(unsigned int)(k_uptime_get()-w->started));
    return rc;
}
static int ble_erase_page(void *ctx,size_t pos,size_t size)
{
    struct ble_work *w=ctx;
    if(w->total!=secondary->fa_size||pos>w->total||size>w->total-pos||size!=start_offset)
        return -ERANGE;
    int rc=flash_area_erase(secondary,pos,size);
    if(rc)nrf54lm20a_usb_debug_printf("[DFU_ERASE] flash_error offset=%u size=%u rc=%d",
        (unsigned int)pos,(unsigned int)size,rc);
    return rc;
}
static int ble_erase_secondary(void)
{
    struct ble_work w={.started=k_uptime_get(),.phase="ERASE",.total=secondary->fa_size};
    nrf54lm20a_usb_debug_printf("[DFU_ERASE] begin size=%u page=%u",(unsigned int)w.total,(unsigned int)start_offset);
    wireless_power_dfu_diagnose();
    int rc=dfu_erase_pages(w.total,start_offset,ble_erase_checkpoint,ble_erase_page,&w);
    nrf54lm20a_usb_debug_printf("[DFU_ERASE] done rc=%d elapsed_ms=%u",rc,(unsigned int)(k_uptime_get()-w.started));
    return rc;
}
#endif
bool dfu_usb_input_owned(void)
{
    return nrf54lm20a_dfu_input_owned(&policy);
}
bool dfu_usb_locked(void)
{
    return !confirmed||reboot_pending||manifest_used||(policy.initialized&&nrf54lm20a_dfu_busy(&policy));
}
static int crypto_start(void)
{
    psa_status_t s=psa_crypto_init();
    if(s!=PSA_SUCCESS)return -EIO;
    psa_key_attributes_t a=PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&a,PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_lifetime(&a,PSA_KEY_LIFETIME_VOLATILE);
    psa_set_key_algorithm(&a,PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    psa_set_key_type(&a,PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a,256);
    s=psa_import_key(&a,kdf_public_key,sizeof(kdf_public_key),&verify_key);
    psa_reset_key_attributes(&a);return s==PSA_SUCCESS?0:-EIO;
}
static int authenticate(struct nrf54lm20a_dfu_image *i)
{
    int rc=kdf_manifest_parse(manifest,sizeof(manifest),i);if(rc)return rc;
    uint8_t digest[32];size_t n=0;
    if(psa_hash_compute(PSA_ALG_SHA_256,manifest,KDF_HEADER,digest,sizeof(digest),&n)!=PSA_SUCCESS||n!=32)return -EIO;
    return psa_verify_hash(verify_key,PSA_ALG_ECDSA(PSA_ALG_SHA_256),
        digest,n,manifest+KDF_HEADER,KDF_SIGNATURE)==PSA_SUCCESS?0:-EACCES;
}
static int image_version(uint8_t area,uint32_t *version)
{
    struct mcuboot_img_header h;
    int rc=boot_read_bank_header(area,&h,sizeof(h));if(rc)return rc;
    if(h.mcuboot_version!=1||h.h.v1.sem_ver.revision>255||h.h.v1.sem_ver.build_num>255)return -EINVAL;
    *version=((uint32_t)h.h.v1.sem_ver.major<<24)|((uint32_t)h.h.v1.sem_ver.minor<<16)|
        ((uint32_t)h.h.v1.sem_ver.revision<<8)|h.h.v1.sem_ver.build_num;return 0;
}
static int hash_area(const struct flash_area *fa,size_t off,const struct nrf54lm20a_dfu_image *i,bool check_link)
{
    if(off>fa->fa_size||i->size>fa->fa_size-off)return -ERANGE;
    psa_hash_operation_t op=PSA_HASH_OPERATION_INIT;
    psa_status_t s=psa_hash_setup(&op,PSA_ALG_SHA_256);
    uint32_t pos=0;int rc=0;
    if(s!=PSA_SUCCESS)return -EIO;
#if BLE_DFU
    /* Boot-time trial verification passes check_link=false. It must never
     * service hardware here before BLE/power initialization. */
    bool maintain=check_link&&ble_dispatch;
    struct ble_work w={.started=k_uptime_get(),.phase="HASH",.total=i->size};
    if(maintain)nrf54lm20a_usb_debug_printf("[DFU_HASH] begin size=%u",(unsigned int)i->size);
#endif
    while(pos<i->size){
#if BLE_DFU
        if(maintain&&k_uptime_get()>=w.next_service){rc=ble_work_checkpoint(&w,pos,false);if(rc)break;}
#endif
        if(check_link&&!live()){
#if BLE_DFU
            if(maintain)rc=ble_work_gate(&w,pos);
#endif
            if(!rc)rc=-ENOTCONN;
            break;
        }
        size_t n=MIN(sizeof(hash_buf),i->size-pos);
        rc=flash_area_read(fa,off+pos,hash_buf,n);if(rc)break;
        if(psa_hash_update(&op,hash_buf,n)!=PSA_SUCCESS){rc=-EIO;break;}
        pos+=(uint32_t)n;
    }
    uint8_t digest[32];size_t n=0;
    if(!rc&&(psa_hash_finish(&op,digest,sizeof(digest),&n)!=PSA_SUCCESS||n!=32))rc=-EIO;
    (void)psa_hash_abort(&op);
    if(!rc&&memcmp(digest,i->sha256,32))rc=-EBADMSG;
#if BLE_DFU
    if(maintain){
        if(!rc)rc=ble_work_checkpoint(&w,pos,true);
        nrf54lm20a_usb_debug_printf("[DFU_HASH] done rc=%d bytes=%u elapsed_ms=%u",rc,(unsigned int)pos,(unsigned int)(k_uptime_get()-w.started));
    }
#endif
    return rc;
}
void dfu_usb_init(void)
{
    confirmed=boot_is_img_confirmed();
    int rc=flash_area_open(PARTITION_ID(slot0_partition),&primary);
    if(!rc)rc=flash_area_open(PARTITION_ID(slot1_partition),&secondary);
    uint32_t release=0;
    if(!rc)rc=image_version(PARTITION_ID(slot0_partition),&release);
    if(!rc&&release!=NRF54LM20A_DFU_RELEASE)rc=-EINVAL;
    struct flash_pages_info pg0,pg1;
    if(!rc)rc=flash_get_page_info_by_offs(flash_area_get_device(primary),primary->fa_off,&pg0);
    if(!rc)rc=flash_get_page_info_by_offs(flash_area_get_device(secondary),secondary->fa_off,&pg1);
    if(!rc&&(primary->fa_off!=PARTITION_OFFSET(slot0_partition)||
        secondary->fa_off!=PARTITION_OFFSET(slot1_partition)||primary->fa_size!=PARTITION_SIZE(slot0_partition)||
        secondary->fa_size!=PARTITION_SIZE(slot1_partition)||flash_area_get_device(primary)!=flash_area_get_device(secondary)||
        flash_area_align(secondary)!=KDF_CHUNK||pg0.start_offset!=primary->fa_off||pg1.start_offset!=secondary->fa_off||
        pg0.size!=pg1.size||!pg1.size||secondary->fa_size%pg1.size))rc=-EINVAL;
    if(!rc){
        start_offset=pg1.size;
        ssize_t trailer=boot_get_area_trailer_status_offset(PARTITION_ID(slot1_partition));
        if(trailer<=0||(size_t)trailer<=start_offset+KDF_CHUNK||(size_t)trailer>secondary->fa_size)rc=-ERANGE;
        else capacity=MIN(KDF_CAPACITY,((size_t)trailer-start_offset)&~(size_t)(KDF_CHUNK-1u));
    }
    if(!rc)rc=crypto_start();
    if(!rc)rc=nrf54lm20a_dfu_init(&policy,(struct nrf54lm20a_dfu_config){
        KDF_TARGET,release,KDF_MIN_RELEASE,(uint32_t)capacity});
    if(!rc&&!confirmed){
        struct nrf54lm20a_dfu_image expected;
        rc=dfu_nv_read(manifest,sizeof(manifest));
        if(!rc)rc=authenticate(&expected);
        if(!rc&&(expected.release!=release||expected.size>capacity||mcuboot_swap_type()!=BOOT_SWAP_TYPE_REVERT))rc=-EINVAL;
        if(!rc)rc=hash_area(primary,0,&expected,false);
        trial_verified=!rc;
#if BLE_DFU
        if(trial_verified)(void)km_nv_dfu_slot_read(manifest,&ble_trial);
#endif
    }
    init_error=rc;ready=!rc;
    nrf54lm20a_usb_debug_printf("[DFU] INIT rc=%d confirmed=%d trial=%d capacity=%u",rc,(int)confirmed,(int)trial_verified,(unsigned int)capacity);
}
static void abort_before_mark(void)
{
    if(policy.initialized&&nrf54lm20a_dfu_busy(&policy)){
        nrf54lm20a_dfu_cancel(&policy);
        if(policy.state==NRF54LM20A_DFU_ABORT_REQUIRED)
            (void)nrf54lm20a_dfu_cleanup(&policy,true,mcuboot_swap_type()==BOOT_SWAP_TYPE_NONE,true);
    }
    manifest_used=0;ble_owner=0;verified_power_wait=false;
}
void dfu_usb_service(bool link,bool tx_idle,uint32_t epoch)
{
    bool changed=session_epoch!=epoch;
    session_epoch=epoch;session_link=link;
    bool owner_link=link&&!changed;
    bool owner_power=true;
#if BLE_DFU
    if(ble_owner){
        owner_link=wireless_ble_dfu_link(ble_owner_epoch,ble_owner);
        owner_power=wireless_power_dfu_allowed();
    }
#endif
    enum nrf54lm20a_dfu_abort_reason reason=nrf54lm20a_dfu_wait_reason(
        policy.state,manifest_used!=0,ble_owner!=0,owner_link,owner_power,k_uptime_get()>=deadline);
    if(reason!=NRF54LM20A_DFU_KEEP){
        static const char *const names[]={"keep","link","power","deadline"};
        printk("[DFU_SESSION] abort=%s state=%u slot=%u written=%u t=%u\n",
            names[reason],(unsigned int)policy.state,(unsigned int)ble_owner,
            (unsigned int)policy.written,(unsigned int)k_uptime_get());
#if BLE_DFU
        if(reason==NRF54LM20A_DFU_ABORT_POWER)wireless_power_dfu_diagnose();
#endif
        abort_before_mark();
    }
#if BLE_DFU
    if(ble_owner&&policy.state==NRF54LM20A_DFU_VERIFIED){
        bool wait=!owner_power;
        if(wait!=verified_power_wait){
            verified_power_wait=wait;
            printk("[DFU_SESSION] verified power=%s slot=%u t=%u\n",wait?"WAIT":"READY",
                (unsigned int)ble_owner,(unsigned int)k_uptime_get());
            if(wait)wireless_power_dfu_diagnose();
        }
    }else verified_power_wait=false;
#endif
    if(ble_owner&&!live()&&(reboot_pending||policy.state>=NRF54LM20A_DFU_MARKING)){
        /* Leave MCUboot metadata untouched; recover through USB or the same BT slot. */
        printk("[DFU_SESSION] post_mark link/power lost state=%u slot=%u; boot metadata retained\n",
            (unsigned int)policy.state,(unsigned int)ble_owner);
        ble_owner=0;reboot_pending=false;
    }
    if(reboot_pending&&(ble_owner?live():(link&&tx_idle))&&dfu_io_idle()&&k_uptime_get()>=reboot_at){
        int swap=mcuboot_swap_type();
        reboot_pending=false;
        if((!confirmed&&swap==BOOT_SWAP_TYPE_REVERT)||
           (confirmed&&swap==BOOT_SWAP_TYPE_TEST&&dfu_nv_ready()))sys_reboot(SYS_REBOOT_COLD);
        else nrf54lm20a_usb_debug_printf("[DFU] Reboot interlock; inspect boot status");
    }
    /* Never erase, clear pending boot metadata, or silently confirm after marking. */
}
static void reply(uint8_t cmd,int rc,uint8_t out[32])
{
    memset(out,0,32);out[0]='D';out[1]='F';out[2]=1;out[3]=cmd;
    sys_put_le32((uint32_t)rc,out+4);
    out[8]=(uint8_t)policy.state;
    out[9]=(ready?1u:0u)|(confirmed?2u:0u)|(trial_verified?4u:0u)|
        (dfu_nv_ready()?8u:0u)|((dfu_io_idle()&&dfu_lab_keyboard_idle())?16u:0u)|(reboot_pending?32u:0u)|KDF_FLAG_DOWNGRADE;
    out[10]=(uint8_t)manifest_used;
    out[11]=(uint8_t)mcuboot_swap_type();
    sys_put_le32(policy.written,out+12);sys_put_le32(policy.image.size,out+16);
    sys_put_le32(NRF54LM20A_DFU_RELEASE,out+20);sys_put_le32((uint32_t)capacity,out+24);
    sys_put_le32(KDF_TARGET,out+28);
}
static int begin(void)
{
    if(manifest_used!=KDF_MANIFEST||mcuboot_swap_type()!=BOOT_SWAP_TYPE_NONE||
       boot_fetch_active_slot()!=PARTITION_ID(slot0_partition))return -EPERM;
    if(boot_get_image_start_offset(PARTITION_ID(slot1_partition))!=start_offset)return -EINVAL;
    struct nrf54lm20a_dfu_image i;
    int rc=authenticate(&i);if(rc)return rc;
    if(ble_dispatch&&i.release<0x00030027u)return -EPERM; /* older firmware cannot confirm over BLE */
    /* KDF1 authenticates release and counter=release. The fixed compatibility
     * floor allows intentional signed downgrade, never below the DFU baseline. */
    rc=nrf54lm20a_dfu_begin_version_change(&policy,&i,gate(),true);if(rc)return rc;
    nrf54lm20a_usb_debug_printf("[DFU] %s from=%08x to=%08x",
        i.release<policy.cfg.active_release?"DOWNGRADE":"UPGRADE",
        (unsigned int)policy.cfg.active_release,(unsigned int)i.release);
    /* Only the known inactive image slot, never primary/storage/UICR. */
#if BLE_DFU
    if(ble_dispatch)rc=ble_erase_secondary();
    else
#endif
        rc=flash_area_erase(secondary,0,secondary->fa_size);
    if(rc||!live()||!dfu_io_idle()||mcuboot_swap_type()!=BOOT_SWAP_TYPE_NONE){abort_before_mark();return rc?rc:-EIO;}
    manifest_used=0;
    return 0;
}
static int data(const uint8_t *q,size_t len)
{
    if(len<7)return -EINVAL;
    uint32_t off=kdf_le32(q+2);unsigned int n=q[6];
    if(len<7u+n)return -EINVAL;
    int rc;
    if(ble_dispatch){
        if(!n||n>DFU_BLE_MAX_DATA||off!=policy.written||off%KDF_CHUNK||
           off>policy.image.size||n>policy.image.size-off||
           (n%KDF_CHUNK&&n!=policy.image.size-off))return -ERANGE;
        rc=0;
    }else rc=kdf_chunk_check(policy.image.size,policy.written,off,n);
    if(rc)return rc;
    uint32_t token;
    rc=nrf54lm20a_dfu_prepare(&policy,gate(),off,n,&token);if(rc)return rc;
    uint8_t b[DFU_BLE_MAX_DATA],v[DFU_BLE_MAX_DATA];
    size_t padded=ROUND_UP(n,KDF_CHUNK);
    memset(b,flash_area_erased_val(secondary),padded);memcpy(b,q+7,n);
    rc=flash_area_write(secondary,start_offset+off,b,padded);
    if(!rc)rc=flash_area_read(secondary,start_offset+off,v,padded);
    if(!rc&&memcmp(b,v,padded))rc=-EIO;
    return nrf54lm20a_dfu_written(&policy,gate(),token,rc);
}
static int finish(void)
{
    int rc=nrf54lm20a_dfu_finish(&policy,gate());if(rc)return rc;
    struct nrf54lm20a_dfu_image i;
    rc=authenticate(&i);
    if(!rc)rc=hash_area(secondary,start_offset,&i,true);
    uint32_t version=0;
    if(!rc)rc=image_version(PARTITION_ID(slot1_partition),&version);
    if(!rc&&version!=i.release)rc=-EINVAL;
    if(rc){
#if BLE_DFU
        if(ble_dispatch)abort_before_mark();
        else
#endif
            nrf54lm20a_dfu_cancel(&policy);
        return rc;
    }
    rc=nrf54lm20a_dfu_verified(&policy,gate(),&i,true);
#if BLE_DFU
    if(rc&&ble_dispatch)abort_before_mark();
#endif
    return rc;
}
static int test(void)
{
    if(policy.state!=NRF54LM20A_DFU_VERIFIED||mcuboot_swap_type()!=BOOT_SWAP_TYPE_NONE)return -EPERM;
    if(k_uptime_get()>=deadline){
        printk("[DFU_SESSION] mark refused: deadline\n");
        abort_before_mark();return -ETIMEDOUT;
    }
    struct nrf54lm20a_dfu_gate g=gate();
    if(!g.power_ok||!g.io_quiet||!g.storage_ok||!g.current_confirmed)return -EBUSY;
    int rc=dfu_nv_write(manifest,sizeof(manifest));if(rc)return rc;
#if BLE_DFU
    rc=km_nv_dfu_slot_write(manifest,ble_owner);if(rc)return rc;
#endif
    rc=nrf54lm20a_dfu_request_test(&policy,gate());if(rc)return rc;
    rc=boot_request_upgrade(BOOT_UPGRADE_TEST);
    if(!rc&&mcuboot_swap_type()!=BOOT_SWAP_TYPE_TEST)rc=-EIO;
    if(!rc&&ble_owner)ble_marked=ble_owner;
    return nrf54lm20a_dfu_test_marked(&policy,gate(),rc);
}
static int dfu_api(const uint8_t *q,size_t len,uint8_t out[32])
{
    if(!q||!out||len<2||len>(ble_dispatch?DFU_BLE_MAX_DATA+7u:32u)||q[0]!=0xfa||q[1]<KDF_INFO||q[1]>KDF_REBOOT)return -EINVAL;
    uint8_t cmd=q[1];int rc=-EPERM;
    if(cmd==KDF_INFO){reply(cmd,init_error,out);return 1;}
    if(!live()||reboot_pending){reply(cmd,-EBUSY,out);return 1;}
    if(cmd==KDF_REBOOT){
        int swap=mcuboot_swap_type();
        /* A failed/unconfirmed trial may always request a reset to revert.
         * A marked update may reboot only when MCUboot reports TEST. */
        if(dfu_io_idle()&&dfu_lab_keyboard_idle()){
            if(!confirmed&&swap==BOOT_SWAP_TYPE_REVERT)rc=0;
            else if(confirmed&&swap==BOOT_SWAP_TYPE_TEST&&dfu_nv_ready()){
                if(policy.state==NRF54LM20A_DFU_REBOOT_READY)rc=nrf54lm20a_dfu_reboot_check(&policy,gate());
                else if(policy.state==NRF54LM20A_DFU_RECOVERY_REQUIRED)rc=0;
            }
            if(!rc){reboot_pending=true;reboot_at=k_uptime_get()+(ble_dispatch?2500:500);}
        }
    }else if(!ready)rc=init_error?init_error:-ENODEV;
    else if(cmd==KDF_CONFIRM){
        if(!confirmed&&trial_verified&&mcuboot_swap_type()==BOOT_SWAP_TYPE_REVERT&&
           dfu_nv_ready()&&dfu_io_idle()&&dfu_lab_keyboard_idle()){
            rc=boot_write_img_confirmed();
            if(!rc&&!boot_is_img_confirmed())rc=-EIO;
            if(!rc){confirmed=true;trial_verified=false;ble_trial=ble_owner=0;}
        }
    }else if(!confirmed)rc=-EPERM;
    else if(cmd==KDF_ABORT){
        if(policy.state<NRF54LM20A_DFU_MARKING||policy.state==NRF54LM20A_DFU_ABORT_REQUIRED){
            abort_before_mark();rc=policy.state==NRF54LM20A_DFU_IDLE?0:-EBUSY;
        }
    }else if(cmd==KDF_MANIFEST_PART){
        if(policy.state==NRF54LM20A_DFU_IDLE&&mcuboot_swap_type()==BOOT_SWAP_TYPE_NONE&&len>=4&&
           q[2]==manifest_used&&q[3]&&q[3]<=28&&len>=4u+q[3]&&q[3]<=KDF_MANIFEST-manifest_used){
            memcpy(manifest+manifest_used,q+4,q[3]);manifest_used+=q[3];rc=0;
        }
    }else if(cmd==KDF_BEGIN)rc=begin();
    else if(cmd==KDF_DATA)rc=data(q,len);
    else if(cmd==KDF_FINISH)rc=finish();
    else if(cmd==KDF_TEST)rc=test();
    /* Start the user wait only on successful D4. Status reads and refused
     * mark attempts cannot extend the absolute verified deadline. */
    if(policy.state!=NRF54LM20A_DFU_VERIFIED)
        deadline=k_uptime_get()+DFU_TRANSFER_TIMEOUT_MS;
    else if(cmd==KDF_FINISH&&!rc){
        deadline=k_uptime_get()+(ble_owner?DFU_BLE_VERIFIED_TIMEOUT_MS:DFU_USB_VERIFIED_TIMEOUT_MS);
        printk("[DFU_SESSION] verified slot=%u written=%u wait_ms=%u\n",
            (unsigned int)ble_owner,(unsigned int)policy.written,
            (unsigned int)(ble_owner?DFU_BLE_VERIFIED_TIMEOUT_MS:DFU_USB_VERIFIED_TIMEOUT_MS));
    }
    if(rc||(cmd!=KDF_DATA&&cmd!=KDF_MANIFEST_PART))
        nrf54lm20a_usb_debug_printf("[DFU] cmd=%02x rc=%d state=%u written=%u",cmd,rc,(unsigned int)policy.state,(unsigned int)policy.written);
    reply(cmd,rc,out);return 1;
}

int dfu_usb_api(const uint8_t *q,size_t len,uint8_t out[32])
{
    if(q&&out&&len>=2u&&q[0]==0xfa&&ble_owner&&q[1]!=KDF_INFO){
        reply(q[1],-EBUSY,out);return 1;
    }
    return dfu_api(q,len,out);
}
int dfu_ble_api(const uint8_t *q,size_t len,uint8_t out[32],uint32_t epoch,uint8_t slot)
{
#if BLE_DFU
    if(!q||!out||len<2||q[0]!=0xfa||q[1]<KDF_INFO||q[1]>KDF_REBOOT)return -EINVAL;
    if(!wireless_ble_dfu_link(epoch,slot)){reply(q[1],-EACCES,out);return 1;}
    if(q[1]==KDF_INFO){reply(q[1],wireless_power_dfu_allowed()?init_error:-EAGAIN,out);return 1;}
    if(!wireless_power_dfu_allowed()||(ble_owner&&(slot!=ble_owner||epoch!=ble_owner_epoch))||
       (!confirmed&&slot!=ble_trial)||(!ble_owner&&confirmed&&(manifest_used||nrf54lm20a_dfu_busy(&policy))&&!(ble_marked==slot&&q[1]==KDF_REBOOT))){
        reply(q[1],-EBUSY,out);return 1;
    }
    if(!ble_owner){
        if((confirmed&&q[1]!=KDF_MANIFEST_PART&&q[1]!=KDF_ABORT&&!(ble_marked==slot&&q[1]==KDF_REBOOT))||
           (!confirmed&&q[1]!=KDF_CONFIRM&&q[1]!=KDF_REBOOT)){
            reply(q[1],-EPERM,out);return 1;
        }
        ble_owner=slot;ble_owner_epoch=epoch;
    }
    ble_dispatch=true;
    int rc=dfu_api(q,len,out);
    ble_dispatch=false;
    if(!manifest_used&&policy.state==NRF54LM20A_DFU_IDLE&&!reboot_pending)ble_owner=0;
    return rc;
#else
    ARG_UNUSED(q);ARG_UNUSED(len);ARG_UNUSED(out);ARG_UNUSED(epoch);ARG_UNUSED(slot);
    return -ENOTSUP;
#endif
}

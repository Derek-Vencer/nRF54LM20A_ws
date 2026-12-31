/* Dongle-only signed USB HID lab update. All flash work runs in main thread.
 * MCUboot validates both slots; test image requires explicit USB confirmation.
 * No direct boot, UICR, primary writes or keyboard state modification. */
#include "dongle_dfu.h"
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/printk.h>
#include <psa/crypto.h>
#include DONGLE_DFU_PUBLIC_HEADER

BUILD_ASSERT(IS_ENABLED(CONFIG_BOOTLOADER_MCUBOOT));
BUILD_ASSERT(IS_ENABLED(CONFIG_MCUBOOT_BOOTLOADER_MODE_SWAP_USING_OFFSET));
BUILD_ASSERT(PARTITION_OFFSET(boot_partition)==0 && PARTITION_SIZE(boot_partition)==62u*1024u);
BUILD_ASSERT(PARTITION_OFFSET(slot0_partition)==0x10000u);
BUILD_ASSERT(PARTITION_OFFSET(slot1_partition)==0x102000u);
BUILD_ASSERT(PARTITION_SIZE(slot0_partition)==968u*1024u);
BUILD_ASSERT(PARTITION_SIZE(slot1_partition)==968u*1024u);
BUILD_ASSERT(PARTITION_OFFSET(slot1_partition)+PARTITION_SIZE(slot1_partition)==PARTITION_OFFSET(storage_partition));
#define TARGET 0x444c4d32u
#define MANIFEST 116u
#define CHUNK 16u
#define LIMIT (512u*1024u)
enum { INFO, MANIFEST_PART, BEGIN, DATA, FINISH, MARK, ABORT, REBOOT, CONFIRM };
enum { IDLE, COLLECT, WRITING, VERIFIED, MARKED };
static const struct flash_area *secondary;
static uint8_t manifest[MANIFEST], hash_buf[512];
static uint32_t size, written, release, session_epoch, current;
static unsigned used, state;
static size_t start_offset, capacity;
static int init_rc;
static int64_t expires, reboot_at;
static bool reboot_pending;
static psa_key_id_t key;

static void reset_session(void) {
    state=IDLE;used=0;size=0;written=0;release=0;
    memset(manifest,0,sizeof(manifest));
}
static int running_version(uint32_t *v) {
    struct mcuboot_img_header h;
    int rc=boot_read_bank_header(PARTITION_ID(slot0_partition),&h,sizeof(h));
    if(rc)return rc;
    if(h.mcuboot_version!=1||h.h.v1.sem_ver.revision>255||h.h.v1.sem_ver.build_num>255)return -EINVAL;
    *v=((uint32_t)h.h.v1.sem_ver.major<<24)|((uint32_t)h.h.v1.sem_ver.minor<<16)|
       ((uint32_t)h.h.v1.sem_ver.revision<<8)|h.h.v1.sem_ver.build_num;
    return 0;
}
void dongle_dfu_init(void) {
    struct flash_pages_info pg;
    int rc=running_version(&current);
    if(!rc&&current!=DONGLE_DFU_RELEASE)rc=-EINVAL;
    if(!rc)rc=flash_area_open(PARTITION_ID(slot1_partition),&secondary);
    if(!rc)rc=flash_get_page_info_by_offs(flash_area_get_device(secondary),secondary->fa_off,&pg);
    if(!rc&&(secondary->fa_off!=PARTITION_OFFSET(slot1_partition)||
        secondary->fa_size!=PARTITION_SIZE(slot1_partition)||flash_area_align(secondary)!=CHUNK||
        pg.start_offset!=secondary->fa_off||!pg.size||secondary->fa_size%pg.size))rc=-EINVAL;
    if(!rc){
        start_offset=pg.size;
        ssize_t trailer=boot_get_area_trailer_status_offset(PARTITION_ID(slot1_partition));
        if(trailer<=0||(size_t)trailer>secondary->fa_size||(size_t)trailer<=start_offset+CHUNK)rc=-ERANGE;
        else capacity=MIN(LIMIT,((size_t)trailer-start_offset)&~(size_t)(CHUNK-1u));
    }
    if(!rc&&psa_crypto_init()!=PSA_SUCCESS)rc=-EIO;
    if(!rc){
        psa_key_attributes_t a=PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_usage_flags(&a,PSA_KEY_USAGE_VERIFY_HASH);
        psa_set_key_lifetime(&a,PSA_KEY_LIFETIME_VOLATILE);
        psa_set_key_algorithm(&a,PSA_ALG_ECDSA(PSA_ALG_SHA_256));
        psa_set_key_type(&a,PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
        psa_set_key_bits(&a,256);
        if(psa_import_key(&a,kdf_public_key,sizeof(kdf_public_key),&key)!=PSA_SUCCESS)rc=-EIO;
        psa_reset_key_attributes(&a);
    }
    init_rc=rc;
    printk("[DDFU] init rc=%d release=%08x capacity=%u confirmed=%d\n",rc,current,(unsigned)capacity,boot_is_img_confirmed());
}
bool dongle_dfu_locked(void) {return state!=IDLE||reboot_pending;}
void dongle_dfu_tick(bool online,bool tx_idle,uint32_t epoch) {
    if(state!=IDLE&&state!=MARKED&&(!online||epoch!=session_epoch||k_uptime_get()>=expires))reset_session();
    if(reboot_pending&&tx_idle&&k_uptime_get()>=reboot_at)sys_reboot(SYS_REBOOT_COLD);
}
bool dongle_dfu_request(const uint8_t *q) {return !memcmp(q,"DDQ1",4)&&q[4]<=CONFIRM;}
static bool zeros(const uint8_t *q,unsigned off) {
    for(unsigned i=off;i<32;i++)if(q[i])return false;
    return true;
}
static int check_manifest(void) {
    if(memcmp(manifest,"DDF1",4)||sys_get_le32(manifest+4)!=TARGET)return -EINVAL;
    size=sys_get_le32(manifest+8);release=sys_get_le32(manifest+12);
    if(size<32||size>capacity||release<=current||sys_get_le32(manifest+16)!=release)return -EINVAL;
    uint8_t digest[32];size_t got=0;
    if(psa_hash_compute(PSA_ALG_SHA_256,manifest,52,digest,sizeof(digest),&got)!=PSA_SUCCESS||got!=32)return -EIO;
    return psa_verify_hash(key,PSA_ALG_ECDSA(PSA_ALG_SHA_256),digest,32,manifest+52,64)==PSA_SUCCESS?0:-EACCES;
}
static int verify_image(void) {
    uint8_t h[32],digest[32];
    int rc=flash_area_read(secondary,start_offset,h,sizeof(h));
    if(rc)return rc;
    uint32_t ver=((uint32_t)h[20]<<24)|((uint32_t)h[21]<<16)|((uint32_t)sys_get_le16(h+22)<<8)|sys_get_le32(h+24);
    if(sys_get_le32(h)!=0x96f3b83du||sys_get_le16(h+8)<32||sys_get_le16(h+22)>255||
       sys_get_le32(h+24)>255||ver!=release)return -EINVAL;
    psa_hash_operation_t op=PSA_HASH_OPERATION_INIT;
    if(psa_hash_setup(&op,PSA_ALG_SHA_256)!=PSA_SUCCESS)return -EIO;
    for(uint32_t pos=0;pos<size;){
        size_t n=MIN(sizeof(hash_buf),size-pos);
        rc=flash_area_read(secondary,start_offset+pos,hash_buf,n);
        if(rc||psa_hash_update(&op,hash_buf,n)!=PSA_SUCCESS){if(!rc)rc=-EIO;break;}
        pos+=(uint32_t)n;
    }
    size_t got=0;
    if(!rc&&(psa_hash_finish(&op,digest,sizeof(digest),&got)!=PSA_SUCCESS||got!=32))rc=-EIO;
    (void)psa_hash_abort(&op);
    if(!rc&&memcmp(digest,manifest+20,32))rc=-EBADMSG;
    return rc;
}
static int command(const uint8_t *q,bool active,uint32_t epoch) {
    unsigned cmd=q[4];uint32_t off=sys_get_le32(q+5);unsigned n=q[9];
    if(cmd==INFO)return zeros(q,5)?init_rc:-EINVAL;
    if(init_rc)return init_rc;
    if(active||reboot_pending)return -EBUSY;
    if(cmd==CONFIRM){
        if(!zeros(q,9)||off!=current||boot_is_img_confirmed()||mcuboot_swap_type()!=BOOT_SWAP_TYPE_REVERT)return -EPERM;
        int rc=boot_write_img_confirmed();
        return rc?rc:boot_is_img_confirmed()?0:-EIO;
    }
    if(cmd==REBOOT){
        if(!zeros(q,5))return -EINVAL;
        int swap=mcuboot_swap_type();
        if(swap!=BOOT_SWAP_TYPE_TEST&&swap!=BOOT_SWAP_TYPE_REVERT)return -EPERM;
        reboot_pending=true;reboot_at=k_uptime_get()+1000;return 0;
    }
    if(!boot_is_img_confirmed()||mcuboot_swap_type()!=BOOT_SWAP_TYPE_NONE)return -EPERM;
    if(cmd==ABORT){if(!zeros(q,5))return -EINVAL;reset_session();return 0;}
    if(cmd==MANIFEST_PART){
        if(n==0||n>22||off>MANIFEST||n>MANIFEST-off||!zeros(q,10+n))return -EINVAL;
        if(state==IDLE&&off==0){state=COLLECT;session_epoch=epoch;}
        if(state!=COLLECT||off!=used||epoch!=session_epoch)return -EPERM;
        memcpy(manifest+used,q+10,n);used+=n;return 0;
    }
    if(epoch!=session_epoch)return -ENOTCONN;
    if(cmd==BEGIN){
        if(!zeros(q,5)||state!=COLLECT||used!=MANIFEST)return -EINVAL;
        int rc=check_manifest();
        if(!rc&&boot_get_image_start_offset(PARTITION_ID(slot1_partition))!=start_offset)rc=-EINVAL;
        if(!rc)rc=flash_area_erase(secondary,0,secondary->fa_size);
        if(rc){reset_session();return rc;}
        state=WRITING;return 0;
    }
    if(cmd==DATA){
        if(state!=WRITING||off!=written||off%CHUNK||!n||n>CHUNK||
            n>size-written||(n!=CHUNK&&n!=size-written)||!zeros(q,10+n))return -EINVAL;
        uint8_t b[CHUNK],v[CHUNK];memset(b,flash_area_erased_val(secondary),sizeof(b));memcpy(b,q+10,n);
        int rc=flash_area_write(secondary,start_offset+off,b,sizeof(b));
        if(!rc)rc=flash_area_read(secondary,start_offset+off,v,sizeof(v));
        if(!rc&&memcmp(b,v,sizeof(b)))rc=-EIO;
        if(rc){reset_session();return rc;}written+=n;return 0;
    }
    if(!zeros(q,5))return -EINVAL;
    if(cmd==FINISH){
        if(state!=WRITING||written!=size)return -EINVAL;
        int rc=verify_image();if(rc){reset_session();return rc;}state=VERIFIED;return 0;
    }
    if(cmd==MARK){
        if(state!=VERIFIED)return -EPERM;
        int rc=boot_request_upgrade(BOOT_UPGRADE_TEST);
        if(!rc&&mcuboot_swap_type()!=BOOT_SWAP_TYPE_TEST)rc=-EIO;
        /* Do not erase or clear a partially marked trailer. */
        state=MARKED;return rc;
    }
    return -ENOTSUP;
}
void dongle_dfu_handle(const uint8_t *q,uint8_t *r,bool active,uint32_t epoch) {
    int rc=command(q,active,epoch);
    if(!rc&&state!=IDLE&&state!=MARKED)expires=k_uptime_get()+30000;
    memset(r,0,32);memcpy(r,"DDR1",4);r[4]=q[4];r[5]=state;
    r[6]=boot_is_img_confirmed()?1:0;r[7]=(uint8_t)mcuboot_swap_type();
    sys_put_le32((uint32_t)rc,r+8);sys_put_le32(current,r+12);
    sys_put_le32((uint32_t)capacity,r+16);sys_put_le32(written,r+20);
    sys_put_le32(TARGET,r+24);sys_put_le32(release,r+28);
}

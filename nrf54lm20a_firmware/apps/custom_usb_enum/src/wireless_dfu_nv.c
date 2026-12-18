/* Dedicated ZMS owner for the Wireless DFU trial manifest only.
 * No wired profile/keymap records, no application-initiated formatting. */
#include "wireless_dfu_nv.h"
#include "dfu_package.h"
#include "debug_hid.h"
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/sys/util.h>
#define SECTOR_SIZE 4096u
#define DFU_META_ID UINT32_C(0x57444631)
BUILD_ASSERT(PARTITION_OFFSET(storage_partition)==0x1f4000u);
BUILD_ASSERT(PARTITION_SIZE(storage_partition)==36u*1024u);
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMS_DATA_CRC));
BUILD_ASSERT(!IS_ENABLED(CONFIG_SOC_FLASH_NRF_RRAM_UICR));
static struct zms_fs fs;
static bool storage_ready;
void wireless_dfu_nv_init(void)
{
    fs.flash_device=PARTITION_DEVICE(storage_partition);
    fs.offset=PARTITION_OFFSET(storage_partition);
    fs.sector_size=SECTOR_SIZE;
    fs.sector_count=PARTITION_SIZE(storage_partition)/SECTOR_SIZE;
    int rc=-ENODEV;
    if(device_is_ready(fs.flash_device)){
        const struct flash_parameters *p=flash_get_parameters(fs.flash_device);
        rc=(p&&p->write_block_size==16u)?zms_mount(&fs):-EINVAL;
    }
    storage_ready=!rc;
    nrf54lm20a_usb_debug_printf("[WIRELESS_DFU_NV] INIT rc=%d ready=%d",rc,(int)storage_ready);
}
bool dfu_nv_ready(void){return storage_ready;}
int dfu_nv_read(uint8_t *data,size_t n)
{
    if(!storage_ready||!data||n!=KDF_MANIFEST)return -EIO;
    ssize_t len=zms_get_data_length(&fs,DFU_META_ID);
    if(len!=(ssize_t)n)return len<0?(int)len:-EINVAL;
    return zms_read(&fs,DFU_META_ID,data,n)==(ssize_t)n?0:-EIO;
}
int dfu_nv_write(const uint8_t *data,size_t n)
{
    if(!storage_ready||!data||n!=KDF_MANIFEST)return -EIO;
    ssize_t rc=zms_write(&fs,DFU_META_ID,data,n);
    if(rc<0 || (rc && rc!=(ssize_t)n)) {storage_ready=false;return rc<0?(int)rc:-EIO;}
    _Alignas(16) uint8_t verify[KDF_MANIFEST];
    int read_rc=dfu_nv_read(verify,n);
    if(read_rc||memcmp(data,verify,n)){storage_ready=false;return read_rc?read_rc:-EIO;}
    return 0;
}

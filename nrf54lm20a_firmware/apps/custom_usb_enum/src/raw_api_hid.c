#include "raw_api_hid.h"
#ifdef NRF54LM20A_WIRELESS_DFU
#include "dfu_usb.h"
#define RAW_API_SIZE 32u
#else
#include "raw_api.h"
#include "keymap_hid_lab.h"
#endif
#include "debug_hid.h"
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
#include "wireless_power.h"
#endif
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/drivers/usb/udc.h>

#define NODE DT_NODELABEL(hid_raw_api)
BUILD_ASSERT(DT_PROP(NODE,in_report_size)==RAW_API_SIZE);
BUILD_ASSERT(DT_PROP(NODE,out_report_size)==RAW_API_SIZE);
static const struct device *const dev_api=DEVICE_DT_GET(NODE);
static const uint8_t descriptor[]={
    0x06,0x60,0xff,0x09,0x61,0xa1,0x01,
    0x15,0x00,0x26,0xff,0x00,0x75,0x08,
    0x95,0x20,0x09,0x62,0x81,0x02,
    0x95,0x20,0x09,0x63,0x91,0x02,0xc0
};
#define RX_DEPTH 8u
struct request {uint32_t generation;uint8_t len,bytes[RAW_API_SIZE];};
static struct request rx[RX_DEPTH];
static unsigned int head,count;
static uint32_t generation;
static bool ready;
static struct k_spinlock lock;
static atomic_t busy, fault, received, dropped, accepted, rejected, sent, completed, retry;
UDC_STATIC_BUF_DEFINE(tx, RAW_API_SIZE);
static uint8_t pending[RAW_API_SIZE];
static uint32_t pending_generation;
static bool pending_valid,pending_factory; /* main loop owns these, not USB callbacks */
static uint32_t snapshot(bool *is_ready)
{
    k_spinlock_key_t key=k_spin_lock(&lock);
    uint32_t g=generation;*is_ready=ready;
    k_spin_unlock(&lock,key);return g;
}
void raw_api_hid_invalidate(void)
{
    k_spinlock_key_t key=k_spin_lock(&lock);
    ++generation;head=count=0;
    k_spin_unlock(&lock,key);
}
static void iface(const struct device *d,bool active)
{
    ARG_UNUSED(d);
    k_spinlock_key_t key=k_spin_lock(&lock);
    ++generation;head=count=0;ready=active;
    k_spin_unlock(&lock,key);
    /* An old TX buffer remains owned until its completion callback. */
}
static int enqueue(uint16_t len,const uint8_t *buf)
{
    if(!buf||len<2||len>RAW_API_SIZE){atomic_inc(&dropped);return -EINVAL;}
    k_spinlock_key_t key=k_spin_lock(&lock);
    if(!ready||count==RX_DEPTH||atomic_get(&fault)){
        k_spin_unlock(&lock,key);atomic_inc(&dropped);return -EBUSY;
    }
    struct request *r=&rx[(head+count)%RX_DEPTH];
    r->generation=generation;r->len=(uint8_t)len;
    memset(r->bytes,0,sizeof(r->bytes));memcpy(r->bytes,buf,len);
    ++count;atomic_inc(&received);
    k_spin_unlock(&lock,key);return 0;
}
static bool pop(struct request *r)
{
    k_spinlock_key_t key=k_spin_lock(&lock);
    bool have=ready&&count;
    if(have){*r=rx[head];head=(head+1u)%RX_DEPTH;--count;}
    k_spin_unlock(&lock,key);return have;
}
static int get_report(const struct device *d,uint8_t type,uint8_t id,uint16_t len,uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(id||!buf||type!=HID_REPORT_TYPE_INPUT)return -ENOTSUP;
    unsigned int n=MIN(len,RAW_API_SIZE);
    memset(buf,0,n);return (int)n; /* No stale reply via control pipe. */
}
static int set_report(const struct device *d,uint8_t type,uint8_t id,uint16_t len,const uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(id||type!=HID_REPORT_TYPE_OUTPUT)return -ENOTSUP;
    return enqueue(len,buf);
}
static void output(const struct device *d,uint16_t len,const uint8_t *const buf)
{
    ARG_UNUSED(d);
    (void)enqueue(len,buf);
}
static void done(const struct device *d,const uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(buf!=tx||!atomic_cas(&busy,1,0)){atomic_set(&fault,1);return;}
    atomic_inc(&completed);
}
static const struct hid_device_ops ops={
    .iface_ready=iface,.get_report=get_report,.set_report=set_report,
    .output_report=output,.input_report_done=done
};
int raw_api_hid_register(void)
{
    if(!device_is_ready(dev_api))return -ENODEV;
    return hid_device_register(dev_api,descriptor,sizeof(descriptor),&ops);
}
void raw_api_hid_service(bool active)
{
    bool rdy;
    uint32_t g=snapshot(&rdy);
    if(pending_valid&&(!active||!rdy||g!=pending_generation)){
        if(pending_factory)printk("[FACTORY] TX_DROP link/epoch changed\n");
        pending_valid=false;pending_factory=false;
    }
    if(!active||!rdy||atomic_get(&fault))return;
    /* Process a bounded number per main loop; retain FIFO ordering.
     * No profile/keymap mutations in USB callbacks. */
    for(unsigned int i=0;i<2&&!pending_valid;++i){
        struct request r;
        if(!pop(&r))break;
        if(r.generation!=snapshot(&rdy)||!rdy)continue;
        int rc;
        /* Read-only explicit SKU/capability marker. Independent of cached USB strings. */
        if(r.bytes[0]==0xfa && r.bytes[1]==0x02){
            memset(pending,0,sizeof(pending));
            memcpy(pending,"CAP\x01",4);
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
            pending[4]=1;
#endif
            pending[5]=NRF54LM20A_KEYMAP_HID;
            pending[6]=NRF54LM20A_RGB_LAB;
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
            pending[7]=1; /* independent power telemetry, PWR01 */
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
            pending[8]=1; /* BT1..BT4/RF remap support */
#endif
            rc=1;
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        }else if(r.bytes[0]==0xfa && r.bytes[1]==POWER_TELEMETRY_CMD){
            rc=1;
            for(unsigned int j=2;j<r.len;++j)if(r.bytes[j]!=0){rc=-EINVAL;break;}
            if(rc==1)wireless_power_telemetry_read(pending);
#endif
        }else {
#ifdef NRF54LM20A_WIRELESS_DFU
        if(r.bytes[0]==0xfa && r.bytes[1]==0x01){
            memset(pending,0,sizeof(pending));
            static const char fw[]="FW " NRF54LM20A_FW_VERSION;
            BUILD_ASSERT(sizeof(fw)<=RAW_API_SIZE);
            memcpy(pending,fw,sizeof(fw)-1u);
            rc=1;
        }else rc=dfu_usb_api(r.bytes,r.len,pending);
#else
        rc=km_lab_api(r.bytes,r.len,pending);
#endif
        }
        if(rc<0){
            atomic_inc(&rejected);
            nrf54lm20a_usb_debug_printf("[API] reject cmd=%02x rc=%d",r.bytes[1],rc);
        }else{
            atomic_inc(&accepted);
            if(rc==1){
                pending_valid=true;pending_generation=r.generation;
                pending_factory=r.bytes[0]==0xfa&&r.bytes[1]==0x03;
            }
        }
    }
    if(!pending_valid||!atomic_cas(&busy,0,1))return;
    if(snapshot(&rdy)!=pending_generation||!rdy){
        if(pending_factory)printk("[FACTORY] TX_DROP generation changed\n");
        atomic_clear(&busy);pending_valid=false;pending_factory=false;return;
    }
    memcpy(tx,pending,RAW_API_SIZE);
    int rc=hid_device_submit_report(dev_api,RAW_API_SIZE,tx);
    if(rc){atomic_clear(&busy);atomic_inc(&retry);return;}
    if(pending_factory)printk("[FACTORY] TX_SUBMIT_OK\n");
    pending_valid=false;pending_factory=false;atomic_inc(&sent);
}
void raw_api_hid_status(void)
{
    nrf54lm20a_usb_debug_printf("[API] rx=%u ok=%u reject=%u drop=%u tx=%u cb=%u retry=%u fault=%d",
        (unsigned int)atomic_get(&received),(unsigned int)atomic_get(&accepted),
        (unsigned int)atomic_get(&rejected),(unsigned int)atomic_get(&dropped),
        (unsigned int)atomic_get(&sent),(unsigned int)atomic_get(&completed),
        (unsigned int)atomic_get(&retry),(int)atomic_get(&fault));
}

bool raw_api_hid_tx_idle(void)
{
    return !pending_valid&&!atomic_get(&busy)&&!atomic_get(&fault);
}

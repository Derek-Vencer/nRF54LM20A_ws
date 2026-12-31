#include "raw_api_hid.h"
#ifdef NRF54LM20A_RF_PTX_LAB
#include "rf_ptx_lab.h"
#endif
#ifdef NRF54LM20A_WIRELESS_DFU
#include "dfu_usb.h"
#define RAW_API_SIZE 32u
#else
#include "raw_api.h"
#include "keymap_hid_lab.h"
#endif
#include "debug_hid.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include "wireless_ble.h"
#endif
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
#include "wireless_power.h"
#endif
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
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
static atomic_t fr_rx,fr_queue,fr_drop,fr_run,fr_reply,fr_submit,fr_done,fr_inflight,fr_rc,fr_tx_rc,fr_lost,fr_op,fr_result;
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
#ifdef NRF54LM20A_RF_PTX_LAB
    rf_ptx_link(false);
#endif
    k_spinlock_key_t key=k_spin_lock(&lock);
    ++generation;head=count=0;
    k_spin_unlock(&lock,key);
}
static void iface(const struct device *d,bool active)
{
    ARG_UNUSED(d);
#ifdef NRF54LM20A_RF_PTX_LAB
    if(!active)rf_ptx_link(false);
#endif
    k_spinlock_key_t key=k_spin_lock(&lock);
    ++generation;head=count=0;ready=active;
    k_spin_unlock(&lock,key);
    /* An old TX buffer remains owned until its completion callback. */
}
/* Keep ordinary power samples out of the factory diagnostic counters. */
static bool is_factory_request(const uint8_t *q,size_t len)
{
    if(!q||len<2u||len>RAW_API_SIZE||q[0]!=0xfau||q[1]!=3u)return false;
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
    if(power_telemetry_request(q,len))return false;
#endif
    return true;
}
static int enqueue(uint16_t len,const uint8_t *buf)
{
    bool factory=is_factory_request(buf,len);
    if(factory)atomic_inc(&fr_rx);
    if(!buf||len<2||len>RAW_API_SIZE){atomic_inc(&dropped);if(factory)atomic_inc(&fr_drop);return -EINVAL;}
    k_spinlock_key_t key=k_spin_lock(&lock);
    if(!ready||count==RX_DEPTH||atomic_get(&fault)){
        k_spin_unlock(&lock,key);atomic_inc(&dropped);if(factory)atomic_inc(&fr_drop);return -EBUSY;
    }
    struct request *r=&rx[(head+count)%RX_DEPTH];
    r->generation=generation;r->len=(uint8_t)len;
    memset(r->bytes,0,sizeof(r->bytes));memcpy(r->bytes,buf,len);
    ++count;atomic_inc(&received);if(factory)atomic_inc(&fr_queue);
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
    if(buf!=tx||!atomic_get(&busy)){atomic_set(&fault,1);return;}
    if(atomic_set(&fr_inflight,0))atomic_inc(&fr_done);
    if(!atomic_cas(&busy,1,0)){atomic_set(&fault,1);return;}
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
int raw_api_transport_dispatch(const uint8_t *q,size_t len,uint8_t out[RAW_API_SIZE],bool ble)
{
#ifdef NRF54LM20A_RF_PTX_LAB
    if(q&&out&&len==RAW_API_SIZE&&(!memcmp(q,"RPT1",4)||!memcmp(q,"RPT2",4)))
        return ble ? -ENOTSUP : rf_ptx_api(q,out);
#endif
    if(!q||!out||len<2||len>RAW_API_SIZE||q[0]!=0xfau)return -EINVAL;
    if(ble&&q[1]>=0xd1u&&q[1]<=0xd8u)return -ENOTSUP;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(q[1]==4u)return wireless_ble_bond_status(out);
    if(q[1]==5u||q[1]==6u)return wireless_ble_host_api(q,len,out,ble);
#endif
    int rc;
        /* Read-only explicit SKU/capability marker. Independent of cached USB strings. */
        if(q[0]==0xfa && q[1]==0x02){
            memset(out,0,RAW_API_SIZE);
            memcpy(out,"CAP\x01",4);
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
            out[4]=1;
#endif
            out[5]=NRF54LM20A_KEYMAP_HID;
            out[6]=NRF54LM20A_RGB_LAB;
            out[11]=NRF54LM20A_KEYMAP_HID; /* FA71 read-only batch */
#if NRF54LM20A_KEYMAP_STORAGE && !defined(NRF54LM20A_WIRELESS_DFU)
            out[12]=1; /* FA72 occupied slot bitmap */
#endif
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
            out[7]=1; /* independent power telemetry, PWR01 */
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
            out[8]=1; /* BT1..BT4/RF remap support */
            out[10]=1; /* BLE configuration transport and bond status */
            out[13]=1; /* FA05/06 paired host metadata */
#endif
#if NRF54LM20A_KEYMAP_STORAGE && !defined(NRF54LM20A_WIRELESS_DFU)
            out[9]=1; /* read-only FA 03 NV 00 preflight */
#endif
            rc=1;
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        }else if(power_telemetry_request(q,len)){
            wireless_power_telemetry_read(out);
            rc=1;
#endif
        }else {
#ifdef NRF54LM20A_WIRELESS_DFU
        if(q[0]==0xfa && q[1]==0x01){
            memset(out,0,RAW_API_SIZE);
            static const char fw[]="FW " NRF54LM20A_FW_VERSION;
            BUILD_ASSERT(sizeof(fw)<=RAW_API_SIZE);
            memcpy(out,fw,sizeof(fw)-1u);
            rc=1;
        }else rc=dfu_usb_api(q,len,out);
#else
        rc=km_lab_api(q,len,out);
#endif
        }
    return rc;
}
void raw_api_hid_service(bool active)
{
    bool rdy;
    uint32_t g=snapshot(&rdy);
    if(pending_valid&&(!active||!rdy||g!=pending_generation)){
        if(pending_factory){atomic_inc(&fr_lost);printk("[FACTORY] TX_DROP link/epoch changed\n");}
        pending_valid=false;pending_factory=false;
    }
    if(!active||!rdy||atomic_get(&fault)){
#ifdef NRF54LM20A_RF_PTX_LAB
        rf_ptx_link(false);
#endif
        return;
    }
    /* Process a bounded number per main loop; retain FIFO ordering.
     * No profile/keymap mutations in USB callbacks. */
    for(unsigned int i=0;i<2&&!pending_valid;++i){
        struct request r;
        if(!pop(&r))break;
        if(r.generation!=snapshot(&rdy)||!rdy)continue;
        bool factory=is_factory_request(r.bytes,r.len);
        if(factory){atomic_inc(&fr_run);atomic_set(&fr_op,r.bytes[4]);}
        int rc;
        rc=raw_api_transport_dispatch(r.bytes,r.len,pending,false);
        if(factory)atomic_set(&fr_rc,rc);
        if(rc<0){
            atomic_inc(&rejected);
            nrf54lm20a_usb_debug_printf("[API] reject cmd=%02x rc=%d",r.bytes[1],rc);
        }else{
            atomic_inc(&accepted);
            if(rc==1){
                pending_valid=true;pending_generation=r.generation;
                pending_factory=factory;
                if(factory){atomic_inc(&fr_reply);atomic_set(&fr_result,(int32_t)sys_get_le32(&pending[16]));}
            }
        }
    }
    if(!pending_valid||!atomic_cas(&busy,0,1))return;
    if(snapshot(&rdy)!=pending_generation||!rdy){
        if(pending_factory){atomic_inc(&fr_lost);printk("[FACTORY] TX_DROP generation changed\n");}
        atomic_clear(&busy);pending_valid=false;pending_factory=false;return;
    }
    memcpy(tx,pending,RAW_API_SIZE);
    atomic_set(&fr_inflight,pending_factory);
    int rc=hid_device_submit_report(dev_api,RAW_API_SIZE,tx);
    if(pending_factory)atomic_set(&fr_tx_rc,rc);
    if(rc){atomic_clear(&fr_inflight);atomic_clear(&busy);atomic_inc(&retry);return;}
    if(pending_factory){atomic_inc(&fr_submit);printk("[FACTORY] TX_SUBMIT_OK\n");}
    pending_valid=false;pending_factory=false;atomic_inc(&sent);
}
void raw_api_hid_status(void)
{
    printk("[RAW_API] rx=%u ok=%u reject=%u drop=%u tx=%u cb=%u retry=%u fault=%d\n",
        (unsigned int)atomic_get(&received),(unsigned int)atomic_get(&accepted),
        (unsigned int)atomic_get(&rejected),(unsigned int)atomic_get(&dropped),
        (unsigned int)atomic_get(&sent),(unsigned int)atomic_get(&completed),
        (unsigned int)atomic_get(&retry),(int)atomic_get(&fault));
    {
        printk("[FACTORY_STAT] rx=%d queue=%d drop=%d run=%d reply=%d rc=%d\n",
            (int)atomic_get(&fr_rx),(int)atomic_get(&fr_queue),(int)atomic_get(&fr_drop),
            (int)atomic_get(&fr_run),(int)atomic_get(&fr_reply),(int)atomic_get(&fr_rc));
        printk("[FACTORY_TX] submit=%d done=%d lost=%d rc=%d busy=%d op=%d result=%d\n",
            (int)atomic_get(&fr_submit),(int)atomic_get(&fr_done),(int)atomic_get(&fr_lost),
            (int)atomic_get(&fr_tx_rc),(int)atomic_get(&busy),(int)atomic_get(&fr_op),(int)atomic_get(&fr_result));
    }
}

bool raw_api_hid_tx_idle(void)
{
    return !pending_valid&&!atomic_get(&busy)&&!atomic_get(&fault);
}

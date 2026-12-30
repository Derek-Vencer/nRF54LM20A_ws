/* Provisional Dongle PCBA diagnostic: vendor HID only, no keyboard reports.
 * Explicit host-started bounded PRX window, fixed unauthenticated lab pipe.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>
#if defined(CONFIG_ESB)
#include <esb.h>
#endif
#include "rf_frame.h"
#include "rf_status.h"
#if defined(CONFIG_CORTEX_M_SYSTICK)
#if defined(CONFIG_ESB) || defined(CONFIG_NRF_GRTC_TIMER) || defined(CONFIG_NRF_GRTC_START_SYSCOUNTER)
#error "SysTick diagnostic must be USB only, without GRTC driver"
#endif
#define DONGLE_VERSION "v0.1.3"
#define DONGLE_BCD 0x0103
#define TIMER_NAME "SysTick"
#else
#if !defined(CONFIG_NRF_GRTC_TIMER_SOURCE_LFLPRC)
#error "Dongle GRTC diagnosis requires LFLPRC clock source"
#endif
#define DONGLE_VERSION "v0.1.2"
#define DONGLE_BCD 0x0102
#define TIMER_NAME "GRTC/LFLPRC"
#endif
volatile uint32_t dongle_boot_stage;
#define WINDOW_MS 30000
#define LAB_CHANNEL 40u
USBD_DEVICE_DEFINE(dongle, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), 0x195d, 0x9001);
USBD_DESC_LANG_DEFINE(lang);
USBD_DESC_MANUFACTURER_DEFINE(mfr, "nRF54LM20A");
USBD_DESC_PRODUCT_DEFINE(product, "nRF54LM20A RF Dongle " DONGLE_VERSION);
USBD_CONFIGURATION_DEFINE(fs, 0, 50, NULL);
static const struct device *const hid = DEVICE_DT_GET_ONE(zephyr_hid_device);
static const uint8_t desc[] = {
    0x06,0x61,0xff,0x09,0x71,0xa1,0x01,
    0x15,0x00,0x26,0xff,0x00,0x75,0x08,0x95,0x20,
    0x09,0x72,0x81,0x02,0x09,0x73,0x91,0x02,0xc0
};
UDC_STATIC_BUF_DEFINE(tx, RF_STATUS_SIZE);
static atomic_t ready, epoch, busy, fault, enabled, configuration;
static struct k_spinlock lock;
static int queued = -1;
static atomic_val_t queued_epoch;
static bool active;
static int64_t deadline;
static struct rf_status status = {.channel=RF_STATUS_CH_UNKNOWN,.rx_age_ms=RF_STATUS_AGE_UNKNOWN};
#if defined(CONFIG_ESB)
static struct nrf54lm20a_rf_tracker tracker;
#endif

static void iface(const struct device *d, bool on) {
    ARG_UNUSED(d);
    atomic_set(&ready,on); atomic_inc(&epoch); printk("[USB] HID ready=%d\n",on);
}
static void done(const struct device *d, const uint8_t *const p) {
    ARG_UNUSED(d);
    if(p!=tx || !atomic_cas(&busy,1,0)){atomic_set(&fault,1);atomic_inc(&epoch);}
}
static int enqueue(uint16_t len,const uint8_t *p) {
    if(!p || len!=32 || memcmp(p,"RFQ1",4) || p[4]>2) return -EINVAL;
    for(unsigned i=5;i<32;i++) if(p[i]) return -EINVAL;
    k_spinlock_key_t key=k_spin_lock(&lock);
    int rc=-EBUSY;
    if(atomic_get(&ready)&&!atomic_get(&fault)&&queued<0){
        queued=p[4];queued_epoch=atomic_get(&epoch);rc=0;
    }
    k_spin_unlock(&lock,key);return rc;
}
static int set_report(const struct device *d,uint8_t type,uint8_t id,uint16_t len,const uint8_t *const p) {
    ARG_UNUSED(d);
    return id||type!=HID_REPORT_TYPE_OUTPUT?-ENOTSUP:enqueue(len,p);
}
static void output(const struct device *d,uint16_t len,const uint8_t *const p) {
    ARG_UNUSED(d);(void)enqueue(len,p);
}
static int get_report(const struct device *d,uint8_t type,uint8_t id,uint16_t len,uint8_t *const p) {
    ARG_UNUSED(d);
    if(id||!p||type!=HID_REPORT_TYPE_INPUT)return -ENOTSUP;
    unsigned n=MIN(len,RF_STATUS_SIZE);memset(p,0,n);return n;
}
static const struct hid_device_ops ops={.iface_ready=iface,.get_report=get_report,
    .set_report=set_report,.output_report=output,.input_report_done=done};
static void usb_msg(struct usbd_context *const ctx,const struct usbd_msg *const msg) {
    int rc=0;
    switch(msg->type){
    case USBD_MSG_VBUS_READY:
        atomic_inc(&epoch);printk("[USB] VBUS_READY\n");
        if(!atomic_get(&fault)&&!atomic_get(&enabled)){
            rc=usbd_enable(ctx);
            if(!rc||rc==-EALREADY){atomic_set(&enabled,1);rc=0;printk("[USB] enabled; awaiting host reset\n");}
        }
        break;
    case USBD_MSG_VBUS_REMOVED:
        atomic_clear(&ready);atomic_clear(&configuration);atomic_inc(&epoch);
        printk("[USB] VBUS_REMOVED\n");
        if(atomic_cas(&enabled,1,0)){rc=usbd_disable(ctx);if(rc==-EALREADY)rc=0;}
        break;
    case USBD_MSG_CONFIGURATION:
        atomic_set(&configuration,msg->status);atomic_inc(&epoch);
        printk("[USB] CONFIGURATION=%d speed=%s\n",msg->status,usbd_bus_speed(ctx)==USBD_SPEED_HS?"HS":"FS");break;
    case USBD_MSG_RESET:
        atomic_clear(&configuration);atomic_inc(&epoch);printk("[USB] RESET\n");break;
    case USBD_MSG_SUSPEND:
    case USBD_MSG_RESUME:
        atomic_inc(&epoch);printk("[USB] %s\n",msg->type==USBD_MSG_SUSPEND?"SUSPEND":"RESUME");break;
    case USBD_MSG_UDC_ERROR: case USBD_MSG_STACK_ERROR:
        atomic_set(&fault,1);atomic_inc(&epoch);
        printk("[USB] ERROR type=%d status=%d\n",(int)msg->type,msg->status);break;
    default:break;
    }
    if(rc){atomic_set(&fault,1);atomic_inc(&epoch);printk("[USB] VBUS operation rc=%d\n",rc);}
}
#define CHECK_STEP(expr) do { int result=(expr); printk("[USB] " #expr " => %d\n",result); if(result)return result; } while(0)
static int usb_start(void) {
    const struct device *udc=DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0));
    printk("[USB] UDC ready=%d HID ready=%d\n",device_is_ready(udc),device_is_ready(hid));
    if(!device_is_ready(udc)||!device_is_ready(hid))return -ENODEV;
    CHECK_STEP(hid_device_register(hid,desc,sizeof(desc),&ops));
    CHECK_STEP(usbd_add_descriptor(&dongle,&lang));
    CHECK_STEP(usbd_add_descriptor(&dongle,&mfr));
    CHECK_STEP(usbd_add_descriptor(&dongle,&product));
    CHECK_STEP(usbd_device_set_code_triple(&dongle,USBD_SPEED_FS,0,0,0));
    CHECK_STEP(usbd_device_set_bcd_device(&dongle,DONGLE_BCD));
    CHECK_STEP(usbd_add_configuration(&dongle,USBD_SPEED_FS,&fs));
    CHECK_STEP(usbd_register_class(&dongle,"hid_0",USBD_SPEED_FS,1));
    usbd_self_powered(&dongle,false);
    CHECK_STEP(usbd_msg_register_cb(&dongle,usb_msg));
    CHECK_STEP(usbd_init(&dongle));
    printk("[USB] detect_vbus=%d\n",usbd_can_detect_vbus(&dongle));
    if(!usbd_can_detect_vbus(&dongle))return -ENOTSUP;
    printk("[USB] init complete; waiting for VBUS_READY (may already be queued)\n");
    return 0;
}
#if defined(CONFIG_ESB)
static void event(const struct esb_evt *e){ARG_UNUSED(e);}
static void stop(void) {
    if(active){(void)esb_stop_rx();esb_disable();active=false;
        printk("[RF] STOP rx=%u\n",(unsigned)status.rx);}
    status.flags &= ~(RF_STATUS_ACTIVE|RF_STATUS_RSSI_VALID);
    status.rssi_dbm=0;status.rx_age_ms=RF_STATUS_AGE_UNKNOWN;
}
static int start(void) {
    if(active)return -EBUSY;
    status=(struct rf_status){.channel=RF_STATUS_CH_UNKNOWN,.rx_age_ms=RF_STATUS_AGE_UNKNOWN};
    tracker=(struct nrf54lm20a_rf_tracker){0};
    const uint8_t base[]={0xd3,0x91,0x5a,0xb6},prefix[]={0xc7};
    struct esb_config cfg=ESB_DEFAULT_CONFIG;
    cfg.mode=ESB_MODE_PRX;cfg.protocol=ESB_PROTOCOL_ESB_DPL;
    cfg.bitrate=ESB_BITRATE_2MBPS;cfg.crc=ESB_CRC_16BIT;
    cfg.tx_output_power=0;cfg.selective_auto_ack=false;cfg.event_handler=event;
    int rc=esb_init(&cfg);
    if(rc)return rc;
    rc=esb_set_address_length(5);
    if(!rc)rc=esb_set_base_address_0(base);
    if(!rc)rc=esb_set_prefixes(prefix,1);
    if(!rc)rc=esb_set_rf_channel(LAB_CHANNEL);
    if(!rc)rc=esb_start_rx();
    if(rc){esb_disable();return rc;}
    active=true;deadline=k_uptime_get()+WINDOW_MS;
    status.flags=RF_STATUS_CHANNEL_VALID|RF_STATUS_ACTIVE|RF_STATUS_COUNTERS_VALID;
    status.channel=LAB_CHANNEL;status.phy_mbps=2;
    printk("[RF] START channel=40 frequency=2440 MHz duration=30s unauthenticated\n");
    return 0;
}
static void receive(void) {
    for(unsigned i=0;i<CONFIG_ESB_RX_FIFO_SIZE;i++){
        struct esb_payload p;struct nrf54lm20a_rf_frame f;
        int rc=esb_read_rx_payload(&p);
        if(rc)return;
        if(p.pipe||nrf54lm20a_rf_decode(p.data,p.length,&f))continue;
        bool zero=true;
        for(unsigned j=0;j<sizeof(f.report);j++)if(f.report[j])zero=false;
        if(!zero)continue;
        uint16_t missing;
        enum nrf54lm20a_rf_order o=nrf54lm20a_rf_track(&tracker,f.seq,&missing);
        if(o==NRF54LM20A_RF_DUP||o==NRF54LM20A_RF_OLD)continue;
        status.rx++;
        /* ESB raw RSSI convention is not validated on this silicon.
         * Leave RSSI unknown until calibrated; no assumed sign or units. */
        
    }
}
#else
static void stop(void){}
static int start(void){return -ENOTSUP;}
static void receive(void){}
#endif
static bool online(void){
    return atomic_get(&enabled)&&atomic_get(&configuration)&&atomic_get(&ready)&&!atomic_get(&fault)&&!usbd_is_suspended(&dongle);
}
int main(void) {
    dongle_boot_stage=0xd0610001u;
    printk("[DONGLE] " DONGLE_VERSION " 195D:9001 vendor diagnostic only; timer=" TIMER_NAME "; RF enabled=%d\n",IS_ENABLED(CONFIG_ESB));
    dongle_boot_stage=0xd0610002u;
    int rc=nrf54lm20a_rf_selftest();printk("[RF_FRAME_SELFTEST] rc=%d\n",rc);if(rc)return rc;
    dongle_boot_stage=0xd0610003u;
    rc=usb_start();if(rc){dongle_boot_stage=0xd06100ffu;printk("[USB] init rc=%d\n",rc);return rc;}
    dongle_boot_stage=0xd0610004u;
    atomic_val_t seen=atomic_get(&epoch); int64_t next_log=k_uptime_get()+3000;
    for(;;){
        atomic_val_t now=atomic_get(&epoch);
        if(now!=seen||!online()||(active&&k_uptime_get()>=deadline)){stop();seen=now;}
        if(active)receive();
        int cmd=-1;atomic_val_t generation=0;
        if(!atomic_get(&busy)){
            k_spinlock_key_t key=k_spin_lock(&lock);
            cmd=queued;generation=queued_epoch;queued=-1;
            k_spin_unlock(&lock,key);
        }
        if(cmd>=0 && online() && generation==atomic_get(&epoch)){
            rc=cmd==1?start():0;if(cmd==2)stop();
            if(rc||!rf_status_encode(&status,tx)){
                memset(tx,0,32);memcpy(tx,"RFE1",4);rf_status_put32(tx+4,(uint32_t)(rc?rc:-EIO));
            }
            if(online()&&generation==atomic_get(&epoch)&&atomic_cas(&busy,0,1)){
                if(hid_device_submit_report(hid,32,tx))atomic_clear(&busy);
            }
        }
        if(k_uptime_get()>=next_log){printk("[USB] state enabled=%d configured=%d hid=%d fault=%d\n",(int)atomic_get(&enabled),(int)atomic_get(&configuration),(int)atomic_get(&ready),(int)atomic_get(&fault));next_log=k_uptime_get()+3000;}
        k_sleep(K_MSEC(1));
    }
}

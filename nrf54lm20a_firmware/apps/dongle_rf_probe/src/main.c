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
#if defined(CONFIG_CORTEX_M_SYSTICK) || defined(DONGLE_TEST3_VARIANT)
#include <zephyr/drivers/hwinfo.h>
#if defined(DONGLE_TEST3_VARIANT)
#include <zephyr/init.h>
#endif
#if defined(DONGLE_TEST2_BYPASS) || defined(DONGLE_TEST3_BYPASS)
#include <zephyr/arch/arm/misc.h>
#endif
#endif
#if defined(CONFIG_ESB)
#include <esb.h>
#endif
#include "rf_frame.h"
#include "rf_status.h"
#ifdef DONGLE_DFU_VARIANT
#include "dongle_dfu.h"
#endif
#ifdef DONGLE_TEST5_VARIANT
#include "rf_lab_v2.h"
#ifdef DONGLE_TEST6_VARIANT
#include "rf_lab_perf.h"
#endif
#endif
#if defined(DONGLE_TEST3_VARIANT)
#if !defined(CONFIG_NRF_GRTC_TIMER) || !defined(CONFIG_NRF_GRTC_START_SYSCOUNTER) || defined(CONFIG_CORTEX_M_SYSTICK)
#error "Test3/Test4 require native GRTC"
#endif
#if defined(DONGLE_TEST4_VARIANT)
#if !defined(CONFIG_ESB) || !defined(CONFIG_ESB_CLOCK_INIT) || defined(CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK)
#error "Test4 requires ESB and normal idle"
#endif
#if defined(DONGLE_TEST6_VARIANT)
#define DIAG_TEST_NUMBER 6u
#elif defined(DONGLE_TEST5_VARIANT)
#define DIAG_TEST_NUMBER 5u
#else
#define DIAG_TEST_NUMBER 4u
#endif
#elif defined(CONFIG_ESB)
#error "Test3 RF must be off"
#else
#define DIAG_TEST_NUMBER 3u
#endif
#if defined(DONGLE_TEST3_BYPASS)
#if !defined(CONFIG_DONGLE_TEST3_IDLE_BYPASS) || !defined(CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK) || !defined(CONFIG_NRF_GRTC_TIMER_SOURCE_SYSTEM_LFCLK)
#error "Test3 Fix1 requires SYSTEM_LFCLK and ARM idle bypass"
#endif
#elif defined(CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK)
#error "Test3 control must retain normal WFI/WFE"
#endif
#define DONGLE_VERSION "v0.1.4"
#define DONGLE_BCD 0x0104
#ifdef DONGLE_TEST5_VARIANT
#undef DONGLE_VERSION
#undef DONGLE_BCD
#define DONGLE_VERSION "v0.1.5"
#define DONGLE_BCD 0x0105
#endif
#ifdef DONGLE_TEST6_VARIANT
#undef DONGLE_VERSION
#undef DONGLE_BCD
#define DONGLE_VERSION "v0.1.6"
#define DONGLE_BCD 0x0106
#ifdef DONGLE_DFU_VARIANT
#undef DONGLE_VERSION
#undef DONGLE_BCD
#define DONGLE_VERSION DONGLE_DFU_VERSION
#define DONGLE_BCD 0x0107
#endif
#endif
#if defined(CONFIG_NRF_GRTC_TIMER_SOURCE_LFXO)
#define TIMER_NAME "GRTC/LFXO"
#elif defined(CONFIG_NRF_GRTC_TIMER_SOURCE_SYSTEM_LFCLK)
#if defined(DONGLE_TEST3_RC)
#if !defined(CONFIG_CLOCK_CONTROL_NRF_K32SRC_RC) || defined(CONFIG_CLOCK_CONTROL_NRF_K32SRC_XTAL)
#error "Test3 Fix2/Fix3 require system LFCLK RC provider"
#endif
#define TIMER_NAME "GRTC/SYSTEM_LFCLK/RC"
#else
#define TIMER_NAME "GRTC/SYSTEM_LFCLK"
#endif
#else
#error "Invalid Test3 GRTC clock source"
#endif
#elif defined(CONFIG_CORTEX_M_SYSTICK)
#if defined(CONFIG_ESB) || defined(CONFIG_NRF_GRTC_TIMER) || defined(CONFIG_NRF_GRTC_START_SYSCOUNTER)
#error "SysTick diagnostic must be USB only, without GRTC driver"
#endif
#if !defined(CONFIG_HWINFO)
#error "v0.1.4 Test1 requires CONFIG_HWINFO"
#endif
#define DONGLE_VERSION "v0.1.4"
#define DONGLE_BCD 0x0104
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
#if defined(DONGLE_TEST3_VARIANT)
/* RAM-only boot phase breadcrumbs; no timer, logging or peripheral access.
 * Actual ordering relative to the GRTC driver is determined by the ELF. */
volatile uint32_t dongle_grtc_boot_stage;
static int dongle_grtc_early(void)
{
    dongle_grtc_boot_stage=0xd0630001u;
    return 0;
}
SYS_INIT(dongle_grtc_early, EARLY, 0);
static int dongle_grtc_pre1(void)
{
    dongle_grtc_boot_stage=0xd0630002u;
    return 0;
}
SYS_INIT(dongle_grtc_pre1, PRE_KERNEL_1, 0);
static int dongle_grtc_pre2(void)
{
    dongle_grtc_boot_stage=0xd0630003u;
    return 0;
}
SYS_INIT(dongle_grtc_pre2, PRE_KERNEL_2, 99);
#endif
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
#if defined(CONFIG_CORTEX_M_SYSTICK) || defined(DONGLE_TEST3_VARIANT)
/* Per-boot diagnostics only; no retained RAM or flash writes. USB reset is
 * distinct from MCU reset. Uptime is relative to kernel start, not plug-in. */
atomic_t dongle_usb_enable_stage; /* 0=not attempted, 1=in enable, 2=returned */
static atomic_t diag_vbus_ready, diag_vbus_removed, diag_enable_enter;
static atomic_t diag_enable_return, diag_enable_skip, diag_usb_reset;
static atomic_t diag_config, diag_deconfig, diag_hid_on, diag_hid_off;
static atomic_t diag_suspend, diag_resume, diag_stack_error;
#define DCOUNT(c) ((void)atomic_inc(&diag_##c))
#define DTRACE(fmt, ...) printk("[USB_DIAG] t=%u " fmt "\n", \
    (unsigned)k_uptime_get_32(), ##__VA_ARGS__)
#define DSTAGE(n) ((void)atomic_set(&dongle_usb_enable_stage, (n)))
#define DGET(c) ((int)atomic_get(&diag_##c))
#define DIAG_PERIOD_MS 1000
#if defined(DONGLE_TEST2_VARIANT) || defined(DONGLE_TEST3_VARIANT)
static uint32_t diag_reset_raw, diag_reset_mask;
static int diag_reset_rc, diag_reset_mask_rc;
#endif
#if defined(DONGLE_TEST2_BYPASS) || defined(DONGLE_TEST3_BYPASS)
#if !defined(CONFIG_ARM_ON_ENTER_CPU_IDLE_HOOK)
#error "Diagnostic idle bypass requires the ARM CPU Idle Hook"
#endif
/* Single, lock-free counter for debugger inspection; may wrap. This hook runs
 * with interrupts potentially masked, so do not log, sleep, lock, or change IRQs. */
uint32_t dongle_idle_bypass_count;
_Static_assert(__atomic_always_lock_free(sizeof(uint32_t), 0), "Diagnostic hook needs lock-free atomic counter");
bool z_arm_on_enter_cpu_idle(void)
{
    (void)__atomic_fetch_add(&dongle_idle_bypass_count, 1u, __ATOMIC_RELAXED);
    return false; /* Zephyr ARM Idle Hook: skip WFI/WFE, preserve IRQ restore. */
}
#endif
#if defined(DONGLE_TEST2_VARIANT)
#if defined(DONGLE_TEST2_BYPASS)
#define TEST2_MODE "WFI_BYPASS"
#define TEST2_BYPASS_COUNT() __atomic_load_n(&dongle_idle_bypass_count, __ATOMIC_RELAXED)
#else
#define TEST2_MODE "WFI_CONTROL"
#define TEST2_BYPASS_COUNT() 0u
#endif
#endif
#if defined(DONGLE_TEST3_VARIANT)
#if defined(DONGLE_TEST3_BYPASS)
#define TEST3_MODE "WFI_WFE_BYPASS"
#define TEST3_BYPASS_COUNT() __atomic_load_n(&dongle_idle_bypass_count, __ATOMIC_RELAXED)
#else
#define TEST3_MODE "NORMAL"
#define TEST3_BYPASS_COUNT() 0u
#endif
#endif
static void reset_diagnostics(void)
{
    uint32_t cause=0, supported=0;
    int rc=hwinfo_get_reset_cause(&cause);
    int src=hwinfo_get_supported_reset_cause(&supported);
#if defined(DONGLE_TEST2_VARIANT) || defined(DONGLE_TEST3_VARIANT)
    diag_reset_raw=cause;diag_reset_mask=supported;diag_reset_rc=rc;diag_reset_mask_rc=src;
#endif
    printk("[MCU_RESET] t=%u read_rc=%d raw=0x%08x supported_rc=%d mask=0x%08x\n",
           (unsigned)k_uptime_get_32(),rc,(unsigned)cause,src,(unsigned)supported);
    if (!rc && !src) {
        uint32_t c=cause & supported;
        printk("[MCU_RESET] PIN=%u SOFTWARE=%u BROWNOUT=%u POR=%u WATCHDOG=%u DEBUG=%u LOCKUP=%u LOW_POWER_WAKE=%u\n",
               (unsigned)!!(c&RESET_PIN),(unsigned)!!(c&RESET_SOFTWARE),
               (unsigned)!!(c&RESET_BROWNOUT),(unsigned)!!(c&RESET_POR),
               (unsigned)!!(c&RESET_WATCHDOG),(unsigned)!!(c&RESET_DEBUG),
               (unsigned)!!(c&RESET_CPU_LOCKUP),(unsigned)!!(c&RESET_LOW_POWER_WAKE));
    }
    /* Reset causes can be sticky. Clear only after a successful read so the
     * next boot can be distinguished; report unsupported/failed clear. */
    if (!rc) {
        int crc=hwinfo_clear_reset_cause();
        printk("[MCU_RESET] clear_rc=%d (status only, no reset requested)\n",crc);
    }
}
static void diag_snapshot(void)
{
#if defined(DONGLE_TEST2_VARIANT)
    DTRACE("ALIVE test=2 mode=%s idle_bypass_count=%u",TEST2_MODE,(unsigned)TEST2_BYPASS_COUNT());
#elif defined(DONGLE_TEST3_VARIANT)
    DTRACE("ALIVE test=%u timer=%s idle=%s idle_bypass_count=%u cycles=%u",DIAG_TEST_NUMBER,TIMER_NAME,TEST3_MODE,(unsigned)TEST3_BYPASS_COUNT(),(unsigned)k_cycle_get_32());
#endif
#if defined(DONGLE_TEST2_VARIANT) || defined(DONGLE_TEST3_VARIANT)
    DTRACE("BOOT_RESET read_rc=%d raw=0x%08x supported_rc=%d mask=0x%08x",diag_reset_rc,(unsigned)diag_reset_raw,diag_reset_mask_rc,(unsigned)diag_reset_mask);
#endif
    DTRACE("COUNTERS vbus_ready=%d vbus_removed=%d enable_enter=%d enable_return=%d enable_skip=%d enable_stage=%d",
           DGET(vbus_ready),DGET(vbus_removed),DGET(enable_enter),DGET(enable_return),
           DGET(enable_skip),(int)atomic_get(&dongle_usb_enable_stage));
    DTRACE("EVENTS usb_reset=%d cfg=%d deconfig=%d hid_on=%d hid_off=%d suspend=%d resume=%d stack_error=%d",
           DGET(usb_reset),DGET(config),DGET(deconfig),DGET(hid_on),
           DGET(hid_off),DGET(suspend),DGET(resume),DGET(stack_error));
}
#else
#define DCOUNT(c) ((void)0)
#define DTRACE(...) ((void)0)
#define DSTAGE(n) ((void)0)
#define DIAG_PERIOD_MS 3000
static inline void reset_diagnostics(void) {}
static inline void diag_snapshot(void) {}
#endif
static struct k_spinlock lock;
static int queued = -1;
#ifdef DONGLE_TEST5_VARIANT
static uint8_t queued_request[32];
static struct rf_lab_cfg rx_cfg={40,2,0,0};
static bool v2_run;
static uint8_t rx_bitmap[RF_LAB_BITMAP_BYTES];
static uint32_t rx_dup,rx_invalid,rx_range;
#ifdef DONGLE_TEST6_VARIANT
static struct rf_perf_rssi rx_rssi;
static uint32_t rx_started_ms,rx_elapsed_ms;
#endif
#endif
static atomic_val_t queued_epoch;
static bool active;
static int64_t deadline;
static struct rf_status status = {.channel=RF_STATUS_CH_UNKNOWN,.rx_age_ms=RF_STATUS_AGE_UNKNOWN};
#if defined(CONFIG_ESB)
static struct nrf54lm20a_rf_tracker tracker;
#endif

static void iface(const struct device *d, bool on) {
    ARG_UNUSED(d);
    atomic_set(&ready,on); atomic_inc(&epoch);
    if(on){DCOUNT(hid_on);}else{DCOUNT(hid_off);}
    DTRACE("HID_READY on=%d",on);
    printk("[USB] HID ready=%d\n",on);
}
static void done(const struct device *d, const uint8_t *const p) {
    ARG_UNUSED(d);
    if(p!=tx || !atomic_cas(&busy,1,0)){atomic_set(&fault,1);atomic_inc(&epoch);}
}
static int enqueue(uint16_t len,const uint8_t *p) {
    if(!p||len!=32) return -EINVAL;
#ifdef DONGLE_DFU_VARIANT
    if(dongle_dfu_request(p)){} else
#endif
#ifdef DONGLE_TEST5_VARIANT
    if(!memcmp(p,"RFQ2",4)){
        #ifdef DONGLE_TEST6_VARIANT
        if(!rf_perf_request_valid(p,false))return -EINVAL;
#else
        if(!rf_lab_request_valid(p,false))return -EINVAL;
#endif
    } else
#endif
    {if(memcmp(p,"RFQ1",4)||p[4]>2)return -EINVAL;
     for(unsigned i=5;i<32;i++)if(p[i])return -EINVAL;}
    k_spinlock_key_t key=k_spin_lock(&lock);
    int rc=-EBUSY;
    if(atomic_get(&ready)&&!atomic_get(&fault)&&queued<0){
        queued=p[4];queued_epoch=atomic_get(&epoch);rc=0;
#ifdef DONGLE_TEST5_VARIANT
        memcpy(queued_request,p,32);
#endif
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
        atomic_inc(&epoch);DCOUNT(vbus_ready);
        DTRACE("VBUS_READY enabled=%d fault=%d",(int)atomic_get(&enabled),(int)atomic_get(&fault));
        printk("[USB] VBUS_READY\n");
        if(!atomic_get(&fault)&&!atomic_get(&enabled)){
            DCOUNT(enable_enter);DSTAGE(1);DTRACE("ENABLE_ENTER");
            rc=usbd_enable(ctx);
            DCOUNT(enable_return);DSTAGE(2);DTRACE("ENABLE_RETURN raw_rc=%d",rc);
            if(!rc||rc==-EALREADY){atomic_set(&enabled,1);rc=0;printk("[USB] enabled; awaiting host reset\n");}
        }else{
            DCOUNT(enable_skip);DTRACE("ENABLE_SKIP enabled=%d fault=%d",(int)atomic_get(&enabled),(int)atomic_get(&fault));
        }
        break;
    case USBD_MSG_VBUS_REMOVED:
        atomic_clear(&ready);atomic_clear(&configuration);atomic_inc(&epoch);
        DCOUNT(vbus_removed);DTRACE("VBUS_REMOVED enabled=%d",(int)atomic_get(&enabled));
        printk("[USB] VBUS_REMOVED\n");
        if(atomic_cas(&enabled,1,0)){rc=usbd_disable(ctx);if(rc==-EALREADY)rc=0;}
        break;
    case USBD_MSG_CONFIGURATION:
        atomic_set(&configuration,msg->status);atomic_inc(&epoch);
        if(msg->status>0){DCOUNT(config);}else{DCOUNT(deconfig);}
        DTRACE("CONFIGURATION status=%d speed=%s",msg->status,usbd_bus_speed(ctx)==USBD_SPEED_HS?"HS":"FS");
        printk("[USB] CONFIGURATION=%d speed=%s\n",msg->status,usbd_bus_speed(ctx)==USBD_SPEED_HS?"HS":"FS");break;
    case USBD_MSG_RESET:
        atomic_clear(&configuration);atomic_inc(&epoch);DCOUNT(usb_reset);
        DTRACE("HOST_USB_RESET speed=%s",usbd_bus_speed(ctx)==USBD_SPEED_HS?"HS":"FS");
        printk("[USB] RESET\n");break;
    case USBD_MSG_SUSPEND:
    case USBD_MSG_RESUME:
        atomic_inc(&epoch);
        if(msg->type==USBD_MSG_SUSPEND){DCOUNT(suspend);}else{DCOUNT(resume);}
        DTRACE("%s",msg->type==USBD_MSG_SUSPEND?"SUSPEND":"RESUME");
        printk("[USB] %s\n",msg->type==USBD_MSG_SUSPEND?"SUSPEND":"RESUME");break;
    case USBD_MSG_UDC_ERROR: case USBD_MSG_STACK_ERROR:
        atomic_set(&fault,1);atomic_inc(&epoch);
        DCOUNT(stack_error);DTRACE("STACK_ERROR type=%d status=%d",(int)msg->type,msg->status);
        printk("[USB] ERROR type=%d status=%d\n",(int)msg->type,msg->status);break;
    default:break;
    }
    if(rc){atomic_set(&fault,1);atomic_inc(&epoch);printk("[USB] VBUS operation rc=%d\n",rc);}
}
#define CHECK_STEP(expr) do { DTRACE("INIT_ENTER %s",#expr); int result=(expr); DTRACE("INIT_RETURN %s rc=%d",#expr,result); printk("[USB] " #expr " => %d\n",result); if(result)return result; } while(0)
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
#if defined(DONGLE_TEST4_VARIANT)
volatile uint32_t dongle_rf_stage; /* 1=init entered, 2=init returned, 3=address configured, 4=RX started, 5=stopped, FF=failed */
volatile int32_t dongle_rf_last_rc;
#endif
static void stop(void) {
    if(active){(void)esb_stop_rx();esb_disable();active=false;
#ifdef DONGLE_TEST6_VARIANT
        rx_elapsed_ms=k_uptime_get_32()-rx_started_ms;
        if(v2_run)printk("[RF_RSSI_RAW] n=%u min=%d max=%d sum=%d squares=%u elapsed_ms=%u\n",
            (unsigned)rx_rssi.n,(int)rx_rssi.min,(int)rx_rssi.max,(int)rx_rssi.sum,
            (unsigned)rx_rssi.squares,(unsigned)rx_elapsed_ms);
#endif
#if defined(DONGLE_TEST4_VARIANT)
        dongle_rf_stage=5u;
#endif
        printk("[RF] STOP rx=%u\n",(unsigned)status.rx);
#ifdef DONGLE_TEST5_VARIANT
        if(v2_run)printk("[RF_V2_FINAL] rx=%u dup=%u invalid=%u range=%u\n",(unsigned)status.rx,(unsigned)rx_dup,(unsigned)rx_invalid,(unsigned)rx_range);
#endif
    }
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
#ifdef DONGLE_TEST5_VARIANT
    if(v2_run){cfg.bitrate=rx_cfg.phy==1?ESB_BITRATE_1MBPS:ESB_BITRATE_2MBPS;
        cfg.selective_auto_ack=true;}
    memset(rx_bitmap,0,sizeof(rx_bitmap));rx_dup=rx_invalid=rx_range=0;
#ifdef DONGLE_TEST6_VARIANT
    memset(&rx_rssi,0,sizeof(rx_rssi));rx_elapsed_ms=0;
#endif
#endif
#if defined(DONGLE_TEST4_VARIANT)
    dongle_rf_stage=1u;dongle_rf_last_rc=0;
    DTRACE("RF_INIT_ENTER");
#endif
    int rc=esb_init(&cfg);
#if defined(DONGLE_TEST4_VARIANT)
    dongle_rf_last_rc=rc;dongle_rf_stage=rc?0xffu:2u;
    DTRACE("RF_INIT_RETURN rc=%d",rc);
#endif
    if(rc)return rc;
    rc=esb_set_address_length(5);
    if(!rc)rc=esb_set_base_address_0(base);
    if(!rc)rc=esb_set_prefixes(prefix,1);
    if(!rc)rc=esb_set_rf_channel(
#ifdef DONGLE_TEST5_VARIANT
        v2_run?rx_cfg.channel:LAB_CHANNEL
#else
        LAB_CHANNEL
#endif
    );

#if defined(DONGLE_TEST4_VARIANT)
    if(!rc){dongle_rf_stage=3u;DTRACE("RF_RX_ENTER");}
#endif
    if(!rc)rc=esb_start_rx();
#if defined(DONGLE_TEST4_VARIANT)
    dongle_rf_last_rc=rc;dongle_rf_stage=rc?0xffu:4u;
    DTRACE("RF_RX_RETURN rc=%d",rc);
#endif
    if(rc){esb_disable();return rc;}
    active=true;deadline=k_uptime_get()+WINDOW_MS;
#ifdef DONGLE_TEST6_VARIANT
    rx_started_ms=k_uptime_get_32();
#endif
    status.flags=RF_STATUS_CHANNEL_VALID|RF_STATUS_ACTIVE|RF_STATUS_COUNTERS_VALID;
    status.channel=LAB_CHANNEL;status.phy_mbps=2;
#ifdef DONGLE_TEST5_VARIANT
    if(v2_run){status.channel=rx_cfg.channel;status.phy_mbps=rx_cfg.phy;}
    printk("[RF_CFG] ch=%u phy=%u noack=%u\n",status.channel,status.phy_mbps,v2_run?rx_cfg.noack:0);
#endif
    printk("[RF] START channel=%u frequency=%u MHz duration=30s unauthenticated\n",(unsigned)status.channel,2400u+(unsigned)status.channel);
    return 0;
}
static void receive(void) {
    for(unsigned i=0;i<CONFIG_ESB_RX_FIFO_SIZE;i++){
        struct esb_payload p;struct nrf54lm20a_rf_frame f;
        int rc=esb_read_rx_payload(&p);
        if(rc)return;
        if(p.pipe||nrf54lm20a_rf_decode(p.data,p.length,&f)){
#ifdef DONGLE_TEST5_VARIANT
            if(v2_run)rx_invalid++;
#endif
            continue;}
        bool zero=true;
        for(unsigned j=0;j<sizeof(f.report);j++)if(f.report[j])zero=false;
        if(!zero){
#ifdef DONGLE_TEST5_VARIANT
            if(v2_run)rx_invalid++;
#endif
            continue;}
#ifdef DONGLE_TEST5_VARIANT
        if(v2_run){if(f.seq>=RF_LAB_COUNT)rx_range++;
            else if(rf_lab_mark(rx_bitmap,f.seq)){
                status.rx++;
#ifdef DONGLE_TEST6_VARIANT
                rf_perf_rssi_add(&rx_rssi,p.rssi);
#endif
            }
            else rx_dup++;
            continue;}
#endif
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
#if defined(DONGLE_TEST3_VARIANT)
    dongle_grtc_boot_stage=0xd0630004u;
#endif
    dongle_boot_stage=0xd0610001u;
    DTRACE("MAIN_ENTER stage=0x%08x",(unsigned)dongle_boot_stage);
    reset_diagnostics();
#if defined(DONGLE_TEST2_VARIANT)
    DTRACE("TEST2 mode=%s rtt_up=16384 usb_id=195D:9001 descriptor=v0.1.4",TEST2_MODE);
#elif defined(DONGLE_TEST3_VARIANT)
    DTRACE("TEST%u timer=%s idle=%s systick=off rtt_up=16384",DIAG_TEST_NUMBER,TIMER_NAME,TEST3_MODE);
#endif
    printk("[DONGLE] " DONGLE_VERSION " 195D:9001 vendor diagnostic only; timer=" TIMER_NAME "; RF enabled=%d\n",IS_ENABLED(CONFIG_ESB));
    dongle_boot_stage=0xd0610002u;
    int rc=nrf54lm20a_rf_selftest();printk("[RF_FRAME_SELFTEST] rc=%d\n",rc);if(rc)return rc;
#ifdef DONGLE_DFU_VARIANT
    dongle_dfu_init();
#endif
    dongle_boot_stage=0xd0610003u;
    rc=usb_start();if(rc){dongle_boot_stage=0xd06100ffu;printk("[USB] init rc=%d\n",rc);return rc;}
    dongle_boot_stage=0xd0610004u;
    DTRACE("USB_INIT_DONE stage=0x%08x",(unsigned)dongle_boot_stage);
    atomic_val_t seen=atomic_get(&epoch); int64_t next_log=k_uptime_get()+DIAG_PERIOD_MS;
    for(;;){
        atomic_val_t now=atomic_get(&epoch);
        if(now!=seen||!online()||(active&&k_uptime_get()>=deadline)){stop();seen=now;}
#ifdef DONGLE_DFU_VARIANT
        dongle_dfu_tick(online(),!atomic_get(&busy),(uint32_t)now);
#endif
        if(active)receive();
        int cmd=-1;atomic_val_t generation=0;
#ifdef DONGLE_TEST5_VARIANT
        uint8_t req[32]={0};
#endif
        if(!atomic_get(&busy)){
            k_spinlock_key_t key=k_spin_lock(&lock);
            cmd=queued;generation=queued_epoch;queued=-1;
#ifdef DONGLE_TEST5_VARIANT
            if(cmd>=0)memcpy(req,queued_request,32);
#endif
            k_spin_unlock(&lock,key);
        }
        if(cmd>=0 && online() && generation==atomic_get(&epoch)){
#ifdef DONGLE_TEST5_VARIANT
#ifdef DONGLE_DFU_VARIANT
            if(dongle_dfu_request(req)){dongle_dfu_handle(req,tx,active,(uint32_t)generation);}
            else if(dongle_dfu_locked()&&cmd==1){memset(tx,0,32);memcpy(tx,"RDE2",4);rf_status_put32(tx+4,(uint32_t)-EBUSY);}
            else
#endif
            if(!memcmp(req,"RFQ2",4)){
                rc=0;
                if(cmd==1){if(active)rc=-EBUSY;else {rx_cfg=rf_lab_cfg_read(req);v2_run=true;rc=start();}}
                if(cmd==2)stop();
                memset(tx,0,32);
                if(rc){memcpy(tx,"RDE2",4);rf_status_put32(tx+4,(uint32_t)rc);}
                else if(cmd==3){rf_lab_bitmap_reply(tx,"RBM2",req[5],rx_bitmap);}
#ifdef DONGLE_TEST6_VARIANT
                else if(cmd==4){
                    memcpy(tx,"RFD3",4);
                    rf_status_put32(tx+4,rx_rssi.n);
                    rf_status_put32(tx+8,(uint32_t)rx_rssi.min);
                    rf_status_put32(tx+12,(uint32_t)rx_rssi.max);
                    rf_status_put32(tx+16,(uint32_t)rx_rssi.sum);
                    rf_status_put32(tx+20,rx_rssi.squares);
                    rf_status_put32(tx+24,active?k_uptime_get_32()-rx_started_ms:rx_elapsed_ms);
                    rf_status_put32(tx+28,1); /* extension revision */
                }
#endif
                else {memcpy(tx,"RDS2",4);tx[4]=(active?1:0)|((status.flags&RF_STATUS_CHANNEL_VALID)?2:0);
                    tx[5]=status.channel;tx[6]=status.phy_mbps;tx[7]=v2_run?rx_cfg.noack:0;
                    rf_status_put32(tx+8,status.rx);rf_status_put32(tx+12,rx_dup);
                    rf_status_put32(tx+16,rx_invalid);rf_status_put32(tx+20,rx_range);}
            }else {
                if(cmd==1&&!active){v2_run=false;rx_cfg=(struct rf_lab_cfg){40,2,0,0};}
#endif
            rc=cmd==1?start():0;if(cmd==2)stop();
            if(rc||!rf_status_encode(&status,tx)){
                memset(tx,0,32);memcpy(tx,"RFE1",4);rf_status_put32(tx+4,(uint32_t)(rc?rc:-EIO));
            }
#ifdef DONGLE_TEST5_VARIANT
            }
#endif
            if(online()&&generation==atomic_get(&epoch)&&atomic_cas(&busy,0,1)){
                if(hid_device_submit_report(hid,32,tx))atomic_clear(&busy);
            }
        }
        if(k_uptime_get()>=next_log){printk("[USB] state enabled=%d configured=%d hid=%d fault=%d\n",(int)atomic_get(&enabled),(int)atomic_get(&configuration),(int)atomic_get(&ready),(int)atomic_get(&fault));diag_snapshot();
#if defined(DONGLE_TEST4_VARIANT)
            DTRACE("RF_STATE active=%u stage=%u rc=%d rx=%u",(unsigned)active,(unsigned)dongle_rf_stage,(int)dongle_rf_last_rc,(unsigned)status.rx);
#endif
            next_log=k_uptime_get()+DIAG_PERIOD_MS;}
        k_sleep(K_MSEC(1));
    }
}

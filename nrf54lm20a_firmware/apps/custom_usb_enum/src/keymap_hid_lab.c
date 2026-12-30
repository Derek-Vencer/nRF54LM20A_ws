#include "keymap_hid_lab.h"
#include "profile_keymap.h"
#include "hid_report.h"
#include "hid_wire.h"
#include "nkro_policy.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include "wireless_ble.h"
static struct wl_ch_policy channels;
#endif
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include "debug_hid.h"
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include NRF54LM20A_PRIVATE_KEYMAP_HEADER
#if NRF54LM20A_ENCODER_REMAP
#include "encoder_remap.h"
#include <zephyr/sys/byteorder.h>
BUILD_ASSERT(NRF54LM20A_MATRIX_R==17u&&NRF54LM20A_MATRIX_S==8u);
static struct nrf54lm20a_matrix_frame test_raw;
static bool test_valid;
static uint32_t test_seq,rotary_pulses,rotary_skips,rotary_drops,rotary_invalid;
#endif
#if NRF54LM20A_KEYMAP_STORAGE
#include "keymap_nv.h"
#include "factory_hold.h"
#include "factory_request.h"
#if NRF54LM20A_USB_DFU
#include "dfu_usb.h"
#if NRF54LM20A_RGB_LAB
#include "rgb_lab.h"
#endif
#endif
#endif

/* Explicit IDs preserve the keyboard bitmap and separate consumer controls.
 * Debug HID remains on its original interface and protocol. */
const uint8_t km_hid_descriptor[]={
    0x05,0x01,0x09,0x06,0xa1,0x01,0x85,0x01,
    0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
    0x19,0x04,0x29,0xdf,0x75,0x01,0x95,0xdc,0x81,0x02,
    0x75,0x04,0x95,0x01,0x81,0x03,
    0x05,0x08,0x19,0x01,0x29,0x05,0x75,0x01,0x95,0x05,0x91,0x02,
    0x75,0x03,0x95,0x01,0x91,0x03,0xc0,
    0x05,0x0c,0x09,0x01,0xa1,0x01,0x85,0x02,
    /* Windows-compatible Consumer Control array: 16-bit usage, zero=release.
     * Report ID 2 is unchanged; the payload is now two bytes LE. */
    0x15,0x00,0x26,0xff,0x03,0x19,0x00,0x2a,0xff,0x03,
    0x75,0x10,0x95,0x01,0x81,0x00,0xc0
};
const uint16_t km_hid_descriptor_size=sizeof(km_hid_descriptor);
#define DEPTH 32u
struct report {uint8_t n,b[KM_KBD_REPORT_SIZE];};
static struct report queue[DEPTH];
static unsigned int head,used;
static struct km_state keymap;
static struct nrf54lm20a_debounce debounce;
static bool armed,failed;
/* Main loop stores canonical bitmap reports; only final HID wire format
 * depends on negotiated protocol and durable NKRO preference. */
static atomic_t wire_boot,wire_transition,wire_nkro=ATOMIC_INIT(1);
BUILD_ASSERT(KM_KBD_REPORT_SIZE==KM_WIRE_REPORT_BYTES);
BUILD_ASSERT(KM_BOOT_REPORT_SIZE==KM_WIRE_BOOT_BYTES);
BUILD_ASSERT(KM_MEDIA_REPORT_SIZE==KM_WIRE_MEDIA_BYTES);
bool km_lab_boot_protocol(void){return atomic_get(&wire_boot)!=0;}
bool km_lab_set_boot_protocol(bool boot)
{
    bool changed=(atomic_get(&wire_boot)!=0)!=boot;
    if(changed){atomic_set(&wire_transition,1);atomic_set(&wire_boot,boot);}
    return changed;
}
unsigned int km_lab_format_report(uint8_t *out,unsigned int n,bool boot)
{
    return km_wire_format(out,n,out,boot,atomic_get(&wire_nkro)!=0);
}
#if NRF54LM20A_KEYMAP_STORAGE
static bool raw_any=true;
static int64_t last_activity;
static struct km_state reset_state;
static struct km_macro macro;
static struct km_modtap modtap;
static struct km_output physical_output;
static struct km_factory_hold factory_hold;
static bool factory_pending;
static struct nkro_policy nkro;
static int perform_factory_reset(void);
static bool factory_allowed(void)
{

#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return false;
#endif
#if NRF54LM20A_RGB_LAB
    if(rgb_lab_dfu_paused())return false;
#endif
    return true;
}
static bool storage_idle(void)
{
    if(!armed||failed||factory_pending||raw_any||used||macro.active!=KM_MACRO_IDLE||k_uptime_get()-last_activity<250)return false;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        if(keymap.previous.s[s]||debounce.stable.s[s]||debounce.candidate.s[s])return false;
    return true;
}
#if NRF54LM20A_USB_DFU
bool km_lab_dfu_idle(void)
{
    return storage_idle()&&!nkro.pending&&macro.editing==KM_MACRO_IDLE&&!km_tg_active(&modtap.toggle);
}
#endif
void km_lab_storage_service(bool link_idle)
{
    if(factory_pending){
        if(failed){factory_pending=false;return;}
        /* Release reports drain first. The physical chord may remain held:
         * this dedicated path is not the ordinary all-keys-up write gate. */
        if(!factory_allowed()){factory_pending=false;km_lab_reset();return;}
        if(link_idle&&!used){
            int rc=perform_factory_reset();
            if(rc){nrf54lm20a_usb_debug_printf("[FACTORY_HOLD] FAIL rc=%d",rc);km_lab_reset();}
        }
        return;
    }
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked())return;
#endif
    bool idle=link_idle&&storage_idle();
    km_nv_service(&keymap,idle);
    /* Persist and commit only after releases (including outstanding HID
     * transfer), no macro editor or latch, and the existing keymap save gate.
     * A request accepted before DFU pause can finish before transfer begins. */
    if(nkro.pending&&idle&&macro.editing==KM_MACRO_IDLE&&!km_tg_active(&modtap.toggle)){
        int rc=km_nv_nkro_save(&keymap,nkro.target);
        nkro_policy_complete(&nkro,rc);
        if(rc!=-EBUSY){
            if(!rc)atomic_set(&wire_nkro,nkro.enabled);
            nrf54lm20a_usb_debug_printf("[NKRO] enabled=%u saved=%u rc=%d",
                (unsigned int)nkro.enabled,(unsigned int)nkro.saved,rc);
        }
    }
}
#endif
static int reason;
static uint32_t faults,changes,unknown,omitted;
static unsigned int budget;
static void output_reports(const struct km_output *o);
static struct nrf54lm20a_matrix_frame last_suppressed;
static uint8_t wanted_k[KM_KBD_REPORT_SIZE],wanted_m[KM_MEDIA_REPORT_SIZE];
static uint8_t sent_k[KM_KBD_REPORT_SIZE],sent_m[KM_MEDIA_REPORT_SIZE];
static struct k_spinlock sent_lock;
static bool add(const uint8_t *b,uint8_t n)
{
    if(used==DEPTH)return false;
    struct report *e=&queue[(head+used)%DEPTH];
    e->n=n;memcpy(e->b,b,n);++used;return true;
}
static void clear_reports(void)
{
    head=used=0;
    memset(wanted_k,0,sizeof(wanted_k));wanted_k[0]=1;
    memset(wanted_m,0,sizeof(wanted_m));wanted_m[0]=2;
    (void)add(wanted_k,sizeof(wanted_k));(void)add(wanted_m,sizeof(wanted_m));
}
static void reset_input(bool stop_rgb)
{
#if NRF54LM20A_RGB_LAB
    if(stop_rgb)rgb_lab_off();
#else
    (void)stop_rgb;
#endif
#if NRF54LM20A_ENCODER_REMAP
    test_valid=false;
    memset(&test_raw,0,sizeof(test_raw));
#endif
#if NRF54LM20A_KEYMAP_STORAGE
    raw_any=true;last_activity=k_uptime_get();factory_pending=false;memset(&factory_hold,0,sizeof(factory_hold));
    km_macro_reset(&macro);memset(&physical_output,0,sizeof(physical_output));
    km_mt_reset(&modtap);
#endif
    km_reset(&keymap);
    memset(&last_suppressed,0,sizeof(last_suppressed));
    (void)nrf54lm20a_debounce_init(&debounce,(struct nrf54lm20a_debounce_config){10000,10000,100000});
    armed=false;failed=false;reason=0;clear_reports();
    k_spinlock_key_t l=k_spin_lock(&sent_lock);
    memcpy(sent_k,wanted_k,sizeof(sent_k));memcpy(sent_m,wanted_m,sizeof(sent_m));
    atomic_clear(&wire_transition);
    k_spin_unlock(&sent_lock,l);
}
void km_lab_reset(void){reset_input(true);}
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
void km_lab_transport_reset(void)
{
    /* Re-arm on physical all-up; keep the indication running. */
    channels.held=false;channels.long_sent=false;
    reset_input(false);
}
void km_lab_wireless_enable(bool enable)
{
    (void)wl_ch_enable(&channels,enable);
    wireless_ble_enable(enable);
    if(!enable)rgb_fx_channel_indicator(false,false,0,0);
}
void km_lab_wireless_service(void)
{
    uint32_t now=k_uptime_get_32();
    enum wl_ch_event event=wl_ch_tick(&channels,now);
    if(event!=WL_CH_NONE)wireless_ble_request(event,channels.selected);
    int done=wireless_ble_pair_success();
    if(done>=0)(void)wl_ch_pair_done(&channels,(uint8_t)done);
    else if(done==-2)(void)wl_ch_pair_done(&channels,channels.selected);
    rgb_fx_channel_indicator(wl_ch_indicator_active(&channels),
        wl_ch_led_on(&channels,now),channels.led_r,channels.led_s);
}
#endif
/* Both blank-storage boot and explicit factory reset validate the same
 * private compiled map. The four virtual coordinates remain reserved on
 * the reviewed board; permit only actions the rotary path can emit. */
static int init_factory_map(struct km_state *k)
{
    int rc=km_init_profiles(k,bench_defaults);
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(!rc)rc=km_wireless_factory_defaults(k);
#endif
    if(rc)return rc;
#if NRF54LM20A_ENCODER_REMAP
    if(!km_rotary_defaults_ok(k))return -EINVAL;
#endif
    return 0;
}
#if NRF54LM20A_KEYMAP_STORAGE
static int perform_factory_reset(void)
{
    if(!factory_allowed())return -EBUSY;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(!wireless_ble_available())return -EIO;
#endif
    int64_t started=k_uptime_get();
    printk("[FACTORY] BEGIN\n");
    int rc=init_factory_map(&reset_state);
    printk("[FACTORY] MAP rc=%d\n",rc);
    if(!rc)rc=km_nv_factory(&reset_state);
    printk("[FACTORY] NV rc=%d elapsed_ms=%u\n",rc,(unsigned)(k_uptime_get()-started));
    if(!rc){
        keymap=reset_state;km_macro_init(&macro);km_mt_init(&modtap);
        nkro_policy_init(&nkro,true,0);atomic_set(&wire_nkro,1);km_lab_reset();
#if NRF54LM20A_RGB_LAB
        rgb_lab_factory_reset();
#endif
    }
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(!rc){
        rc=wireless_ble_factory_reset();
        memset(&channels,0,sizeof(channels));
    }
#endif
    printk("[FACTORY] END rc=%d elapsed_ms=%u\n",rc,(unsigned)(k_uptime_get()-started));
    return rc;
}
#endif
unsigned int km_lab_active_profile(void){return keymap.profile;}
#if NRF54LM20A_RGB_LAB
void km_lab_lock_sync(uint8_t mask)
{
    static const km_action usage[3]={0x53u,0x39u,0x47u};
    uint8_t targets[FX_S][FX_R]={{0}};
    static uint32_t last;
    static uint8_t previous=255u;
    uint32_t now=k_uptime_get_32();
    if(mask==previous&&now-last<10u)return;
    previous=mask;last=now;
    if(mask)for(unsigned int s=0;s<FX_S;++s)for(unsigned int r=0;r<FX_R;++r){
        km_action a=km_resolve(&keymap,s,r);
        for(unsigned int i=0;i<3;++i)
            if((mask&(1u<<i))&&a==usage[i])targets[s][r]=(uint8_t)(i+1u);
    }
    rgb_fx_lock_sync(keymap.profile,mask,targets);
}
#endif
int km_lab_init(void)
{
    int rc=km_selftest();if(rc)return -EINVAL;
    rc=init_factory_map(&keymap);
    if(rc)return rc;
#if NRF54LM20A_KEYMAP_STORAGE
    km_nv_init(&keymap); /* On error, keep verified defaults; do not auto overwrite. */
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    km_nv_wireless_defaults(&keymap,bench_defaults);
#endif
    km_macro_init(&macro);km_nv_macro_load(&keymap,&macro);
    km_mt_init(&modtap);km_nv_mt_load(&keymap,&modtap);
    km_nv_tg_load(&keymap,&modtap.toggle);
    bool on=true;int nv_rc=km_nv_nkro_load(&keymap,&on);
    nkro_policy_init(&nkro,on,nv_rc);atomic_set(&wire_nkro,on);
#endif
    km_lab_reset();return 0;
}
void km_lab_fault(int rc)
{
#if NRF54LM20A_RGB_LAB
    rgb_lab_off();
#endif
    if(failed)return;
    failed=true;armed=false;reason=rc;++faults;
#if NRF54LM20A_ENCODER_REMAP
    test_valid=false;
#endif
    km_reset(&keymap);clear_reports();
#if NRF54LM20A_KEYMAP_STORAGE
    km_macro_reset(&macro);memset(&physical_output,0,sizeof(physical_output));
    km_mt_reset(&modtap);
#endif
    nrf54lm20a_usb_debug_printf("[KEYMAP] FAULT rc=%d; release queued",rc);
}
static void edge(unsigned int r,unsigned int s,bool down,km_action a,unsigned int p,unsigned int l)
{
    ++changes;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(KM_IS_WIRELESS_CHANNEL(a)){
        enum wl_ch_event event=wl_ch_edge(&channels,(uint8_t)(a-KM_BT1),
            (uint8_t)r,(uint8_t)s,down,k_uptime_get_32());
        if(event!=WL_CH_NONE)wireless_ble_request(event,channels.selected);
    }
#endif
    if(a==KM_NONE&&down){
#if NRF54LM20A_KEYMAP_STORAGE
        if(!modtap.key[s][r].phase&&!(modtap.toggle.triggers.s[s]&BIT(r)))++unknown;
#else
        ++unknown;
#endif
    }
    if(budget){--budget;nrf54lm20a_usb_debug_printf("[KEY_EVENT] %s R%u S%u P%u mask=%x action=%04x",
        down?"PRESS":"RELEASE",r,s,p+1,l,(unsigned int)a);}
    else ++omitted;
    #if NRF54LM20A_KEYMAP_STORAGE
    if(down&&a==KM_NKRO_TOGGLE&&factory_allowed()){
        /* Edge-only request; physical key release precedes durable switch. */
        nkro_policy_toggle(&nkro);
    }
    if(down&&KM_IS_MACRO(a)){
        bool started=km_macro_start(&macro,a-KM_MACRO(1),k_uptime_get(),k_cycle_get_32());
        nrf54lm20a_usb_debug_printf("[MACRO] %s M%u",started?"START":"SKIP",(unsigned int)(a-KM_MACRO(1)+1u));
    }
    #endif
    if(down&&km_is_profile_action(a))
        nrf54lm20a_usb_debug_printf("[PROFILE] KEY active=%u action=%04x mask=%x",
            p+1,(unsigned int)a,l);
}
void km_lab_frame(const struct nrf54lm20a_matrix_frame *f,uint32_t now_us)
{
#if NRF54LM20A_ENCODER_REMAP
    test_raw=*f;test_valid=!failed;++test_seq;
#endif
#if NRF54LM20A_KEYMAP_STORAGE
    raw_any=false;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)if(f->s[s])raw_any=true;
    if(raw_any)last_activity=k_uptime_get();
    if(factory_pending)return;
#endif
    if(failed)return;
    if(!armed){
        for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)if(f->s[s])return;
        armed=true;
        nrf54lm20a_usb_debug_printf("[KEYMAP] ARMED P%u",keymap.profile+1);
    }
#if NRF54LM20A_ENCODER_REMAP
    /* Keep the raw snapshot/diagnostics physical. Never treat spare rotary
     * storage coordinates as physical switch actions. */
    struct nrf54lm20a_matrix_frame physical=*f;
    for(unsigned int s=0;s<KM_ROTARY_S_COUNT;++s)physical.s[s]&=~BIT(KM_ROTARY_R);
    f=&physical;
#endif
    int rc=nrf54lm20a_debounce_update(&debounce,f,now_us);
    if(rc<0){km_lab_fault(rc);return;}
#if NRF54LM20A_KEYMAP_STORAGE
    /* Tracked T1/T2 US physical coordinates: Esc R0/S0, Fn R8/S5.
     * Require raw and debounced pair, no unrelated physical switch held.
     * The check executes on unchanged frames too, before the early return. */
    bool pair=(debounce.stable.s[0]&BIT(0))&&(debounce.stable.s[5]&BIT(8))&&
              (f->s[0]&BIT(0))&&(f->s[5]&BIT(8));
    bool only=pair;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s){
        uint32_t want=s==0u?BIT(0):s==5u?BIT(8):0u;
        if(f->s[s]!=want||debounce.stable.s[s]!=want)only=false;
    }
    if(km_factory_hold_update(&factory_hold,pair,only&&factory_allowed(),k_uptime_get_32())){
        /* Freeze further input and cancel runtime actions; queue releases.
         * Reset is committed once by the storage service after HID drains. */
        factory_pending=true;armed=false;
        km_macro_reset(&macro);km_mt_reset(&modtap);memset(&physical_output,0,sizeof(physical_output));
        clear_reports();
        return;
    }
#endif
#if NRF54LM20A_RGB_LAB
    rgb_fx_keys(debounce.stable.s);
#endif
#if NRF54LM20A_KEYMAP_STORAGE
    if(!rc&&!modtap.pending)return;
#else
    if(!rc)return;
#endif
    struct km_output o;
    budget=8;
#if NRF54LM20A_KEYMAP_STORAGE
    uint8_t before_profile=keymap.profile;
#endif
    uint8_t before_layers=keymap.layers;
#if NRF54LM20A_KEYMAP_STORAGE
    uint32_t clicks=modtap.clicked,holds=modtap.held;
    uint32_t tg_on=modtap.toggle.on_count,tg_off=modtap.toggle.off_count;
    rc=km_update_modtap(&keymap,&debounce.stable,&o,edge,&modtap,k_uptime_get_32());
#else
    rc=km_update(&keymap,&debounce.stable,&o,edge);
#endif
    if(rc){km_lab_fault(rc);return;}
#if NRF54LM20A_KEYMAP_STORAGE
    /* One dirty transition per actual final profile change, never on
     * a redundant direct selection or a momentary layer action. */
    if(keymap.profile!=before_profile){
        km_nv_changed();
#if NRF54LM20A_RGB_LAB
        rgb_lab_profile_changed(keymap.profile);
#endif
    }
#endif
    if(keymap.layers!=before_layers)
        nrf54lm20a_usb_debug_printf("[LAYER] KEY P%u active=%u mask=%x",
            keymap.profile+1,(keymap.layers&4u)?2u:(keymap.layers&2u)?1u:0u,keymap.layers);
    if(memcmp(&last_suppressed,&o.suppressed,sizeof(last_suppressed))){
        for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
            if(last_suppressed.s[s]!=o.suppressed.s[s])
                nrf54lm20a_usb_debug_printf("[SOCD] S%u suppressed=%05x",s,(unsigned int)o.suppressed.s[s]);
        last_suppressed=o.suppressed;
    }
#if NRF54LM20A_KEYMAP_STORAGE
    physical_output=o;km_macro_merge(&macro,&o);
#endif
    output_reports(&o);
#if NRF54LM20A_KEYMAP_STORAGE
    /* Queue both reports for each Click. Never release a usage owned by
     * another physical key or the macro engine. */
    for(unsigned int i=0;i<modtap.tap_count&&!failed;++i){
        unsigned int a=modtap.taps[i];
        struct km_output owned=o;km_tg_merge(&modtap.toggle,&owned);
        if(nrf54lm20a_key_pressed(&owned.keys,(uint8_t)a)||DEPTH-used<2u){
            ++modtap.skipped;continue;
        }
        struct km_output pulse=o;
        pulse.keys.bits[a/32u]|=UINT32_C(1)<<(a%32u);
        output_reports(&pulse);
        if(!failed)output_reports(&o);
        nrf54lm20a_usb_debug_printf("[MODTAP] PULSE action=%04x",a);
    }
    if(tg_on!=modtap.toggle.on_count||tg_off!=modtap.toggle.off_count)
        nrf54lm20a_usb_debug_printf("[TOGGLE] active=%u on=%u off=%u",km_tg_active(&modtap.toggle),(unsigned int)modtap.toggle.on_count,(unsigned int)modtap.toggle.off_count);
    if(clicks!=modtap.clicked||holds!=modtap.held)
        nrf54lm20a_usb_debug_printf("[MODTAP] click=%u hold=%u pending=%u late=%u skip=%u",
            (unsigned int)modtap.clicked,(unsigned int)modtap.held,modtap.pending,
            (unsigned int)modtap.late,(unsigned int)modtap.skipped);
#endif
}
static void output_reports(const struct km_output *o)
{
#if NRF54LM20A_KEYMAP_STORAGE
    /* Physical, macro and latched toggle owners are unioned. A release
     * by one owner must not release another owner's same HID usage. */
    struct km_output merged=*o;
    km_tg_merge(&modtap.toggle,&merged);o=&merged;
#endif
    uint16_t old_usage=(uint16_t)(wanted_m[1]|((uint16_t)wanted_m[2]<<8));
    uint16_t usage=km_consumer_select(o->media,old_usage);
    uint8_t kb[KM_KBD_REPORT_SIZE]={1},media[KM_MEDIA_REPORT_SIZE]={
        KM_MEDIA_REPORT_ID,(uint8_t)usage,(uint8_t)(usage>>8)};
    int rc=nrf54lm20a_nkro_encode(&o->keys,kb+1);
    if(rc){km_lab_fault(rc);return;}
    if(memcmp(kb,wanted_k,sizeof(kb))){
        if(!add(kb,sizeof(kb))){km_lab_fault(-ENOSPC);return;}
        memcpy(wanted_k,kb,sizeof(kb));
    }
    if(memcmp(media,wanted_m,sizeof(media))){
        if(!add(media,sizeof(media))){km_lab_fault(-ENOSPC);return;}
        memcpy(wanted_m,media,sizeof(media));
        nrf54lm20a_usb_debug_printf("[CONSUMER] queued usage=%04x",(unsigned int)usage);
    }
}
#if NRF54LM20A_KEYMAP_STORAGE
void km_lab_macro_service(bool link_ready)
{
    if(!link_ready||failed||!armed)return;
    if(used)return;
    uint8_t active=macro.active;
    uint8_t pos=macro.pos;
    if(km_macro_tick(&macro,k_uptime_get())){
        struct km_output o=physical_output;km_macro_merge(&macro,&o);output_reports(&o);
        if(active!=KM_MACRO_IDLE&&macro.active==KM_MACRO_IDLE)
            nrf54lm20a_usb_debug_printf("[MACRO] END M%u",active+1u);
        else if(active!=KM_MACRO_IDLE)
            nrf54lm20a_usb_debug_printf("[MACRO] STEP M%u step=%u",active+1u,pos);
    }
}
#endif
#if NRF54LM20A_ENCODER_REMAP
void km_lab_encoder_step(unsigned int index,int step)
{
    last_activity=k_uptime_get();
    if(!armed||failed){++rotary_skips;return;}
    km_action a=km_rotary_resolve(&keymap,index,step);
    uint8_t press[KM_KBD_REPORT_SIZE];
    int n=km_rotary_press(a,wanted_k,wanted_m,press);
    if(n<0){++rotary_invalid;return;}
    if(!n){++rotary_skips;return;}
    /* Admit press + release together; overflow never strands a pressed key.
     * Preserve held physical keys and logical wanted snapshots. */
    if(DEPTH-used<2u){++rotary_drops;return;}
    (void)add(press,(uint8_t)n);
    (void)add(n==KM_KBD_REPORT_SIZE?wanted_k:wanted_m,(uint8_t)n);
    ++rotary_pulses;
}
#endif
unsigned int km_lab_peek(uint8_t *out)
{
    if(!used)return 0;
    memcpy(out,queue[head].b,queue[head].n);return queue[head].n;
}
void km_lab_sent(void)
{
    if(!used)return;
    struct report *e=&queue[head];
    k_spinlock_key_t l=k_spin_lock(&sent_lock);
    if(e->b[0]==1)memcpy(sent_k,e->b,sizeof(sent_k));
    else memcpy(sent_m,e->b,sizeof(sent_m));
    k_spin_unlock(&sent_lock,l);
    head=(head+1u)%DEPTH;--used;
}
int km_lab_get(unsigned int id,uint16_t len,uint8_t *buf)
{
    bool boot=km_lab_boot_protocol();
    if(!buf||(boot?id!=0u:(id!=1u&&id!=2u)))return -ENOTSUP;
    bool keyboard=boot||id==1u;
    unsigned int n=keyboard?sizeof(sent_k):sizeof(sent_m);
    uint8_t report[KM_KBD_REPORT_SIZE]={0};
    report[0]=keyboard?1u:2u;
    k_spinlock_key_t l=k_spin_lock(&sent_lock);
    /* A Host protocol change queues a full release in the main loop. Until
     * that transition drains, control GET_REPORT must not expose old keys. */
    if(!atomic_get(&wire_transition))memcpy(report,keyboard?sent_k:sent_m,n);
    k_spin_unlock(&sent_lock,l);
    n=km_lab_format_report(report,n,boot);n=MIN((unsigned int)len,n);
    memcpy(buf,report,n);return (int)n;
}
void km_lab_idle(unsigned int id)
{
    if(used)return;
    if(id==1)(void)add(wanted_k,sizeof(wanted_k));
    else if(id==2)(void)add(wanted_m,sizeof(wanted_m));
}
void km_lab_status(void)
{
    nrf54lm20a_usb_debug_printf("[KEYMAP] P%u layers=%x armed=%d fault=%d q=%u faults=%u edges=%u none=%u omit=%u",
        keymap.profile+1,keymap.layers,(int)armed,reason,used,faults,changes,unknown,omitted);
#if NRF54LM20A_KEYMAP_STORAGE
    km_nv_status();
    nrf54lm20a_usb_debug_printf("[TOGGLE] active=%u on=%u off=%u",km_tg_active(&modtap.toggle),(unsigned int)modtap.toggle.on_count,(unsigned int)modtap.toggle.off_count);
    nrf54lm20a_usb_debug_printf("[MODTAP] pending=%u click=%u hold=%u late=%u skip=%u",modtap.pending,(unsigned int)modtap.clicked,(unsigned int)modtap.held,(unsigned int)modtap.late,(unsigned int)modtap.skipped);
    nrf54lm20a_usb_debug_printf("[MACRO] active=%u step=%u start=%u done=%u cancel=%u skip=%u",macro.active,macro.pos,(unsigned int)macro.started,(unsigned int)macro.completed,(unsigned int)macro.cancelled,(unsigned int)macro.skipped);
#endif
#if NRF54LM20A_ENCODER_REMAP
    nrf54lm20a_usb_debug_printf("[ENCODER_REMAP] pulse=%u skip=%u drop=%u invalid=%u",(unsigned int)rotary_pulses,(unsigned int)rotary_skips,(unsigned int)rotary_drops,(unsigned int)rotary_invalid);
#endif
}

#if NRF54LM20A_RAW_API
#if NRF54LM20A_KEYMAP_STORAGE
static int nkro_api(const uint8_t *q,size_t len,uint8_t out[RAW_API_SIZE])
{
    uint8_t op=len>=3u?q[2]:255u;int rc=nkro.rc;
    if(op==1u){
        if(len<4u||q[3]>1u)rc=-EINVAL;
        else if(!factory_allowed()||failed||!armed)rc=-EBUSY;
        else{nkro_policy_request(&nkro,q[3]!=0);rc=0;}
    }else if(op!=0u)rc=-EINVAL;
    memset(out,0,RAW_API_SIZE);out[0]='N';out[1]='K';out[2]=1;out[3]=KM_NKRO_STATUS;
    out[4]=nkro.enabled;out[5]=nkro.pending;out[6]=nkro.target;out[7]=nkro.saved;
    out[8]=!km_lab_boot_protocol();out[9]=nkro.enabled&&out[8];out[10]=op<=1u?op:0;
    uint32_t e=(uint32_t)rc;
    for(unsigned int i=0;i<4u;++i)out[16u+i]=(uint8_t)(e>>(8u*i));
    return 1;
}
#endif
int km_lab_api(const uint8_t *q,size_t len,uint8_t out[RAW_API_SIZE])
{
#if NRF54LM20A_KEYMAP_STORAGE
    if(q&&out&&len>=2u&&len<=RAW_API_SIZE&&q[0]==0xfau&&q[1]==KM_NKRO_STATUS)
        return nkro_api(q,len,out); /* read allowed in DFU, SET independently gated */
    if(q&&out&&len>=2u&&len<=RAW_API_SIZE&&q[0]==0xfau&&q[1]==KM_NV_FACTORY_RESET){
        /* Always return NV status, including DFU/pause rejection. Never
         * fall through to the generic negative-return/drop path. */
        bool allowed=factory_allowed(),idle=storage_idle();
        uint8_t gates=idle?0u:8u;
        int ble_error=0;
#if NRF54LM20A_USB_DFU
        if(dfu_usb_locked())gates|=1u;
#endif
#if NRF54LM20A_RGB_LAB
        if(rgb_lab_dfu_paused())gates|=2u;
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        bool ble_ok=wireless_ble_available();
        allowed=allowed&&ble_ok;
        if(!ble_ok){gates|=4u;ble_error=wireless_ble_factory_error();}
#endif
        printk("[FACTORY_GATE] mask=%u dfu=%u rgb=%u ble=%u idle=%u ble_rc=%d\n",
               (unsigned)gates,(unsigned)!!(gates&1u),(unsigned)!!(gates&2u),
               (unsigned)!(gates&4u),(unsigned)idle,ble_error);
        bool probe=factory_probe_request(q,len);
        int result=probe?(allowed&&idle?0:-EBUSY):factory_request_status(q,len,allowed,idle);
        printk("[FACTORY] %s allowed=%u idle=%u rc=%d\n",
            probe?"PROBE":"REQUEST",(unsigned)allowed,(unsigned)idle,result);
        if(!result&&!probe)result=perform_factory_reset();
        km_nv_reply(&keymap,result,out);
        if(probe){
            out[0]='F';out[1]='P';
            // Probe-only extension; ordinary NV capability bytes unchanged.
            memset(out+20,0,12);out[20]='F';out[21]='G';out[22]=1;out[23]=gates;
            uint32_t err=(uint32_t)ble_error;
            for(unsigned i=0;i<4u;++i)out[24u+i]=(uint8_t)(err>>(8u*i));
        }
        printk("[FACTORY] REPLY rc=%d\n",result);
        return 1;
    }
#endif
#if NRF54LM20A_USB_DFU
    if(q&&out&&len>=2&&len<=RAW_API_SIZE&&q[0]==0xfa){
        if(q[1]>=KDF_INFO&&q[1]<=KDF_REBOOT)return dfu_usb_api(q,len,out);
#if NRF54LM20A_RGB_LAB
        if(q[1]==RGB_LOCK_CONFIG)return rgb_fx_lock_api(q,len,out,km_lab_dfu_idle()&&!dfu_usb_locked()&&!rgb_lab_dfu_paused());
        if(q[1]>=RGB_INFO&&q[1]<=RGB_FX_DFU_PAUSE)return rgb_lab_api(q,len,out,km_lab_dfu_idle(),dfu_usb_locked());
#endif
        if(dfu_usb_locked()){
            switch(q[1]){
            case 0x01:case RAW_API_PROFILE_GET:case RAW_API_LAYER_GET:
            case KM_NV_STATUS_GET:case 0x6b:case RAW_API_KEY_GET:case RAW_API_KEY_BATCH:case RAW_API_SLOT_BITMAP:case RAW_API_SOCD_GET:
            case KM_MT_GET:case KM_MT_INFO:
            case KM_TG_GET:case KM_TG_INFO:
            case KM_MACRO_CMD_INFO:case KM_MACRO_CMD_READ:break;
            case KM_MACRO_CMD_STATUS:if(len>=3&&q[2]==0)break;return -EBUSY;
            default:return -EBUSY;
            }
        }
    }
#endif
#if !NRF54LM20A_USB_DFU
    /* Capability probe only. A direct-boot image has no write/update path. */
    if(q&&out&&len>=2&&len<=RAW_API_SIZE&&q[0]==0xfa&&q[1]==0xd0){
        memset(out,0,RAW_API_SIZE);out[0]='D';out[1]='F';out[2]=1;out[3]=0xd0;
        uint32_t e=(uint32_t)(-ENOTSUP);
        for(unsigned int i=0;i<4;++i)out[4+i]=(uint8_t)(e>>(8*i));
        out[28]=0x30;out[29]=0x32;out[30]=0x4d;out[31]=0x4c;return 1;
    }
#endif
    if(failed&&q&&len>=2&&q[0]==0xfa&&q[1]==RAW_API_LAYER_SET)return -EIO;
#if NRF54LM20A_KEYMAP_STORAGE
    if(q&&out&&len>=2&&len<=RAW_API_SIZE&&q[0]==0xfa){
        if(q[1]==RAW_API_SLOT_BITMAP){
            if(len<3u||q[2]>1u)return -EINVAL;
            memset(out,0,RAW_API_SIZE);memcpy(out,"SB\x01",3);
            out[3]=q[2];out[5]=km_nv_mt_ready();
            for(unsigned int i=0;i<128u;++i){
                bool used=q[2]?modtap.toggle.config.slots[i][0]!=0u:modtap.config.slots[i][0]!=0u;
                if(used){out[6u+i/8u]|=(uint8_t)(1u<<(i%8u));++out[4];}
            }
            return 1;
        }
        if(q[1]==KM_NV_STATUS_GET){km_nv_reply(&keymap,0,out);return 1;}
        if(q[1]>=KM_TG_GET&&q[1]<=KM_TG_RELEASE){
            int rc=km_tg_api(&modtap,&keymap,q,len,out,storage_idle(),
                km_nv_mt_ready(),km_nv_tg_save,&keymap);
            if(rc==1&&(q[1]==KM_TG_SET||q[1]==KM_TG_CLEAR||q[1]==KM_TG_RELEASE)){
                if(!out[5]){
                    struct km_output o=physical_output;
                    km_macro_merge(&macro,&o);output_reports(&o);
                }
                nrf54lm20a_usb_debug_printf("[TOGGLE] cmd=%02x slot=%u status=%u active=%u",
                    q[1],out[4],out[5],km_tg_active(&modtap.toggle));
            }
            return rc;
        }
        if(q[1]>=KM_MT_GET&&q[1]<=KM_MT_INFO){
            int rc=km_mt_api(&modtap,&keymap,q,len,out,storage_idle(),km_nv_mt_ready(),km_nv_mt_save,&keymap);
            if(rc==1&&(q[1]==KM_MT_SET||q[1]==KM_MT_CLEAR))
                nrf54lm20a_usb_debug_printf("[MODTAP] cmd=%02x slot=%u status=%u",q[1],out[4],out[5]);
            return rc;
        }
        if(q[1]==RAW_API_SOCD_SET&&len>=12&&q[11]<KM_SOCD_DISABLE&&
            (km_mt_conflict(&modtap.config,q+3)||km_mt_conflict(&modtap.config,q+7)||
             km_tg_conflict(&modtap.toggle.config,q+3)||km_tg_conflict(&modtap.toggle.config,q+7))){
            memset(out,0,RAW_API_SIZE);out[0]=2;out[1]=q[1];out[2]=q[2];return 1;
        }
        if(q[1]>=KM_MACRO_CMD_INFO&&q[1]<=KM_MACRO_CMD_STATUS){
            uint8_t active=macro.active;
            int rc=km_macro_api(&macro,q,len,out,storage_idle(),k_uptime_get(),km_nv_macro_save,&keymap);
            if(active!=KM_MACRO_IDLE&&macro.active==KM_MACRO_IDLE){
                struct km_output o=physical_output;output_reports(&o);
                nrf54lm20a_usb_debug_printf("[MACRO] CANCEL M%u",active+1u);
            }
            return rc;
        }
        if((q[1]==RAW_API_SOCD_SET||q[1]==RAW_API_SOCD_CLEAR)&&!storage_idle()){
            memset(out,0,RAW_API_SIZE);out[0]=3;out[1]=q[1];out[2]=len>=3?q[2]:KM_SOCD_ALL;return 1;
        }
#if NRF54LM20A_ENCODER_REMAP
        if(q[1]==0x6b){
            memset(out,0,RAW_API_SIZE);out[0]='T';out[1]='S';out[2]=1;
            out[3]=(test_valid?1u:0u)|(armed?2u:0u)|(failed?4u:0u);
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s){
                uint32_t v=test_raw.s[s];
                for(unsigned int j=0;j<3;++j)out[4+3*s+j]=(uint8_t)(v>>(8*j));
            }
            sys_put_le32(test_seq,out+28);return 1;
        }
        if(q[1]==RAW_API_KEY_SET&&len>=8&&q[4]==KM_ROTARY_R&&q[5]<KM_ROTARY_S_COUNT&&
           !km_rotary_valid((km_action)(((uint16_t)q[6]<<8)|q[7]),q[3]))return -EINVAL;
#endif

    }
    uint8_t old_profile=keymap.profile,old_forced=keymap.forced_layer;
    uint32_t old_socd_revision=keymap.socd.revision;
    km_action old_action=0;
    bool key_set=q&&len>=8&&q[0]==0xfa&&q[1]==RAW_API_KEY_SET&&
        q[2]>=1&&q[2]<=KM_PROFILES&&q[3]<KM_LAYERS&&
        q[4]<NRF54LM20A_MATRIX_R&&q[5]<NRF54LM20A_MATRIX_S;
    if(key_set)old_action=keymap.map[q[2]-1u][q[3]][q[5]][q[4]];
#endif
    int rc=raw_api_dispatch(&keymap,NRF54LM20A_FW_VERSION,q,len,out);
#if NRF54LM20A_KEYMAP_STORAGE
    if(rc>=0){
#if NRF54LM20A_RGB_LAB
        if(keymap.profile!=old_profile)rgb_lab_profile_changed(keymap.profile);
#endif
        if(q[1]==RAW_API_LAYER_SET&&old_forced!=keymap.forced_layer)km_nv_layer_changed();
        if(keymap.profile!=old_profile||keymap.socd.revision!=old_socd_revision||
           (key_set&&old_action!=keymap.map[q[2]-1u][q[3]][q[5]][q[4]]))
            km_nv_changed();
        if(q[1]==RAW_API_PROFILE_GET&&rc==1){
            out[10]='N';out[11]='V';out[12]=1;
            out[31]=1; /* macro transaction API capability */
#if NRF54LM20A_ENCODER_REMAP
            out[13]='E';out[14]='N';out[15]=1;
            out[16]='T';out[17]='S';out[18]=1;
#endif
        }
    }
#endif
    if(rc>=0){
        if(q[1]==RAW_API_PROFILE_SET)
            nrf54lm20a_usb_debug_printf("[PROFILE] API active=%u mask=%x",keymap.profile+1,keymap.layers);
        else if(q[1]==RAW_API_PROFILE_GET)
            nrf54lm20a_usb_debug_printf("[PROFILE] GET active=%u mask=%x",keymap.profile+1,keymap.layers);
        else if(q[1]==RAW_API_LAYER_SET)
            nrf54lm20a_usb_debug_printf("[LAYER] SET P%u force=%02x mask=%x",keymap.profile+1,keymap.forced_layer,keymap.layers);
        else if(q[1]==RAW_API_LAYER_GET)
            nrf54lm20a_usb_debug_printf("[LAYER] GET P%u active=%u force=%02x mask=%x",out[3],out[0],out[2],out[1]);
        else if(q[1]==RAW_API_KEY_SET)
            nrf54lm20a_usb_debug_printf("[API] SET P%u L%u R%u S%u action=%02x%02x",q[2],q[3],q[4],q[5],q[6],q[7]);
        else if((q[1]==RAW_API_SOCD_SET||q[1]==RAW_API_SOCD_CLEAR)&&rc==1)
            nrf54lm20a_usb_debug_printf("[SOCD] cmd=%02x group=%u status=%u",q[1],out[2],out[0]);
    }
    return rc;
}
#endif

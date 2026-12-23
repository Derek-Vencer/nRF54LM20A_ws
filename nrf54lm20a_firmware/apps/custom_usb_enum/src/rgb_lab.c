#include "rgb_lab.h"
#include "rgb_fx_lab.h"
#include "lamp_usb.h"
#include "rgb_resume.h"
#include "wireless_rgb_rail.h"
#include "keymap_hid_lab.h"
#include "chroma.h"
#include "debug_hid.h"
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#define NODE DT_NODELABEL(rgb_lab)
BUILD_ASSERT(DT_PROP_LEN(NODE,addresses)==4);
static const struct device *const bus=DEVICE_DT_GET(DT_PHANDLE(NODE,bus));
static const struct gpio_dt_spec sdb=GPIO_DT_SPEC_GET(NODE,enable_gpios);
static const uint8_t addresses[]={DT_PROP_BY_IDX(NODE,addresses,0),DT_PROP_BY_IDX(NODE,addresses,1),
    DT_PROP_BY_IDX(NODE,addresses,2),DT_PROP_BY_IDX(NODE,addresses,3)};
enum {IDLE,PROBING,RESETTING,PROGRAMMING,LIT,FAULT};
enum {PREPARE,ENABLE,UPDATE,VERIFY};
static bool configured,ready,link_up,dark=true,only_probe,static_mode,multi_mode,boot_pending;
static bool dfu_paused,dfu_resume_pending,profile_pending,saved_restore_pending;
static uint8_t scope,brightness,work_chip,phase,multi_count;
static uint8_t state,ack,media,chip,sw,group,r,g,b,probe_idx,reset_idx;
static size_t pos;
static struct chroma_plan plan,reset;
static int last_rc;
static int64_t deadline;
static bool busy_state(void){return state==PROBING||state==RESETTING||state==PROGRAMMING;}
static bool frame_mode(void){return static_mode||multi_mode;}
static int power(bool on)
{
    if(!configured)return -ENODEV;
    if(on&&!rgb_rail_allowed())return -ECANCELED;
    int rc=gpio_pin_set_dt(&sdb,on);
    if(!on){int rail_rc=rgb_rail_off();if(!rc)rc=rail_rc;}
    if(!rc)dark=!on;else dark=false; /* never claim off after a GPIO failure */
    return rc;
}
void rgb_lab_off(void)
{
    if(!rgb_fx_quiet()){rgb_fx_stop();last_rc=0;return;}
    if(!configured)return;
    bool was_active=!dark||busy_state()||state==LIT;
    int rc=dark?0:power(false);
    state=rc?FAULT:IDLE;last_rc=rc;deadline=0;
    static_mode=multi_mode=false;scope=brightness=multi_count=0;
    if(was_active)nrf54lm20a_usb_debug_printf("[RGB] OFF rc=%d",rc);
}
bool rgb_lab_quiet(void){return rgb_fx_quiet()&&dark&&!busy_state()&&state!=LIT;}
static void fail(int rc)
{
    if(configured&&!dark){
        int off=power(false);if(off)rc=off;
    }
    last_rc=rc;state=FAULT;deadline=0;
    nrf54lm20a_usb_debug_printf("[RGB] FAIL rc=%d ack=%02x media=%02x",rc,ack,media);
}
void rgb_lab_init(void)
{
    if(!gpio_is_ready_dt(&sdb)){state=FAULT;last_rc=-ENODEV;return;}
    int rc=gpio_pin_configure_dt(&sdb,GPIO_OUTPUT_INACTIVE);
    if(rc){state=FAULT;last_rc=rc;return;}
    rc=rgb_rail_init();
    if(rc){state=FAULT;last_rc=rc;return;}
    configured=true;dark=true;
    if(!device_is_ready(bus)){fail(-ENODEV);return;}
    for(unsigned int i=0;i<4;++i){
        if(addresses[i]<0x08||addresses[i]>0x77){fail(-EINVAL);return;}
        for(unsigned int j=0;j<i;++j)if(addresses[j]==addresses[i]){fail(-EINVAL);return;}
    }
    ready=true;state=IDLE;saved_restore_pending=true;boot_pending=false;
    rgb_fx_load_settings(km_lab_active_profile());
    (void)chroma_reset_plan(&reset);
    nrf54lm20a_usb_debug_printf("[RGB] READY; output off; GCC cap=%u",CHROMA_GCC_LAB);
#ifdef NRF54LM20A_WIRELESS_FULL
    nrf54lm20a_usb_debug_printf("[RGB_RAIL] USB-only; normal PWM; original load limit; LCD disabled");
#endif
}
void rgb_lab_factory_reset(void)
{
    saved_restore_pending=false;rgb_lab_off();rgb_fx_load_settings(km_lab_active_profile());rgb_fx_reset_notice();boot_pending=ready;profile_pending=false;
}
void rgb_lab_profile_changed(unsigned int profile)
{
    if(!ready||!rgb_fx_select_profile(profile))return;
    rgb_lab_off();
    if(dfu_paused){dfu_resume_pending=true;boot_pending=false;profile_pending=false;}
    else{boot_pending=true;profile_pending=true;}
}
bool rgb_lab_dfu_paused(void)
{
    return dfu_paused;
}
static uint8_t address(unsigned int i){return i<2?addresses[i]:media;}
static uint8_t selected_from(unsigned int start)
{
    for(unsigned int i=start;i<3u;++i)if(scope&(1u<<i))return (uint8_t)i;
    return 3;
}
static unsigned int frame_count(void)
{
    return multi_mode?multi_count:chroma_static_count((uint8_t)(1u<<work_chip));
}
static uint8_t effective(uint8_t v){return static_mode?chroma_scale(v,brightness):v;}
static int frame_next_plan(void)
{
    pos=0;
    if(work_chip>=3u)return -EINVAL;
    switch(phase){
    case PREPARE:
        return chroma_frame_plan(&plan,work_chip,frame_count(),effective(r),effective(g),effective(b),false);
    case ENABLE:return chroma_static_enable_plan(&plan,work_chip);
    case UPDATE:return chroma_update_plan(&plan,work_chip);
    case VERIFY:
        return chroma_frame_plan(&plan,work_chip,frame_count(),effective(r),effective(g),effective(b),true);
    default:return -EINVAL;
    }
}
static int execute(uint8_t a,const struct chroma_op *o)
{
    uint8_t data[2]={o->reg,o->value};
    if(o->read){
        uint8_t v=0;
        int rc=i2c_write_read(bus,a,data,1,&v,1);
        if(!rc&&v!=o->value){
            nrf54lm20a_usb_debug_printf("[RGB] MISMATCH addr=%02x reg=%02x want=%02x got=%02x",a,o->reg,o->value,v);
            rc=-EIO;
        }
        return rc;
    }
    return i2c_write(bus,data,sizeof(data),a);
}
static void frame_complete(void)
{
    state=LIT;deadline=k_uptime_get()+(static_mode?60000:15000);
    if(static_mode)nrf54lm20a_usb_debug_printf("[RGB] STATIC scope=%u pixels=%u pct=%u rgb=%u,%u,%u",
        scope,chroma_static_count(scope),brightness,r,g,b);
    else nrf54lm20a_usb_debug_printf("[RGB] MULTI chip=%u pixels=%u pwm=%u,%u,%u",chip,multi_count,r,g,b);
}
void rgb_lab_request_saved_restore(void)
{
    if(ready)saved_restore_pending=true;
}
void rgb_lab_usb_epoch(bool retain,bool locked)
{
    if(!ready)return;
    struct rgb_resume_intent s={boot_pending,profile_pending,dfu_paused,dfu_resume_pending};
    s=rgb_resume_epoch(s,retain,locked,rgb_fx_resumable());
    boot_pending=s.boot_pending;profile_pending=s.profile_pending;
    dfu_paused=s.dfu_paused;dfu_resume_pending=s.dfu_resume_pending;
    rgb_lab_off();
}
void rgb_lab_service(bool link,bool idle,bool locked,bool retain)
{
    bool link_lost=link_up&&!link;
    link_up=link;
    if(!ready)return;
    if(state==FAULT&&!dark&&rgb_fx_quiet()){rgb_lab_off();return;}
    /* is_suspended() may change before the USB message increments epoch.
     * Capture before stopping here as well; repeated transitions are safe.
     * Actual VBUS removal / fault stays fail-dark. DFU pause stays owned
     * until explicit resume or VBUS removal, never automatically on wake. */
    if(link_lost)rgb_lab_usb_epoch(retain,locked);
    if(!retain){boot_pending=false;profile_pending=false;dfu_paused=false;dfu_resume_pending=false;}
    if(!rgb_fx_quiet()){if(!link||locked||dfu_paused||!retain)rgb_fx_stop();return;}
    if(!link||locked||dfu_paused||!retain){
        if(!rgb_lab_quiet())rgb_lab_off();
        return;
    }
    if(rgb_saved_restore_ready(saved_restore_pending,link,idle,locked,dfu_paused,retain,true,state==IDLE&&dark)){
        /* Link/mode/DFU/rail guards above and quiet worker are mandatory.
         * Reload durable settings after cold start or a new USB session. */
        rgb_fx_load_settings(km_lab_active_profile());
        saved_restore_pending=false;boot_pending=true;profile_pending=false;
        nrf54lm20a_usb_debug_printf("[RGB] POWER_ON_RESTORE P%u",km_lab_active_profile()+1);
    }
    if((rgb_fx_lock_active()||lamp_usb_active())&&(state==LIT||busy_state())){rgb_lab_off();return;}
    int64_t now=k_uptime_get();
    if(state==LIT){
        if(now>=deadline){
            nrf54lm20a_usb_debug_printf("[RGB] TIMEOUT mode=%u",static_mode?1u:multi_mode?2u:0u);
            rgb_lab_off();
        }
        return;
    }
    if(!busy_state()){
        if(((boot_pending&&(idle||profile_pending))||rgb_fx_lock_start_needed())&&state==IDLE&&dark&&rgb_fx_boot()){boot_pending=false;profile_pending=false;}
        return;
    }
    if(!idle){fail(-EBUSY);return;}
    if(!rgb_rail_allowed()){fail(-ECANCELED);return;}
    if(now<deadline)return;
    /* One I2C operation per pass. Preserve the proven reset / single-pixel path.
     * Multi-bank tests use the same prepare/enable sequence on each bank. */
    if(state==PROBING){
        uint8_t reg=0x60,val=0;
        int rc=rgb_probe_slot(probe_idx)?i2c_write_read(bus,addresses[probe_idx],&reg,1,&val,1):-ENODEV;
        if(!rc)ack|=(uint8_t)(1u<<probe_idx);
        if(++probe_idx==4){
            rc=chroma_media_address(addresses,ack,&media);
            nrf54lm20a_usb_debug_printf("[RGB] PROBE ack=%02x media=%02x rc=%d",ack,media,rc);
            if(rc){fail(rc);return;}
            if(only_probe){
#ifdef NRF54LM20A_WIRELESS_FULL
                rgb_lab_off();
#else
                state=IDLE;last_rc=0;
#endif
                return;
            }
            if(frame_mode()&&media!=addresses[3]){fail(-ENODEV);return;}
            state=RESETTING;reset_idx=0;pos=0;
        }
    }else if(state==RESETTING){
        int rc=execute(address(reset_idx),&reset.ops[pos]);
        if(rc){fail(rc);return;}
        if(++pos==reset.count){
            pos=0;
            if(++reset_idx==3){
                if(frame_mode()){
                    phase=PREPARE;work_chip=selected_from(0);
                    rc=frame_next_plan();if(rc){fail(rc);return;}
                }
                rc=power(true);if(rc){fail(rc);return;}
                state=PROGRAMMING;deadline=now+10;
            }
        }
    }else if(state==PROGRAMMING){
        int rc=execute(address(frame_mode()?work_chip:chip),&plan.ops[pos]);
        if(rc){
            if(frame_mode())nrf54lm20a_usb_debug_printf("[RGB] PHASE_FAIL chip=%u phase=%u op=%u rc=%d",work_chip,phase,(unsigned int)pos,rc);
            fail(rc);return;
        }
        if(++pos==plan.count){
            if(frame_mode()){
                if(phase==PREPARE){
                    nrf54lm20a_usb_debug_printf("[RGB] PWM chip=%u pixels=%u rgb=%u,%u,%u",work_chip,frame_count(),effective(r),effective(g),effective(b));
                    phase=ENABLE;
                }else if(phase==ENABLE){
                    nrf54lm20a_usb_debug_printf("[RGB] ENABLE chip=%u addr=%02x SSD=1 GCC=%u",work_chip,address(work_chip),CHROMA_GCC_LAB);
                    phase=UPDATE;
                    /* Do not latch until SSD=1 has had time to take effect. */
                    deadline=k_uptime_get()+10;
                }else if(phase==UPDATE){
                    nrf54lm20a_usb_debug_printf("[RGB] UPDATE chip=%u rc=0",work_chip);
                    phase=VERIFY;deadline=k_uptime_get()+2;
                }else{
                    nrf54lm20a_usb_debug_printf("[RGB] VERIFY chip=%u pixels=%u rc=0",work_chip,frame_count());
                    work_chip=selected_from((unsigned int)work_chip+1u);
                    if(work_chip>=3u){frame_complete();return;}
                    phase=PREPARE;
                }
                rc=frame_next_plan();if(rc)fail(rc);
            }else{
                state=LIT;deadline=k_uptime_get()+15000;
                nrf54lm20a_usb_debug_printf("[RGB] LIT chip=%u SW=%u group=%u rgb=%u,%u,%u",chip,sw,group,r,g,b);
            }
        }
    }
}
static void reply(uint8_t cmd,int rc,uint8_t out[32])
{
    memset(out,0,32);out[0]='R';out[1]='G';out[2]=1;out[3]=cmd;out[4]=state;
    out[5]=(ready?1u:0u)|(dark?2u:0u)|(busy_state()?4u:0u)|(state==LIT?8u:0u);
    out[6]=ack;out[7]=media;out[8]=chip;out[9]=sw;out[10]=group;
    out[11]=r;out[12]=g;out[13]=b;out[14]=CHROMA_GCC_LAB;
    if(static_mode){
        out[8]=255;out[9]=scope;out[10]=brightness;out[15]=1;
        sys_put_le16((uint16_t)chroma_static_count(scope),out+28);
    }else if(multi_mode){
        out[8]=chip;out[9]=multi_count;out[10]=0;out[15]=2;
        sys_put_le16(multi_count,out+28);
    }
    if(!rgb_fx_quiet()){
        bool running=rgb_fx_running();out[4]=running?LIT:PROGRAMMING;
        out[5]=(ready?1u:0u)|(running?8u:4u);out[15]=3;
    }
    out[30]=CHROMA_STATIC_MAX_PERCENT;out[31]=1; /* legacy capability unchanged */
    sys_put_le32((uint32_t)rc,out+16);sys_put_le32((uint32_t)last_rc,out+20);
    if(state==LIT){
        int64_t remaining=deadline-k_uptime_get();
        if(remaining>0)sys_put_le32((uint32_t)remaining,out+24);
    }
}
static int dfu_pause_api(const uint8_t *q,size_t len,uint8_t out[32],bool locked)
{
    uint8_t op=len>=3u?q[2]:255u;int rc=0;
    if(op>2u)rc=-EINVAL;
    else if(op&&(!link_up||locked))rc=-EBUSY; /* allow recovery DFU when RGB hardware is unavailable but dark */
    else if(op==1u){
        if(!dfu_paused){
            dfu_resume_pending=boot_pending||rgb_fx_resumable();
            dfu_paused=true;boot_pending=false;profile_pending=false;
        }
        rgb_lab_off();
    }else if(op==2u&&dfu_paused){
        if(!rgb_lab_quiet())rc=-EBUSY;
        else{dfu_paused=false;boot_pending=dfu_resume_pending;dfu_resume_pending=false;}
    }
    memset(out,0,32);out[0]='R';out[1]='P';out[2]=1;out[3]=RGB_FX_DFU_PAUSE;
    out[4]=dfu_paused;out[5]=rgb_lab_quiet();
    sys_put_le32((uint32_t)rc,out+16);return 1;
}
int rgb_lab_api(const uint8_t *q,size_t len,uint8_t out[32],bool idle,bool locked)
{
    if(!q||!out||len<2||len>32||q[0]!=0xfa||q[1]<RGB_INFO||q[1]>RGB_FX_DFU_PAUSE)return -EINVAL;
    if(q[1]==RGB_FX_DFU_PAUSE)return dfu_pause_api(q,len,out,locked);
    if(q[1]>=RGB_FX_POWER_GET){
        int result=rgb_fx_api(q,len,out,ready&&link_up&&!locked&&!dfu_paused,idle);
        if(result==1&&q[1]==RGB_FX_SETTINGS&&len>=3u&&q[2]==2u&&!sys_get_le32(out+16)){
            saved_restore_pending=false;rgb_lab_off();boot_pending=true;
        }
        return result;
    }
    if(q[1]>=RGB_FX_SET){
        int result=rgb_fx_api(q,len,out,ready&&link_up&&!locked&&!dfu_paused,idle&&rgb_lab_quiet());
        /* A rejected or stale command must not cancel a queued profile start. */
        if(q[1]==RGB_FX_SET&&result==1&&!sys_get_le32(out+16)){saved_restore_pending=false;boot_pending=false;profile_pending=false;}
        return result;
    }
    if(q[1]!=RGB_INFO&&!locked&&!dfu_paused&&(q[1]!=RGB_OFF||rgb_fx_profile_guard(q,len)||len<32u||q[30]!=0xa9u)){saved_restore_pending=false;boot_pending=false;profile_pending=false;}
    int rc=0;uint8_t cmd=q[1];
    if(cmd==RGB_INFO){}
    else if(cmd==RGB_OFF){
        if(len==32u&&q[30]==0xa9u&&!rgb_fx_profile_guard(q,len))rc=-ESTALE;
        else if(!configured)rc=-ENODEV;else {if(!locked&&!dfu_paused)rgb_fx_user_off();if(locked||dfu_paused||(!rgb_fx_lock_active()&&!lamp_usb_active()))rgb_lab_off();rc=last_rc;}
    }else if(rgb_fx_lock_active()||lamp_usb_active())rc=-EBUSY;
    else if(!ready)rc=-ENODEV;
    else if(!link_up||!idle||locked||dfu_paused||busy_state()||!rgb_fx_quiet())rc=-EBUSY;
    else if(cmd==RGB_PIXEL&&(len<8||q[2]>2||chroma_pixel_plan(&plan,q[2]==2?6:12,q[3],q[4],q[5],q[6],q[7])))rc=-EINVAL;
    else if(cmd==RGB_STATIC&&(len<7||!chroma_static_count(q[2])||
            chroma_static_plan(&plan,0,q[3],q[4],q[5],q[6])))rc=-EINVAL;
    else if(cmd==RGB_STATIC&&chroma_static_load(q[2],q[3],q[4],q[5],q[6])>CHROMA_LED_LOAD_LIMIT){
        rc=-ERANGE;
        nrf54lm20a_usb_debug_printf("[RGB] LOAD_LIMIT requested=%u limit=%u",
            (unsigned int)chroma_static_load(q[2],q[3],q[4],q[5],q[6]),CHROMA_LED_LOAD_LIMIT);
    }
    else if(cmd==RGB_MULTI&&(len<7||q[2]>2||!chroma_multi_count_valid(q[3])||
            chroma_frame_plan(&plan,q[2],q[3],q[4],q[5],q[6],false)))rc=-EINVAL;
    else{
        rgb_lab_off();
        if(!dark)rc=last_rc?last_rc:-EIO;
        else{
            only_probe=cmd==RGB_PROBE;ack=media=probe_idx=0;last_rc=0;
            if(cmd==RGB_STATIC){
                static_mode=true;scope=q[2];r=q[3];g=q[4];b=q[5];brightness=q[6];
                nrf54lm20a_usb_debug_printf("[RGB] STATIC_BEGIN scope=%u rgb=%u,%u,%u pct=%u",scope,r,g,b,brightness);
            }else if(cmd==RGB_MULTI){
                multi_mode=true;chip=q[2];scope=(uint8_t)(1u<<chip);multi_count=q[3];r=q[4];g=q[5];b=q[6];
                nrf54lm20a_usb_debug_printf("[RGB] MULTI_BEGIN chip=%u pixels=%u pwm=%u,%u,%u",chip,multi_count,r,g,b);
            }else if(cmd==RGB_PIXEL){chip=q[2];sw=q[3];group=q[4];r=q[5];g=q[6];b=q[7];}
#ifdef NRF54LM20A_WIRELESS_FULL
            dark=false; /* boost ownership includes probing with SDB low */
            rc=rgb_rail_on();
            if(rc)fail(rc);
            else {state=PROBING;deadline=k_uptime_get()+10;}
#else
            state=PROBING;deadline=k_uptime_get()+10;
#endif
        }
    }
    reply(cmd,rc,out);return 1;
}

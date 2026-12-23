/* Dedicated low-priority worker. Legacy diagnostic and fast engine never own
 * the bus or SDB simultaneously. Main loop never waits for I2C or worker. */
#include "rgb_fx_lab.h"
#include "lamp_usb.h"
#include "wireless_rgb_rail.h"
#include "rgb_fx.h"
#include "rgb_profile.h"
#include "rgb_physical_map.h"
#include "chroma.h"
#include "debug_hid.h"
#include "keymap_nv.h"
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#define NODE DT_NODELABEL(rgb_lab)
static const struct device *const bus=DEVICE_DT_GET(DT_PHANDLE(NODE,bus));
static const struct gpio_dt_spec sdb=GPIO_DT_SPEC_GET(NODE,enable_gpios);
static const uint8_t addresses[]={DT_PROP_BY_IDX(NODE,addresses,0),DT_PROP_BY_IDX(NODE,addresses,1),
    DT_PROP_BY_IDX(NODE,addresses,2),DT_PROP_BY_IDX(NODE,addresses,3)};
static uint8_t bank[3];
enum {FX_IDLE,FX_STARTING,FX_RUNNING,FX_STOPPING,FX_UNSAFE};
static struct k_spinlock guard;
static atomic_t cancelled;
K_SEM_DEFINE(wake,0,1);
static unsigned int state;
static struct fx_config config;
static struct fx_scene scene,snapshot;
static struct fx_image desired,committed;
static struct chroma_plan reset;
static uint32_t held[FX_S],frames;
static uint16_t frame_ms,overruns;
static int last_error;
/* Key scan only queues rising edges, never computes spatial distances.
 * The worker owns resolved wave origins and their lifetimes. */
static struct fx_press_event pending[FX_RIPPLE_CAP],batch[FX_RIPPLE_CAP];
static unsigned int pending_count;
static uint32_t pending_dropped,ripple_generation;
static struct fx_ripple_bank ripples;
/* Independent overlay bank and queue: general mode changes never clear these. */
struct queued_keypress {struct fx_press_event press;struct fx_keypress_config cfg;};
static struct queued_keypress key_pending[FX_RIPPLE_CAP],key_batch[FX_RIPPLE_CAP];
static struct fx_keypress_bank key_bank;
static struct fx_keypress_config keypress={1,1,2,255,255,255};
static unsigned int key_pending_count;
static uint32_t key_generation,key_dropped,key_pool_dropped;
static uint8_t key_active;
static bool rgb_enabled=true,factory_notice;
static struct fx_scene settings_scene;
static uint8_t settings_data[FX_SETTINGS_BYTES];
static bool clock_fast;
static struct fx_power_config power={60,1000,300,15};
static bool reverse_wave,stats_limited;
static int64_t last_activity;
static uint32_t ripple_pool_dropped;
static uint16_t effective_q8,avg_fps100,avg_ms10,max_ms;
static uint8_t power_state,actual_fast;
static bool settings_saved,shared_saved;
static struct fx_profiles profiles;
static uint32_t profile_revision;
/* Main loop owns durable palette; worker receives a coherent painted map. */
static uint8_t lock_colors[3][3]={{4,4,4},{4,4,4},{4,4,4}};
static uint8_t lock_targets[FX_S][FX_R],lock_mask;
static bool lock_active;
static bool channel_active,channel_on;
static uint8_t channel_r,channel_s;
void rgb_fx_channel_indicator(bool active,bool on,uint8_t r,uint8_t s)
{
    if(r>=FX_R||s>=FX_S)active=false;
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool changed=channel_active!=active||channel_on!=on||channel_r!=r||channel_s!=s;
    channel_active=active;channel_on=on;channel_r=r;channel_s=s;
    k_spin_unlock(&guard,k);
    if(changed)k_sem_give(&wake);
}
void rgb_fx_host_changed(void){k_sem_give(&wake); }
static bool lock_valid(const uint8_t c[3])
{
    return c[0]<5u&&c[1]<5u&&c[2]<5u;
}
void rgb_fx_lock_sync(unsigned int profile,uint8_t mask,uint8_t targets[FX_S][FX_R])
{
    uint8_t next[FX_S][FX_R]={{0}};bool active=false;
    if(profile<3u)for(unsigned int s=0;s<FX_S;++s)for(unsigned int r=0;r<FX_R;++r)
        if(targets[s][r]){next[s][r]=lock_colors[profile][targets[s][r]-1u]+1u;active=true;}
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool changed=memcmp(next,lock_targets,sizeof(next))!=0;
    memcpy(lock_targets,next,sizeof(next));lock_active=active;lock_mask=mask;
    k_spin_unlock(&guard,k);
    if(changed)k_sem_give(&wake);
}
bool rgb_fx_lock_active(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);bool active=lock_active||channel_active;k_spin_unlock(&guard,k);
    return active;
}
bool rgb_fx_lock_start_needed(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool active=(lock_active||channel_active||lamp_usb_active())&&state==FX_IDLE&&!last_error;
    k_spin_unlock(&guard,k);return active;
}
int rgb_fx_lock_api(const uint8_t *q,size_t len,uint8_t out[32],bool can_save)
{
    uint8_t p=len>=4u?q[3]:0u,op=len>=3u?q[2]:255u;int rc=0;
    if(p<1u||p>3u||op>1u)rc=-EINVAL;
    else if(op==1u){
        if(len<7u||!lock_valid(q+4))rc=-EINVAL;
        else if(!can_save)rc=-EBUSY;
        else if(memcmp(lock_colors[p-1u],q+4,3)){
            rc=km_nv_lock_write(p-1u,q+4);
            if(!rc)memcpy(lock_colors[p-1u],q+4,3);
        }
    }
    memset(out,0,32);memcpy(out,"LK\x01",3);out[3]=RGB_LOCK_CONFIG;out[4]=p;
    if(p>=1u&&p<=3u)memcpy(out+5,lock_colors[p-1u],3);
    out[8]=lock_mask;out[9]=100u;out[10]=lamp_usb_active()?2u:1u;sys_put_le32((uint32_t)rc,out+16);
    return 1;
}
static void decode_power(struct fx_power_config *p,const uint8_t d[7])
{
    p->timeout=sys_get_le16(d);p->standby_pct=d[2];
    p->down_ms=sys_get_le16(d+3);p->up_ms=sys_get_le16(d+5);
}
static void install_settings(const struct fx_saved *s,bool saved)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    config=s->general;power=s->power;keypress=s->keypress;rgb_enabled=s->enabled!=0;
    reverse_wave=s->reverse!=0;scene=settings_scene;settings_saved=saved;
    ++ripple_generation;++key_generation;pending_count=key_pending_count=0;
    pending_dropped=ripple_pool_dropped=key_dropped=key_pool_dropped=0;key_active=0;
    last_activity=k_uptime_get();
    k_spin_unlock(&guard,k);
}
static struct fx_saved current_settings(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    struct fx_saved s={config,power,keypress,rgb_enabled,reverse_wave};
    k_spin_unlock(&guard,k);return s;
}
static bool same_power(const struct fx_power_config *a,const struct fx_power_config *b)
{
    return a->timeout==b->timeout&&a->standby_pct==b->standby_pct&&a->down_ms==b->down_ms&&a->up_ms==b->up_ms;
}
static int save_shared(const struct fx_power_config *p)
{
    /* Always establish v29 shared record on explicit Save, even if a
     * legacy v26 epoch-zero power record supplied the identical value. */
    uint8_t d[7];sys_put_le16(p->timeout,d);d[2]=p->standby_pct;
    sys_put_le16(p->down_ms,d+3);sys_put_le16(p->up_ms,d+5);
    return km_nv_rgb_shared_write(d);
}
static void capture_active(void)
{
    struct fx_saved s=current_settings();
    fx_profiles_capture(&profiles,&s,&scene,settings_saved);
}
static int save_settings(const struct fx_saved *s,const struct fx_scene *custom)
{
    /* One main-loop owner serializes config, profile changes and ZMS.
     * Save current profile plus shared standby; never write on switching. */
    int rc=save_shared(&s->power);
    if(rc)return rc;
    shared_saved=true;
    fx_settings_pack(settings_data,s,custom);
    rc=km_nv_rgb_profile_write(profiles.active,settings_data,sizeof(settings_data));
    return rc;
}
void rgb_fx_load_settings(unsigned int profile)
{
    for(unsigned int p=0;p<3u;++p){
        uint8_t c[3];
        if(!km_nv_lock_read(p,c)&&lock_valid(c))memcpy(lock_colors[p],c,3);
        else memset(lock_colors[p],4,3);
    }
    struct fx_saved s;fx_settings_defaults(&s,&settings_scene);
    int rc=km_nv_rgb_full_read(settings_data,sizeof(settings_data));
    bool legacy=!rc&&fx_settings_unpack(settings_data,&s,&settings_scene);
    bool standby_legacy=legacy;
    if(!legacy){
        fx_settings_defaults(&s,&settings_scene);
        if(rc==-ENOENT){
            uint8_t d[7];struct fx_power_config p;
            if(!km_nv_rgb_read(d)){decode_power(&p,d);if(fx_power_valid(&p)){s.power=p;standby_legacy=true;}}
        }
    }
    struct fx_power_config shared=s.power;
    fx_settings_pack(settings_data,&s,&settings_scene);
    fx_profiles_seed(&profiles,settings_data,profile,legacy);
    uint8_t d[7];rc=km_nv_rgb_shared_read(d);shared_saved=false;
    if(!rc){
        struct fx_power_config p;decode_power(&p,d);
        if(fx_power_valid(&p)){shared=p;shared_saved=true;}
        else shared=(struct fx_power_config){60,1000,300,15};
    }else if(rc==-ENOENT)shared_saved=standby_legacy;
    else shared=(struct fx_power_config){60,1000,300,15};
    for(unsigned int i=0;i<FX_PROFILE_COUNT;++i){
        rc=km_nv_rgb_profile_read(i,settings_data,sizeof(settings_data));
        if(!rc&&fx_settings_unpack(settings_data,&s,&settings_scene)){
            memcpy(profiles.data[i],settings_data,sizeof(settings_data));profiles.saved_mask|=(uint8_t)(1u<<i);
        }else if(rc!=-ENOENT){
            fx_settings_defaults(&s,&settings_scene);
            fx_settings_pack(profiles.data[i],&s,&settings_scene);profiles.saved_mask&=(uint8_t)~(1u<<i);
        }
    }
    (void)fx_profiles_restore(&profiles,profiles.active,&s,&settings_scene,&shared);
    ++profile_revision;install_settings(&s,(profiles.saved_mask&(1u<<profiles.active))!=0);
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    RGB_EVENT_LOG("[RGB_FX] SETTINGS P%u enabled=%u mode=%u pct=%u saved=%u",
        (unsigned)profiles.active+1u,(unsigned)s.enabled,(unsigned)s.general.mode,
        (unsigned)s.general.pct,(unsigned)((profiles.saved_mask&(1u<<profiles.active))!=0));
#endif
}
bool rgb_fx_select_profile(unsigned int profile)
{
    if(profile>=FX_PROFILE_COUNT||profile==profiles.active)return false;
    capture_active();
    struct fx_saved s;struct fx_power_config shared=power;
    if(!fx_profiles_restore(&profiles,profile,&s,&settings_scene,&shared))return false;
    rgb_fx_stop();++profile_revision;
    install_settings(&s,(profiles.saved_mask&(1u<<profile))!=0);
    return true;
}
bool rgb_fx_profile_guard(const uint8_t *q,size_t len)
{
    return len==32u&&q[30]==0xa9u&&q[31]==profiles.active+1u;
}
static bool profile_mutation(const uint8_t *q,size_t len)
{
    return q[1]==RGB_FX_SET||q[1]==RGB_FX_PIXEL||q[1]==RGB_FX_BIND||q[1]==RGB_FX_POWER_SET||
        ((q[1]==RGB_FX_KEYPRESS||q[1]==RGB_FX_SETTINGS)&&len>=3u&&q[2]);
}
static int save_all_profiles(void)
{
    capture_active();
    int rc=save_shared(&power);
    if(rc)return rc;
    shared_saved=true;
    /* Independent records: completed writes remain durable if a later one fails. */
    for(unsigned int i=0;i<FX_PROFILE_COUNT;++i){
        rc=km_nv_rgb_profile_write(i,profiles.data[i],FX_SETTINGS_BYTES);
        if(rc)break;
        profiles.saved_mask|=(uint8_t)(1u<<i);
    }
    settings_saved=(profiles.saved_mask&(1u<<profiles.active))!=0;
    return rc;
}
static void start_session(const struct fx_config *next,int64_t now)
{
    atomic_clear(&cancelled);memset(scene.press,0,sizeof(scene.press));
    frames=0;frame_ms=overruns=0;last_error=0;state=FX_STARTING;
    avg_fps100=avg_ms10=max_ms=0;actual_fast=0;effective_q8=0;power_state=0;stats_limited=false;
    config=*next;last_activity=now;++ripple_generation;++key_generation;pending_count=key_pending_count=0;pending_dropped=ripple_pool_dropped=key_dropped=key_pool_dropped=0;key_active=0;
}
bool rgb_fx_boot(void)
{
    int64_t now=k_uptime_get();
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool ready=state==FX_IDLE,launch=ready&&(rgb_enabled||lock_active||channel_active||lamp_usb_active());
    struct fx_config next=config;
    if(launch)start_session(&next,now);
    k_spin_unlock(&guard,k);
    if(launch)k_sem_give(&wake);
    return ready; /* saved Off consumes boot request without driving SDB */
}
bool rgb_fx_quiet(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);bool q=state==FX_IDLE;k_spin_unlock(&guard,k);return q;
}
bool rgb_fx_resumable(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool q=state==FX_STARTING||state==FX_RUNNING;
    k_spin_unlock(&guard,k);return q;
}
bool rgb_fx_running(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);bool q=state==FX_RUNNING;k_spin_unlock(&guard,k);return q;
}
void rgb_fx_stop(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool active=state!=FX_IDLE;
    if(active){atomic_set(&cancelled,1);if(state!=FX_UNSAFE)state=FX_STOPPING;}
    k_spin_unlock(&guard,k);
    if(active)k_sem_give(&wake);
}
void rgb_fx_reset_notice(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);factory_notice=true;k_spin_unlock(&guard,k);
}
void rgb_fx_user_off(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    if(rgb_enabled){rgb_enabled=false;settings_saved=false;}
    factory_notice=false;bool keep=lock_active||channel_active||lamp_usb_active();
    k_spin_unlock(&guard,k);
    if(keep)k_sem_give(&wake);else rgb_fx_stop();
}
void rgb_fx_keys(const uint32_t stable[8])
{
    int64_t when=k_uptime_get();uint32_t at=(uint32_t)when;
    k_spinlock_key_t k=k_spin_lock(&guard);
    for(unsigned int s=0;s<FX_S;++s){
        uint32_t down=stable[s]&~held[s];held[s]=stable[s];
        if(stable[s])last_activity=when; /* held physical key also prevents standby */
        if(state==FX_RUNNING||state==FX_STARTING)
            for(unsigned int r=0;r<FX_R;++r)if(down&BIT(r)){
                scene.press[s][r]=at?at:1u;
                if(keypress.enabled&&!(r==16u&&s<4u)){
                    if(key_pending_count<FX_RIPPLE_CAP)
                        key_pending[key_pending_count++]=(struct queued_keypress){{at,(uint8_t)r,(uint8_t)s},keypress};
                    else if(key_dropped<UINT32_MAX)++key_dropped;
                }
                if(config.mode==FX_RIPPLE&&!(r==16u&&s<4u)){
                    if(pending_count<FX_RIPPLE_CAP)
                        pending[pending_count++]=(struct fx_press_event){at,(uint8_t)r,(uint8_t)s};
                    else if(pending_dropped<UINT32_MAX)++pending_dropped;
                }
            }
    }
    k_spin_unlock(&guard,k);
}
static int wr(uint8_t a,uint8_t reg,uint8_t v)
{
    if(atomic_get(&cancelled)||!rgb_rail_allowed())return -ECANCELED;
    uint8_t d[]={reg,v};return i2c_write(bus,d,sizeof(d),a);
}
static int rd(uint8_t a,uint8_t reg,uint8_t *v)
{
    if(atomic_get(&cancelled)||!rgb_rail_allowed())return -ECANCELED;
    return i2c_write_read(bus,a,&reg,1,v,1);
}
static int check(uint8_t a,uint8_t reg,uint8_t want)
{
    uint8_t v=0;int rc=rd(a,reg,&v);return rc?rc:v==want?0:-EIO;
}
static int page(uint8_t a,uint8_t pg)
{
    int rc=wr(a,0xff,0xc5);return rc?rc:wr(a,0xfe,pg);
}
static int burst(uint8_t a,uint8_t reg,const uint8_t *v,unsigned int n)
{
    uint8_t d[37];
    if(!n||n>36u)return -EINVAL;
    if(atomic_get(&cancelled)||!rgb_rail_allowed())return -ECANCELED;
    d[0]=reg;memcpy(d+1,v,n);return i2c_write(bus,d,n+1u,a);
}
static int bus_clock(bool fast)
{
    return i2c_configure(bus,I2C_MODE_CONTROLLER|I2C_SPEED_SET(fast?I2C_SPEED_FAST:I2C_SPEED_STANDARD));
}
static int start_hw(bool fast)
{
    if(!rgb_physical_map_valid())return -EINVAL;
    int rc=gpio_pin_set_dt(&sdb,0);if(rc)return rc;
    rc=rgb_rail_on();if(rc)return rc;
    k_msleep(10);
    if(atomic_get(&cancelled))return -ECANCELED;
    clock_fast=fast; /* restore even if fast configure fails */
    if(fast){rc=bus_clock(true);if(rc)return rc;}
    uint8_t ack=0,v=0,media=0;
    for(unsigned int i=0;i<4u;++i){
        if(!rgb_probe_slot(i))continue;
        rc=rd(addresses[i],0x60,&v);
        if(!rc)ack|=(uint8_t)BIT(i);
        else if(atomic_get(&cancelled))return -ECANCELED;
    }
    rc=chroma_media_address(addresses,ack,&media);
#ifdef NRF54LM20A_WIRELESS_FULL
    nrf54lm20a_usb_debug_printf("[RGB_FX] PROBE ack=%02x media=%02x rc=%d",ack,media,rc);
#endif
    if(rc||media!=addresses[3])return rc?rc:-ENODEV;
    bank[0]=addresses[0];bank[1]=addresses[1];bank[2]=media;
    rc=chroma_reset_plan(&reset);if(rc)return rc;
    for(unsigned int i=0;i<3u;++i)
        for(size_t j=0;j<reset.count;++j){
            const struct chroma_op *o=&reset.ops[j];
            rc=o->read?check(bank[i],o->reg,o->value):wr(bank[i],o->reg,o->value);
            if(rc)return rc;
        }
    if(atomic_get(&cancelled)||!rgb_rail_allowed())return -ECANCELED;
    rc=gpio_pin_set_dt(&sdb,1);if(rc)return rc;
    k_msleep(10);
    uint8_t scaling[18];memset(scaling,255,sizeof(scaling));
    for(unsigned int i=0;i<3u;++i){
        uint8_t a=bank[i],mode=i==2u?0xb2u:0x02u;
        if((rc=page(a,1))||(rc=wr(a,0x60,mode))||
           (rc=wr(a,0x61,CHROMA_GCC_LAB))||(rc=burst(a,0x49,scaling,sizeof(scaling)))||
           (rc=wr(a,0x60,(uint8_t)(mode|1u))))return rc;
    }
    k_msleep(10); /* preserve SSD-before-Update guard */
    for(unsigned int i=0;i<3u;++i){
        uint8_t a=bank[i];uint8_t mode=i==2u?0xb3u:0x03u;
        if((rc=page(a,1))||(rc=check(a,0x60,mode))||(rc=check(a,0x61,CHROMA_GCC_LAB)))return rc;
        for(unsigned int j=0;j<18u;++j)if((rc=check(a,(uint8_t)(0x49u+j),255u)))return rc;
    }
    memset(&committed,0,sizeof(committed));return 0;
}
static bool row_dirty(unsigned int chip,unsigned int row,bool first)
{
    return first||memcmp(desired.row[chip][row],committed.row[chip][row],fx_row_bytes(chip))!=0;
}
static int flush(bool first)
{
    uint8_t dirty=0;int rc;
    /* Page 0: CS1..14; page 1: CS15..18. U16 gaps are reserved:
     * write its nine valid bytes per row only. PWM low nibbles stay zero. */
    for(unsigned int i=0;i<3u;++i){
        unsigned int n=fx_row_bytes(i);
        for(unsigned int pg=0;pg<2u;++pg){
            unsigned int start=pg?14u:0u,end=pg?18u:14u;
            bool selected=false;
            for(unsigned int row=start;row<end;){
                if(!row_dirty(i,row,first)){++row;continue;}
                if(!selected){rc=page(bank[i],(uint8_t)pg);if(rc)return rc;selected=true;}
                unsigned int rows=1;
                if(i!=2u&&row+1u<end&&row_dirty(i,row+1u,first))rows=2;
                /* Copy the two C array rows explicitly into a bounded burst. */
                uint8_t data[36];memcpy(data,desired.row[i][row],n);
                if(rows==2u)memcpy(data+n,desired.row[i][row+1u],n);
                rc=burst(bank[i],(uint8_t)(1u+18u*(row-start)),data,n*rows);
                if(rc)return rc;
                dirty|=(uint8_t)BIT(i);row+=rows;
            }
        }
    }
    /* Stage all chips before sequential latching; hardware has no common latch.
     * Apply reductions first, so intermediate aggregate load also stays bounded. */
    for(unsigned int pass=0;pass<2u;++pass)
        for(unsigned int i=0;i<3u;++i)if(dirty&BIT(i)){
            bool increases=fx_chip_load(&desired,i)>fx_chip_load(&committed,i);
            if(increases!=(pass==1u))continue;
            if((rc=page(bank[i],1))||(rc=wr(bank[i],0xfd,0)))return rc;
        }
    committed=desired;return 0;
}
static void safe_off(int err)
{
    if(err==-ECANCELED)err=0;
    if(err)RGB_EVENT_LOG("[RGB_FX] FAIL rc=%d",err);
    for(;;){
        int rc=gpio_pin_set_dt(&sdb,0);
        int rail_rc=rgb_rail_off();if(!rc)rc=rail_rc;
        if(!rc&&clock_fast){rc=bus_clock(false);if(!rc)clock_fast=false;}
        k_spinlock_key_t k=k_spin_lock(&guard);
        if(!rc){
            last_error=err;state=FX_IDLE;actual_fast=0;effective_q8=0;power_state=0;key_active=0;key_pending_count=0;
            k_spin_unlock(&guard,k);
            break;
        }
        last_error=rc;state=FX_UNSAFE;k_spin_unlock(&guard,k);
        if(!err)err=rc;
        k_msleep(100); /* do not release ownership unless SDB/clock are safe */
    }
    RGB_EVENT_LOG("[RGB_FX] OFF rc=%d",err);
}
static void worker(void *a,void *b,void *c)
{
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){
        k_sem_take(&wake,K_FOREVER);
        k_spinlock_key_t k=k_spin_lock(&guard);
        bool active=state==FX_STARTING||state==FX_STOPPING;
        bool fast=config.fast!=0,notice=state==FX_STARTING&&!atomic_get(&cancelled)&&factory_notice;
        if(notice)factory_notice=false;
        k_spin_unlock(&guard,k);
        if(!active)continue;
        int rc=atomic_get(&cancelled)?-ECANCELED:start_hw(fast);
        if(rc){safe_off(rc);continue;}
        uint32_t phase=0,phase_at=k_uptime_get_32(),wave_gen=UINT32_MAX,key_gen=UINT32_MAX;
        uint32_t stats_at=phase_at,stat_count=0,stat_ms=0,stat_max=0,notice_at=phase_at;
        unsigned int old_period=8000,old_mode=FX_OFF,old_fps=0,frac=0;
        bool old_reverse=false,first=true,diag_host=false;
        uint32_t diag_at=0,diag_info_at=0,diag_seq=0;
        int64_t due=k_uptime_get();
        struct fx_fade fade={0,0,phase_at,0};
        for(;;){
            int64_t begin=k_uptime_get();
            struct fx_config cfg;struct fx_power_config p;uint32_t gen,kg;int64_t activity;unsigned int events,key_events;bool reverse,key_on;
            k=k_spin_lock(&guard);
            cfg=config;p=power;reverse=reverse_wave;activity=last_activity;snapshot=scene;gen=ripple_generation;
            events=pending_count;memcpy(batch,pending,events*sizeof(batch[0]));
            pending_count=0;kg=key_generation;key_on=keypress.enabled!=0;
            key_events=key_pending_count;memcpy(key_batch,key_pending,key_events*sizeof(key_batch[0]));key_pending_count=0;
            uint8_t lock_frame[FX_S][FX_R];memcpy(lock_frame,lock_targets,sizeof(lock_frame));
            bool general_on=rgb_enabled,lock_on=lock_active;
            bool channel_visible=channel_active,channel_blue=channel_on;
            uint8_t cr=channel_r,cs=channel_s;
            bool stop=atomic_get(&cancelled);
            k_spin_unlock(&guard,k);
            bool host_on=lamp_usb_active();
            if(stop||(!general_on&&!lock_on&&!host_on&&!channel_visible)||!rgb_rail_allowed()){rc=0;break;}
            /* Reconfigure only between complete I2C frames; preserve the latched
             * image, phase and event bank. Any failure follows fail-dark cleanup. */
            if((cfg.fast!=0)!=fast){
                if(cfg.fast)clock_fast=true;
                rc=bus_clock(cfg.fast!=0);if(rc)break;
                fast=cfg.fast!=0;clock_fast=fast;
            }
            uint32_t now=k_uptime_get_32();
            if(first||old_mode!=cfg.mode)phase=0;
            else phase=fx_phase_step(phase,now-phase_at,old_period,old_mode==FX_WAVE&&old_reverse);
            phase_at=now;old_period=cfg.period;old_mode=cfg.mode;old_reverse=reverse;
            bool standby=p.timeout&&k_uptime_get()-activity>=(int64_t)p.timeout*1000;
            uint16_t normal=cfg.mode==FX_OFF?0:(uint16_t)cfg.pct*256u;
            uint16_t target=standby?MIN(normal,(uint16_t)p.standby_pct*256u):normal;
            if(first)fade=(struct fx_fade){target,target,now,0};
            else fx_fade_target(&fade,target,target<fx_fade_value(&fade,now)?p.down_ms:p.up_ms,now);
            uint16_t effective=fx_fade_value(&fade,now);
            if(effective==target&&now-fade.at>=fade.duration){fade.from=target;fade.duration=0;}
            uint8_t ps=standby?(effective==target?2u:1u):(effective==target?0u:3u);
            if(first||wave_gen!=gen){memset(&ripples,0,sizeof(ripples));wave_gen=gen;}
            if(cfg.mode==FX_RIPPLE){
                fx_ripple_prune(&ripples,now);
                for(unsigned int i=0;i<events;++i)(void)fx_ripple_add(&ripples,&snapshot,batch[i],now);
            }
            if(first||key_gen!=kg){memset(&key_bank,0,sizeof(key_bank));key_gen=kg;}
            fx_keypress_prune(&key_bank,now);
            if(key_on)for(unsigned int i=0;i<key_events;++i)
                (void)fx_keypress_add(&key_bank,&snapshot,&key_batch[i].cfg,key_batch[i].press,now);
            /* Three short white pulses only after successful factory reset,
             * with the same final aggregate current limiter as ordinary FX. */
            uint32_t notice_age=now-notice_at;
            /* Host frames are complete, already rendered; skip native pixel work.
             * Phase, event expiry and factory notice still track elapsed time. */
            uint32_t host_seq=0;
            bool host_frame=lamp_usb_snapshot(&desired,&host_seq);
            bool diag_sample=host_frame&&(!diag_host||(now-diag_at>=100u&&host_seq!=diag_seq));
            uint32_t diag_in[LAMP_DIAG_POINTS];
            if(diag_sample)lamp_usb_diag_colors(&desired,diag_in);
            if(host_frame){
                if(notice&&notice_age>=1200u){notice=false;phase=0;phase_at=now;}
            }else if(notice&&notice_age<1200u){
                struct fx_config white={FX_STATIC,7,80,255,255,255,cfg.fps,cfg.fast,8000};
                fx_render_phase(&desired,&snapshot,&ripples,&white,now,0,
                    notice_age%400u<200u?80u*256u:0);
            }else{
                if(notice){notice=false;phase=0;phase_at=now;}
                fx_render_phase(&desired,&snapshot,&ripples,&cfg,now,phase,cfg.mode==FX_OFF?0:effective);
                /* Overlay remains independently live when background is OFF.
                 * Keypress speed is captured per event; it never changes cfg. */
                if(key_on)fx_keypress_mix(&desired,&snapshot,&key_bank,now);
            }
            if(!host_frame&&!general_on&&!notice)memset(&desired,0,sizeof(desired));
            /* Windows replaces background only; protected lock pixels are applied last. */
            /* Pair/switch indication explicitly replaces ALL main/host/lock
             * pixels; keep the profile and phase unchanged. */
            bool limited=channel_visible?fx_channel_frame(&desired,channel_blue,cr,cs):
                         fx_lock_overlay(&desired,lock_frame);
            rc=flush(first);if(rc)break;
            if(host_frame&&(!diag_host||now-diag_info_at>=5000u)){
                lamp_usb_diag_info(true);diag_info_at=now;
            }
            if(diag_sample){
                uint32_t out[LAMP_DIAG_POINTS];lamp_usb_diag_colors(&committed,out);
                nrf54lm20a_usb_debug_printf("[LAMP_FRAME] t=%u seq=%u in=%06x,%06x,%06x,%06x,%06x out=%06x,%06x,%06x,%06x,%06x limit=%u",
                    now,host_seq,diag_in[0],diag_in[1],diag_in[2],diag_in[3],diag_in[4],
                    out[0],out[1],out[2],out[3],out[4],(unsigned)limited);
                diag_seq=host_seq;diag_at=now;
            }
            diag_host=host_frame;
            int64_t duration=k_uptime_get()-begin;
            unsigned int fps=channel_visible?40u:host_frame?30u:cfg.fps;
            unsigned int interval=(1000u+fps-1u)/fps;
            ++stat_count;stat_ms+=(uint32_t)duration;stat_max=MAX(stat_max,(uint32_t)duration);
            uint32_t window=k_uptime_get_32()-stats_at;
            k=k_spin_lock(&guard);
            ++frames;frame_ms=(uint16_t)MIN(duration,65535);
            effective_q8=effective;power_state=ps;actual_fast=fast;stats_limited=limited;ripple_pool_dropped=ripples.dropped;
            key_active=(uint8_t)key_bank.count;key_pool_dropped=key_bank.dropped;
            if(window>=1000u){
                avg_fps100=(uint16_t)MIN((uint64_t)stat_count*100000u/window,65535u);
                avg_ms10=(uint16_t)MIN((uint64_t)stat_ms*10u/stat_count,65535u);
                max_ms=(uint16_t)MIN(stat_max,65535u);
                stats_at=k_uptime_get_32();stat_count=stat_ms=stat_max=0;
            }
            if(duration>interval&&overruns<UINT16_MAX)++overruns;
            if(!atomic_get(&cancelled))state=FX_RUNNING;
            k_spin_unlock(&guard,k);
            if(first){
                nrf54lm20a_usb_debug_printf("[RGB_MAP] id=%s positions=162 defaults=110",rgb_physical_map_id());
                RGB_EVENT_LOG("[RGB_FX] READY clock=%u fps=%u frame_ms=%u GCC=%u continuous=1",fast?400u:100u,cfg.fps,(unsigned int)duration,CHROMA_GCC_LAB);
            }
            first=false;
            /* Absolute deadlines with fractional ms accumulation; skip late slots. */
            if(host_frame||old_fps!=fps){old_fps=fps;due=begin;frac=0;}
            due+=1000u/fps;frac+=1000u%fps;
            if(frac>=fps){++due;frac-=fps;}
            int64_t end=k_uptime_get();
            if(due<=end){due=end+1;frac=0;}
            k_sem_take(&wake,K_MSEC(due-end));
        }
        safe_off(rc);
    }
}
K_THREAD_DEFINE(rgb_fx_thread,3072,worker,NULL,NULL,NULL,7,0,0);
static void reply(uint8_t cmd,int rc,uint8_t out[32])
{
    memset(out,0,32);out[0]='F';out[1]='X';out[2]=1;out[3]=cmd;
    k_spinlock_key_t k=k_spin_lock(&guard);
    out[4]=(uint8_t)state;out[5]=state==FX_IDLE?FX_OFF:config.mode;out[6]=config.scope;out[7]=config.pct;
    out[8]=config.r;out[9]=config.g;out[10]=config.b;out[11]=config.fps;
    sys_put_le16(config.period,out+12);out[14]=config.fast;out[15]=CHROMA_STATIC_MAX_PERCENT;
    sys_put_le32((uint32_t)rc,out+16);sys_put_le32((uint32_t)last_error,out+20);
    sys_put_le32(frames,out+24);sys_put_le16(frame_ms,out+28);sys_put_le16(overruns,out+30);
    k_spin_unlock(&guard,k);
}
static int power_api(const uint8_t *q,size_t len,uint8_t out[32],bool available,bool idle)
{
    int rc=0;uint8_t cmd=q[1];
    if(cmd==RGB_FX_POWER_SET){
        if(!available)rc=-EBUSY;
        else if(len<11u||q[2]>1u||q[10]>1u)rc=-EINVAL;
        else{
            struct fx_power_config p;decode_power(&p,q+3);
            if(!fx_power_valid(&p))rc=-EINVAL;
            else if(q[10]&&!idle)rc=-EBUSY;
            else{
                /* Apply first, then explicitly save. If either independent
                 * write fails, keep the requested RAM values and report rc;
                 * shared_saved reflects the completed shared write. */
                k_spinlock_key_t k=k_spin_lock(&guard);
                if(!same_power(&power,&p))shared_saved=false;
                if(reverse_wave!=(q[2]!=0))settings_saved=false;
                power=p;reverse_wave=q[2]!=0;
                k_spin_unlock(&guard,k);
                if(q[10]){
                    struct fx_saved next=current_settings();
                    rc=save_settings(&next,&scene);
                    if(!rc)settings_saved=true;
                }
            }
        }
    }
    memset(out,0,32);out[0]='R';out[1]='X';out[2]=1;out[3]=cmd;
    k_spinlock_key_t k=k_spin_lock(&guard);
    out[4]=reverse_wave;sys_put_le16(power.timeout,out+5);out[7]=power.standby_pct;
    sys_put_le16(power.down_ms,out+8);sys_put_le16(power.up_ms,out+10);
    sys_put_le16(effective_q8,out+12);out[14]=power_state;out[15]=actual_fast;
    sys_put_le32((uint32_t)rc,out+16);sys_put_le16(avg_fps100,out+20);
    sys_put_le16(avg_ms10,out+22);sys_put_le16(max_ms,out+24);
    out[26]=stats_limited;out[27]=settings_saved&&shared_saved;
    sys_put_le32(UINT32_MAX-pending_dropped<ripple_pool_dropped?UINT32_MAX:pending_dropped+ripple_pool_dropped,out+28);
    k_spin_unlock(&guard,k);return 1;
}
static int keypress_api(const uint8_t *q,size_t len,uint8_t out[32],bool available)
{
    int rc=0;
    if(len<3u||q[2]>1u)rc=-EINVAL;
    else if(q[2]){
        if(!available)rc=-EBUSY;
        else if(len<9u)rc=-EINVAL;
        else{
            struct fx_keypress_config next={q[3],q[4],q[5],q[6],q[7],q[8]};
            if(!fx_keypress_valid(&next))rc=-EINVAL;
            else{
                k_spinlock_key_t k=k_spin_lock(&guard);
                if(memcmp(&keypress,&next,sizeof(next)))settings_saved=false;
                if(keypress.enabled&&!next.enabled){++key_generation;key_pending_count=0;key_active=0;}
                keypress=next;k_spin_unlock(&guard,k);
            }
        }
    }
    memset(out,0,32);out[0]='K';out[1]='L';out[2]=1;out[3]=RGB_FX_KEYPRESS;
    k_spinlock_key_t k=k_spin_lock(&guard);
    out[4]=keypress.enabled;out[5]=keypress.mode;out[6]=keypress.speed;out[7]=keypress.r;out[8]=keypress.g;out[9]=keypress.b;
    out[10]=FX_KEYPRESS_PCT;out[11]=key_active;
    sys_put_le32(UINT32_MAX-key_dropped<key_pool_dropped?UINT32_MAX:key_dropped+key_pool_dropped,out+12);
    sys_put_le32((uint32_t)rc,out+16);k_spin_unlock(&guard,k);return 1;
}
static int settings_api(const uint8_t *q,size_t len,uint8_t out[32],bool available,bool idle)
{
    uint8_t op=len>=3u?q[2]:255u;int rc=0;
    if(op>3u)rc=-EINVAL;
    else if(op){
        if(!available||!idle)rc=-EBUSY;
        else if(op==1u){
            struct fx_saved s=current_settings();rc=save_settings(&s,&scene);
            if(!rc){k_spinlock_key_t k=k_spin_lock(&guard);settings_saved=true;shared_saved=true;k_spin_unlock(&guard,k);}
        }else if(op==2u){
            struct fx_saved s;fx_settings_defaults(&s,&settings_scene);s.power=power;
            rc=save_settings(&s,&settings_scene);
            if(!rc){rgb_fx_stop();install_settings(&s,true);shared_saved=true;++profile_revision;}
        }else rc=save_all_profiles();
    }
    memset(out,0,32);out[0]='R';out[1]='L';out[2]=1;out[3]=RGB_FX_SETTINGS;
    k_spinlock_key_t k=k_spin_lock(&guard);
    out[4]=rgb_enabled;out[5]=settings_saved;out[6]=config.mode;out[7]=config.scope;out[8]=config.pct;
    out[9]=config.r;out[10]=config.g;out[11]=config.b;sys_put_le16(config.period,out+12);out[14]=config.fast;out[15]=config.fps;
    sys_put_le32((uint32_t)rc,out+16);out[20]=op<=3u?op:0;
    out[21]=profiles.active+1u;out[22]=(profiles.saved_mask&~(1u<<profiles.active))|(settings_saved?(1u<<profiles.active):0u);
    out[23]=shared_saved;sys_put_le32(profile_revision,out+24);
    k_spin_unlock(&guard,k);return 1;
}
static int pixel_get(const uint8_t *q,size_t len,uint8_t out[32])
{
    memset(out,0,32);out[0]='P';out[1]='X';out[2]=1;out[3]=RGB_FX_PIXEL_GET;
    int rc=0;
    if(len<5u||!chroma_static_populated(q[2],q[3],q[4]))rc=-EINVAL;
    else{
        unsigned int i=q[2],w=q[3]-1u,g=q[4]-1u;
        k_spinlock_key_t k=k_spin_lock(&guard);
        struct fx_color v=scene.custom[i][g][w];struct fx_binding b=scene.layout[i][g][w];
        out[4]=q[2];out[5]=q[3];out[6]=q[4];out[7]=v.r;out[8]=v.g;out[9]=v.b;
        out[10]=b.valid;out[11]=b.valid==1u?b.r:0;out[12]=b.valid==1u?b.s:0;
        k_spin_unlock(&guard,k);
    }
    sys_put_le32((uint32_t)rc,out+16);return 1;
}
int rgb_fx_api(const uint8_t *q,size_t len,uint8_t out[32],bool available,bool can_start)
{
    if(!q||!out||len<2u||q[0]!=0xfa||q[1]<RGB_FX_SET||q[1]>RGB_FX_PIXEL_GET)return -EINVAL;
    if(profile_mutation(q,len)&&!rgb_fx_profile_guard(q,len))available=false;
    if(q[1]==RGB_FX_KEYPRESS)return keypress_api(q,len,out,available);
    if(q[1]==RGB_FX_SETTINGS)return settings_api(q,len,out,available,can_start);
    if(q[1]==RGB_FX_PIXEL_GET)return pixel_get(q,len,out);
    if(q[1]>=RGB_FX_POWER_GET)return power_api(q,len,out,available,can_start);
    uint8_t cmd=q[1];int rc=0;bool launch=false;
    if(cmd==RGB_FX_INFO){}
    /* Preserve the old short/zero-padded E6 OFF request as master stop.
     * A complete validated mode-0 configuration is now background OFF only. */
    else if(cmd==RGB_FX_SET&&len>=3u&&!q[2]&&(len<12u||!q[3])){if(available)rgb_fx_user_off();else rc=-EBUSY;}
    else if(!available)rc=-EBUSY;
    else if(cmd==RGB_FX_SET){
        if(len<12u)rc=-EINVAL;
        else{
            struct fx_config next={q[2],q[3],q[4],q[5],q[6],q[7],q[11],q[10],sys_get_le16(q+8)};
            if(!fx_config_valid(&next))rc=-EINVAL;
            else{
                k_spinlock_key_t k=k_spin_lock(&guard);
                /* Identical verified Apply does not dirty the durable profile. */
                bool changed=!rgb_enabled||next.mode!=config.mode||next.scope!=config.scope||next.pct!=config.pct||
                    next.r!=config.r||next.g!=config.g||next.b!=config.b||next.fps!=config.fps||next.fast!=config.fast||next.period!=config.period;
                if(state==FX_IDLE){
                    if(!can_start)rc=-EBUSY;
                    else{
                        start_session(&next,k_uptime_get());launch=true;
                    }
                }else if(state!=FX_RUNNING&&state!=FX_STARTING)rc=-EBUSY;
                if(!rc){
                    rgb_enabled=true;if(changed)settings_saved=false;
                }
                if(!rc&&!launch){
                    if(next.mode!=config.mode){
                        ++ripple_generation;pending_count=0;pending_dropped=0;
                        memset(scene.press,0,sizeof(scene.press));
                    }
                    config=next;last_activity=k_uptime_get();
                }
                k_spin_unlock(&guard,k);
            }
        }
    }else{
        if(len<(cmd==RGB_FX_PIXEL?8u:9u)||!chroma_static_populated(q[2],q[3],q[4]))rc=-EINVAL;
        else{
            unsigned int i=q[2],w=q[3]-1u,g=q[4]-1u;
            k_spinlock_key_t k=k_spin_lock(&guard);
            if(state==FX_STOPPING||state==FX_UNSAFE)rc=-EBUSY;
            else if(cmd==RGB_FX_PIXEL)scene.custom[i][g][w]=(struct fx_color){q[5],q[6],q[7]};
            else if(q[5]==255u&&q[6]==255u)scene.layout[i][g][w]=(struct fx_binding){255u,255u,0u,0u,2u};
            else if(q[5]>=FX_R||q[6]>=FX_S||(q[5]==16u&&q[6]<4u)||q[7]>31u||q[8]>31u)rc=-EINVAL;
            else scene.layout[i][g][w]=(struct fx_binding){q[5],q[6],0u,0u,1u}; /* E9 geometry is immutable */
            if(!rc)settings_saved=false;
            k_spin_unlock(&guard,k);
        }
    }
    if(launch)k_sem_give(&wake);
    reply(cmd,rc,out);return 1;
}

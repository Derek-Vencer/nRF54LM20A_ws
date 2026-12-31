/* USB-only engineering PTX. Never sends physical key reports. */
#include "rf_ptx_lab.h"
#include "rf_frame.h"
#include "rf_lab_v2.h"
#include "rf_lab_perf.h"
#include "rf_ptx_busy.h"
#include <errno.h>
#include <string.h>
#include <esb.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

BUILD_ASSERT(IS_ENABLED(CONFIG_BT) && IS_ENABLED(CONFIG_ESB_MPSL_TIMESLOT));
BUILD_ASSERT(CONFIG_ESB_MAX_PAYLOAD_LENGTH == NRF54LM20A_RF_FRAME_SIZE);
#define CHANNEL 40u
#define COUNT RF_LAB_COUNT
#define LEASE_MS 2500u
#define LIMIT_MS 20000u
#define PERIOD_MS 10
#define TX_WAIT_MS 250
enum { IDLE, QUEUED, RUNNING, DONE, STOPPED, ERROR };
static struct k_spinlock guard;
static struct {
    bool allowed, cancel, v2;
    struct rf_lab_cfg cfg;
    uint8_t success[RF_LAB_BITMAP_BYTES];
    uint32_t timeouts;
    struct rf_perf_hist hist;
    struct rf_busy_stats busy_stats;
    uint32_t reinit_attempts, reinit_ok, reinit_fail, reinit_seq, reinit_ms;
    int reinit_rc;
    uint32_t started_ms, elapsed_ms;
    uint8_t state;
    uint32_t lease, submitted, acked, failed, attempts;
    int rc;
} st={.cfg={40,2,0,0}};
K_SEM_DEFINE(start_test, 0, 1);
K_SEM_DEFINE(tx_done, 0, 1);
static atomic_t tx_result, tx_attempts, timeslot_failures, tx_pending;

void rf_ptx_link(bool allowed)
{
    k_spinlock_key_t key = k_spin_lock(&guard);
    st.allowed = allowed;
    if (!allowed && (st.state == QUEUED || st.state == RUNNING)) st.cancel = true;
    k_spin_unlock(&guard,key);
}

static bool cancelled(void)
{
    k_spinlock_key_t key = k_spin_lock(&guard);
    bool stop = st.cancel || !st.allowed ||
        (uint32_t)(k_uptime_get_32() - st.lease) >= LEASE_MS;
    if(stop) st.cancel=true;
    k_spin_unlock(&guard,key);
    return stop;
}

static void radio_event(const struct esb_evt *event)
{
    switch(event->evt_id) {
    case ESB_EVENT_TX_SUCCESS:
    case ESB_EVENT_TX_FAILED:
        if(!atomic_cas(&tx_pending,1,0))break;
        atomic_set(&tx_attempts,event->tx_attempts);
        atomic_set(&tx_result,event->evt_id == ESB_EVENT_TX_SUCCESS ? 1 : -1);
        k_sem_give(&tx_done);
        break;
    case ESB_EVENT_TIMESLOT_FAILED:
        atomic_inc(&timeslot_failures);
        if(!atomic_cas(&tx_pending,1,0))break;
        atomic_set(&tx_result,-2);
        k_sem_give(&tx_done);
        break;
    default: break;
    }
}

static int radio_init(struct rf_lab_cfg settings,bool v2)
{
    const uint8_t base[4] = {0xd3,0x91,0x5a,0xb6};
    const uint8_t prefix[] = {0xc7};
    struct esb_config cfg = ESB_DEFAULT_CONFIG;
    cfg.mode = ESB_MODE_PTX;
    cfg.protocol = ESB_PROTOCOL_ESB_DPL;
    cfg.bitrate = settings.phy==1?ESB_BITRATE_1MBPS:ESB_BITRATE_2MBPS;
    cfg.crc = ESB_CRC_16BIT;
    cfg.tx_output_power = settings.power;
    cfg.retransmit_delay = 600;
    cfg.retransmit_count = 3;
    cfg.selective_auto_ack = v2;
    cfg.tx_mode = ESB_TXMODE_AUTO;
    cfg.event_handler = radio_event;
    int rc = esb_init(&cfg);
    if (rc) return rc;
    if (!(rc=esb_set_address_length(5)) &&
        !(rc=esb_set_base_address_0(base)) &&
        !(rc=esb_set_prefixes(prefix,ARRAY_SIZE(prefix))))
        rc=esb_set_rf_channel(settings.channel);
    if(rc) esb_disable();
    return rc;
}

/* Never touch RADIO registers or retry an ambiguous payload submission. */
static int idle_step(void) { return esb_is_idle()?0:-EBUSY; }
static int flush_step(void) { return esb_is_idle()?esb_flush_tx():-EBUSY; }

struct busy_wait_ctx {int64_t deadline,until;};
static int busy_pause(void *arg)
{
    struct busy_wait_ctx *ctx=arg;
    if(cancelled())return -ECANCELED;
    if(atomic_get(&timeslot_failures))return -EIO;
    if(k_uptime_get()>=ctx->deadline)return -ETIMEDOUT;
    if(k_uptime_get()>=ctx->until)return -EBUSY;
    k_sleep(K_MSEC(1));
    if(cancelled())return -ECANCELED;
    if(atomic_get(&timeslot_failures))return -EIO;
    if(k_uptime_get()>=ctx->deadline)return -ETIMEDOUT;
    if(k_uptime_get()>=ctx->until)return -EBUSY;
    return 0;
}
static void record_busy(enum rf_ptx_site site,unsigned seq,int rc)
{
    k_spinlock_key_t key=k_spin_lock(&guard);
    rf_busy_record(&st.busy_stats,site,rc);
    k_spin_unlock(&guard,key);
    printk("[RF_PTX_BUSY] site=%u seq=%u rc=%d\n",(unsigned)site,seq,rc);
}
static int recovery_gate(int64_t deadline)
{
    if(cancelled())return -ECANCELED;
    if(atomic_get(&timeslot_failures))return -EIO;
    if(k_uptime_get()>=deadline)return -ETIMEDOUT;
    return 0;
}
static int recover_operation(enum rf_ptx_site site,unsigned seq,int64_t deadline,
    struct rf_lab_cfg settings,bool v2,bool *active)
{
    if(cancelled())return -ECANCELED;
    if(atomic_get(&timeslot_failures))return -EIO;
    if(k_uptime_get()>=deadline)return -ETIMEDOUT;
    struct busy_wait_ctx ctx={deadline,k_uptime_get()+50};
    bool busy=false;
    int rc=rf_busy_retry(site==RF_SITE_FLUSH?flush_step:idle_step,busy_pause,&ctx,&busy);
    k_spinlock_key_t key=k_spin_lock(&guard);
    bool eligible=*active && rf_reinit_eligible(site,rc,st.submitted,st.acked,
        st.failed,st.reinit_attempts);
    k_spin_unlock(&guard,key);
    if(eligible){
        rc=recovery_gate(deadline);
        if(!rc){
            uint32_t start=k_uptime_get_32();
            key=k_spin_lock(&guard);st.reinit_attempts++;st.reinit_seq=seq;
            k_spin_unlock(&guard,key);
            /* All submitted frames have terminal events. Flush the old ESB
             * instance via its public API; never replay a submitted sequence. */
            atomic_clear(&tx_pending);
            esb_disable();*active=false;
            rc=recovery_gate(deadline);
            if(!rc){
                k_sem_reset(&tx_done);atomic_clear(&tx_result);atomic_clear(&tx_attempts);
                rc=radio_init(settings,v2);
                if(!rc){*active=true;rc=recovery_gate(deadline);}
                if(!rc && !esb_is_idle())rc=-EBUSY;
            }
            key=k_spin_lock(&guard);
            if(rc)st.reinit_fail++;else st.reinit_ok++;
            st.reinit_rc=rc;st.reinit_ms+=k_uptime_get_32()-start;
            k_spin_unlock(&guard,key);
            printk("[RF_PTX_REINIT] next_seq=%u rc=%d\n",seq,rc);
        }
    }
    if(busy)record_busy(site,seq,rc);
    return rc;
}
static int fail_at(enum rf_ptx_site site,unsigned seq,int rc)
{
    k_spinlock_key_t key=k_spin_lock(&guard);
    st.busy_stats.failure_site=site;
    k_spin_unlock(&guard,key);
    printk("[RF_PTX_ERR] site=%u seq=%u rc=%d\n",(unsigned)site,seq,rc);
    return rc;
}
static int run_test(void)
{
    if(cancelled()) return fail_at(RF_SITE_CANCEL,0,-ECANCELED);
    int rc = nrf54lm20a_rf_selftest();
    if(rc) return fail_at(RF_SITE_ENCODE,0,-EINVAL);
    k_spinlock_key_t settings_key=k_spin_lock(&guard);
    struct rf_lab_cfg settings=st.cfg;bool v2=st.v2;
    k_spin_unlock(&guard,settings_key);
    printk("[RF_PTX_CFG] ch=%u phy=%u noack=%u power=%d\n",settings.channel,settings.phy,settings.noack,settings.power);
    rc=radio_init(settings,v2);
    if(rc) return fail_at(RF_SITE_INIT,0,rc);
    bool active=true;
    int64_t begin=k_uptime_get(), deadline=begin+LIMIT_MS;
    struct esb_payload payload={.length=NRF54LM20A_RF_FRAME_SIZE,.pipe=0,.noack=settings.noack};
    struct nrf54lm20a_rf_frame frame={0};
    for(unsigned int i=0;i<COUNT;i++) {
        if(cancelled()) {rc=fail_at(RF_SITE_CANCEL,i,-ECANCELED);break;}
        if(k_uptime_get()>=deadline) {rc=fail_at(RF_SITE_DEADLINE,i,-ETIMEDOUT);break;}
        rc=recover_operation(RF_SITE_IDLE,i,deadline,settings,v2,&active);
        if(rc){rc=fail_at(RF_SITE_IDLE,i,rc);break;}
        frame.seq=(uint16_t)i;
        rc=nrf54lm20a_rf_encode(&frame,payload.data);
        if(rc){rc=fail_at(RF_SITE_ENCODE,i,rc);break;}
        k_sem_reset(&tx_done);
        atomic_clear(&tx_result);
        atomic_clear(&tx_attempts);
        atomic_set(&tx_pending,1);
        rc=esb_write_payload(&payload);
        if(rc){
            atomic_clear(&tx_pending);
            if(rc==-EBUSY)record_busy(RF_SITE_WRITE,i,rc);
            rc=fail_at(RF_SITE_WRITE,i,rc);break;
        }
        k_spinlock_key_t key=k_spin_lock(&guard);
        st.submitted++;
        k_spin_unlock(&guard,key);
        rc=k_sem_take(&tx_done,K_MSEC(TX_WAIT_MS));
        if(rc) {key=k_spin_lock(&guard);st.timeouts++;k_spin_unlock(&guard,key);rc=fail_at(RF_SITE_WAIT_EVENT,i,-ETIMEDOUT);break;}
        int result=atomic_get(&tx_result);
        if(result!=1 && result!=-1) {rc=fail_at(RF_SITE_EVENT,i,-EIO);break;}
        key=k_spin_lock(&guard);
        uint32_t raw_attempts=(uint32_t)atomic_get(&tx_attempts);
        st.attempts+=raw_attempts;
        rf_perf_hist_add(&st.hist,result==1,raw_attempts);
        if(result==1) {st.acked++;(void)rf_lab_mark(st.success,i);} else st.failed++;
        k_spin_unlock(&guard,key);
        if(result==-1) {rc=recover_operation(RF_SITE_FLUSH,i,deadline,settings,v2,&active);
            if(rc){rc=fail_at(RF_SITE_FLUSH,i,rc);break;}}
        /* No catch-up burst, at most 100 submissions/sec. */
        k_sleep(K_MSEC(PERIOD_MS));
    }
    atomic_clear(&tx_pending);
    if(active)esb_disable();
    return rc;
}

static void worker(void *a,void *b,void *c)
{
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;) {
        k_sem_take(&start_test,K_FOREVER);
        k_spinlock_key_t key=k_spin_lock(&guard);
        st.state=RUNNING;
        st.started_ms=k_uptime_get_32();
        k_spin_unlock(&guard,key);
        int rc=run_test();
        key=k_spin_lock(&guard);
        st.rc=rc;
        st.elapsed_ms=k_uptime_get_32()-st.started_ms;
        uint32_t sent=st.submitted, ack=st.acked, fail=st.failed, attempts=st.attempts;
        struct rf_perf_hist hist=st.hist;
        uint32_t elapsed=st.elapsed_ms;
        struct rf_busy_stats bs=st.busy_stats;
        st.state=rc==0?DONE:rc==-ECANCELED?STOPPED:ERROR;
        k_spin_unlock(&guard,key);
        printk("[RF_PTX_FINAL] submitted=%u ack=%u failed=%u attempts_raw_sum=%u rc=%d\n",
               sent,ack,fail,attempts,rc);
        printk("[RF_PTX_HIST] raw=1,2,3,4,other ok=%u,%u,%u,%u,%u fail=%u,%u,%u,%u,%u elapsed_ms=%u\n",
               (unsigned)hist.ok[0],(unsigned)hist.ok[1],(unsigned)hist.ok[2],(unsigned)hist.ok[3],(unsigned)hist.ok[4],
               (unsigned)hist.fail[0],(unsigned)hist.fail[1],(unsigned)hist.fail[2],(unsigned)hist.fail[3],(unsigned)hist.fail[4],
               (unsigned)elapsed);
        printk("[RF_PTX_BUSY_FINAL] busy=%u recovered=%u failed=%u idle=%u flush=%u write=%u site=%u\n",
               bs.busy,bs.recovered,bs.failed,bs.idle,bs.flush,bs.write,bs.failure_site);
    }
}
K_THREAD_DEFINE(rf_ptx_worker,2048,worker,NULL,NULL,NULL,7,0,0);

int rf_ptx_api(const uint8_t q[32],uint8_t out[32])
{
    bool v2=!memcmp(q,"RPT2",4);
    if(v2){if(q[4]==6||q[4]==7){for(unsigned i=5;i<32;i++)if(q[i])return -EINVAL;}
        else if(!rf_perf_request_valid(q,true))return -EINVAL;}
    else {if(q[4]>2)return -EINVAL;for(unsigned i=5;i<32;i++)if(q[i])return -EINVAL;}
    bool start=false;
    int command_rc=0;
    memset(out,0,32);
    memcpy(out,v2?"PTS2":"PTS1",4);
    k_spinlock_key_t key=k_spin_lock(&guard);
    bool busy=st.state==QUEUED||st.state==RUNNING;
    if(v2&&q[4]==7){
        memcpy(out,"PRC5",4);
        sys_put_le32(st.reinit_attempts,out+4);sys_put_le32(st.reinit_ok,out+8);
        sys_put_le32(st.reinit_fail,out+12);sys_put_le32(st.reinit_seq,out+16);
        sys_put_le32((uint32_t)st.reinit_rc,out+20);sys_put_le32(st.reinit_ms,out+24);
        sys_put_le32(1,out+28);
        k_spin_unlock(&guard,key);return 1;
    }
    if(v2&&q[4]==3){rf_lab_bitmap_reply(out,"PBM2",q[5],st.success);k_spin_unlock(&guard,key);return 1;}
    if(v2&&q[4]==4){memcpy(out,"PTD2",4);sys_put_le32((uint32_t)atomic_get(&timeslot_failures),out+4);
        sys_put_le32(st.timeouts,out+8);sys_put_le32((uint32_t)(int32_t)st.cfg.power,out+12);
        k_spin_unlock(&guard,key);return 1;}
    if(v2&&q[4]==5){
        memcpy(out,"PTH3",4);
        for(unsigned i=0;i<5;i++){
            sys_put_le16(st.hist.ok[i],out+4+2*i);
            sys_put_le16(st.hist.fail[i],out+14+2*i);
        }
        sys_put_le32(st.state==RUNNING?k_uptime_get_32()-st.started_ms:st.elapsed_ms,out+24);
        sys_put_le32(1,out+28); /* extension revision */
        k_spin_unlock(&guard,key);return 1;
    }
    if(v2&&q[4]==6){
        memcpy(out,"PBR4",4);
        sys_put_le32(st.busy_stats.busy,out+4);
        sys_put_le32(st.busy_stats.recovered,out+8);
        sys_put_le32(st.busy_stats.failed,out+12);
        sys_put_le32(st.busy_stats.idle,out+16);
        sys_put_le32(st.busy_stats.flush,out+20);
        sys_put_le32(st.busy_stats.write,out+24);
        sys_put_le32(st.busy_stats.failure_site,out+28);
        k_spin_unlock(&guard,key);return 1;
    }
    if(q[4]==1) {
        if(busy) command_rc=-EBUSY;
        else if(!st.allowed) command_rc=-EACCES;
        else {
            st.cancel=false;st.state=QUEUED;st.rc=0;
            st.submitted=st.acked=st.failed=st.attempts=st.timeouts=0;
            memset(&st.hist,0,sizeof(st.hist));st.elapsed_ms=0;
            memset(&st.busy_stats,0,sizeof(st.busy_stats));
            st.reinit_attempts=st.reinit_ok=st.reinit_fail=st.reinit_seq=st.reinit_ms=0;
            st.reinit_rc=0;
            st.cfg=v2?rf_lab_cfg_read(q):(struct rf_lab_cfg){40,2,0,0};st.v2=v2;
            memset(st.success,0,sizeof(st.success));atomic_clear(&timeslot_failures);
            st.lease=k_uptime_get_32();start=true;
        }
    } else if(q[4]==2) {
        if(busy) st.cancel=true;
    } else if(busy && !st.cancel && st.allowed) {
        if((uint32_t)(k_uptime_get_32()-st.lease)>=LEASE_MS) st.cancel=true;
        else st.lease=k_uptime_get_32();
    }
    out[4]=st.state;out[5]=(st.allowed?1:0)|(v2&&st.cfg.noack?2:0);out[6]=st.cfg.channel;out[7]=st.cfg.phy;
    sys_put_le32(st.submitted,out+8);
    sys_put_le32(st.acked,out+12);
    sys_put_le32(st.failed,out+16);
    sys_put_le32(st.attempts,out+20);
    sys_put_le32((uint32_t)st.rc,out+24);
    sys_put_le32((uint32_t)command_rc,out+28);
    k_spin_unlock(&guard,key);
    if(start) k_sem_give(&start_test);
    return 1;
}

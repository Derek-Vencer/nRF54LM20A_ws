/* Product BLE transport prototype. Main-loop serializes channel transitions.
 * Keep disconnected/USB paths silent; one connection and one selected ID. */
#include "wireless_ble.h"
#include "bt_settings_shared.h"
#include "keymap_hid_lab.h"
#include "keymap_nv.h"
#include "raw_api_hid.h"
#include "wireless_power.h"
#include "dfu_usb.h"
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <stdio.h>
#include <zephyr/sys/printk.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/settings/settings.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <bluetooth/services/hids.h>

#define BT_CHANNELS 4u
BUILD_ASSERT(IS_ENABLED(CONFIG_BT_ID_AUTO_SWAP_MATCHING_BONDS));
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_ID_UNPAIR_MATCHING_BONDS));
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_CENTRAL));
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_ID_ALLOW_UNAUTH_OVERWRITE));
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_SMP_ALLOW_UNAUTH_OVERWRITE));

BT_HIDS_DEF(wl_hids,KM_KBD_REPORT_SIZE-1,KM_MEDIA_REPORT_SIZE-1,1);
static const struct bt_data ad[]={
    BT_DATA_BYTES(BT_DATA_FLAGS,BT_LE_AD_GENERAL|BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE,0xc1,0x03),
    BT_DATA_BYTES(BT_DATA_UUID16_ALL,BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL),BT_UUID_16_ENCODE(0x180f))
};
static char channel_name[CONFIG_BT_DEVICE_NAME_MAX+1];
static struct k_spinlock lock;
static struct bt_conn *peer;
static atomic_t link_epoch,secured,suspended,boot,leds,advertising,enabled;
static atomic_t selected_id,pairing,paired_channel=ATOMIC_INIT(-1);
static bool initialized,pending,disconnect_requested;
static int init_error=-EAGAIN;
static bool identity_wait,awaiting_pair;
static int64_t identity_deadline;
static int expected_bonds;
static unsigned int expected_channel_bonds[BT_CHANNELS];
static bt_addr_le_t previous_identities[CONFIG_BT_ID_MAX];
static int pair_candidate=-1;
static int64_t pair_persist_deadline;
static uint8_t requested_channel;
static enum wl_ch_event requested_event;
static int64_t retry_at;
static uint8_t resume_channel;
static unsigned int retry_failures;
static atomic_t link_failed,link_secure_event,pair_abort;
static atomic_t pair_uncertain,pair_uncertain_since,pair_establish_retries;
static atomic_t mtu_requested,mtu_inflight;
static int64_t mtu_retry_at;
static bool pair_failed_notice;
/* The main loop must not launch a new identity while callbacks release
 * the old HIDS/connection resources. Keep a short controller settle time
 * after the callback or explicit advertising stop, without blocking. */
static atomic_t conn_transition,conn_transition_at;
static uint32_t adv_started_at;
static unsigned int adv_refreshes;
static void transition_end(void)
{
    atomic_set(&conn_transition_at,(atomic_val_t)k_uptime_get_32());
    atomic_dec(&conn_transition);
}
static bool handoff_ready(void)
{
    return wl_ch_handoff_ready(atomic_get(&conn_transition)!=0,
        (uint32_t)atomic_get(&conn_transition_at),k_uptime_get_32());
}
static void retry_schedule(void)
{
    uint32_t delay=wl_ch_retry_ms(retry_failures);
    if(retry_failures<5u)++retry_failures;
    retry_at=k_uptime_get()+delay;
    printk("[BT] RETRY_BACKOFF ms=%u\n",(unsigned)delay);
}
static void remember_channel(uint8_t channel)
{
    if(channel>=BT_CHANNELS||dfu_usb_locked()||dfu_ble_trial_slot())return;
    resume_channel=channel;
    int rc=km_nv_bt_slot_write(channel);
    printk("[BT] LAST_SLOT BT%u rc=%d\n",channel+1u,rc);
}
/* Security errors in a user-opened pairing window must not cause endless
 * open advertising to a Windows host with stale keys. Never unpair here. */
static void connection_security_failed(void)
{
    atomic_clear(&pair_uncertain);
    atomic_set(&link_failed,1);
    if(atomic_cas(&pairing,1,0))atomic_set(&pair_abort,1);
}
/* UNSPECIFIED can be emitted just before HCI reports a failed radio link.
 * Wait briefly for its actual disconnect reason; all definite errors abort. */
static void security_error(struct bt_conn *c,enum bt_security_err err)
{
    if(err==BT_SECURITY_ERR_UNSPECIFIED){
        if(!atomic_get(&pair_uncertain)){
            atomic_set(&pair_uncertain_since,(atomic_val_t)k_uptime_get_32());
            atomic_set(&pair_uncertain,1);
        }
        return;
    }
    connection_security_failed();
    (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

static struct bt_conn *peer_get(void)
{
    k_spinlock_key_t k=k_spin_lock(&lock);
    struct bt_conn *c=peer?bt_conn_ref(peer):NULL;
    k_spin_unlock(&lock,k);return c;
}
static bool current_peer(struct bt_conn *c)
{
    k_spinlock_key_t k=k_spin_lock(&lock);
    bool current=peer==c;
    k_spin_unlock(&lock,k);return current;
}
static bool selected_peer(struct bt_conn *c)
{
    struct bt_conn_info info;
    return atomic_get(&enabled)&&!bt_conn_get_info(c,&info)&&
           info.id==(uint8_t)atomic_get(&selected_id)&&info.id!=0u;
}
static void mtu_exchanged(struct bt_conn *c,uint8_t err,struct bt_gatt_exchange_params *params)
{
    ARG_UNUSED(params);
    printk("[BT_MTU] exchange err=%u mtu=%u\n",(unsigned)err,(unsigned)bt_gatt_get_mtu(c));
    atomic_clear(&mtu_inflight);
}
static struct bt_gatt_exchange_params mtu_exchange={.func=mtu_exchanged};
static void hid_mtu_service(struct bt_conn *c)
{
    if(bt_gatt_get_mtu(c)>=KM_KBD_REPORT_SIZE+2u||atomic_get(&mtu_requested)||
       k_uptime_get()<mtu_retry_at||!atomic_cas(&mtu_inflight,0,1))return;
    atomic_set(&mtu_requested,1);
    int rc=bt_gatt_exchange_mtu(c,&mtu_exchange);
    printk("[BT_MTU] request rc=%d mtu=%u\n",rc,(unsigned)bt_gatt_get_mtu(c));
    if(rc){
        atomic_clear(&mtu_inflight);
        if(rc==-ENOMEM||rc==-EBUSY){atomic_clear(&mtu_requested);mtu_retry_at=k_uptime_get()+1000;}
    }
}
/* These are the same NCS HIDS value attributes used by the send functions.
 * Query actual per-connection CCC state, including settings-restored CCCs. */
static bool hid_subscribed(struct bt_conn *c,bool boot_mode,unsigned int index)
{
    uint8_t attr=boot_mode?wl_hids.boot_kb_inp_rep.att_ind:
        wl_hids.inp_rep_group.reports[index].att_ind;
    return bt_gatt_is_subscribed(c,&wl_hids.gp.svc.attrs[attr],BT_GATT_CCC_NOTIFY);
}
/* Encrypted configuration service, fixed 18-byte request fragments and
 * 20-byte readback. Works with default ATT MTU=23; no long-write assumption.
 * Each transaction is bound to the current secured link epoch. */
#define CFG_UUID(n) BT_UUID_DECLARE_128(BT_UUID_128_ENCODE(0x8a7d0000u+(n),0x54a0,0x4c20,0x9b71,0x4d32304b4244ULL))
static struct k_spinlock cfg_lock;
static uint32_t cfg_epoch;
static int64_t cfg_notify_deadline;
static bool cfg_first,cfg_queued,cfg_processing,cfg_fast,cfg_dfu;
static uint8_t cfg_seq,cfg_part,cfg_status,cfg_notify_pending,cfg_req[DFU_BLE_MAX_DATA+7u],cfg_reply[32]; static size_t cfg_len;
static atomic_t bas_level=ATOMIC_INIT(-1);
static bool cfg_authorized(struct bt_conn *c)
{
    return selected_peer(c)&&atomic_get(&secured)&&bt_conn_get_security(c)>=BT_SECURITY_L2;
}
static void cfg_reset_locked(uint32_t epoch)
{
    cfg_epoch=epoch;cfg_first=false;cfg_queued=false;cfg_processing=false;cfg_fast=false;cfg_dfu=false;cfg_len=0;cfg_notify_pending=0;
    cfg_seq=0;cfg_part=0;cfg_status=0;
    memset(cfg_req,0,sizeof(cfg_req));memset(cfg_reply,0,sizeof(cfg_reply));
}
static ssize_t cfg_write_common(struct bt_conn *c,const struct bt_gatt_attr *attr,
                         const void *buf,uint16_t len,uint16_t offset,uint8_t flags,bool fast,bool dfu)
{
    ARG_UNUSED(attr);
    if(!cfg_authorized(c))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if(offset||flags||!buf||(len!=18u&&(dfu?(len!=2u&&(len<4u||len>sizeof(cfg_req)+2u)):(fast?len!=34u:len!=2u))))return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    const uint8_t *p=buf;
    if(!p[0])return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    k_spinlock_key_t k=k_spin_lock(&cfg_lock);
    uint32_t epoch=(uint32_t)atomic_get(&link_epoch);
    if(cfg_epoch!=epoch)cfg_reset_locked(epoch);
    ssize_t rc=len;
    if(!fast&&len==2u&&p[1]==2u&&p[0]==cfg_seq&&cfg_status==1u&&!cfg_fast&&cfg_dfu==dfu)cfg_part=1;
    else if(((fast&&len==34u)||(dfu&&len>=4u))&&p[1]==3u&&p[0]!=cfg_seq&&!cfg_queued&&!cfg_processing&&!cfg_notify_pending){
        cfg_seq=p[0];cfg_part=0;cfg_status=0;cfg_fast=fast;cfg_dfu=dfu;cfg_len=len-2u;cfg_first=false;cfg_queued=true;
        memset(cfg_reply,0,sizeof(cfg_reply));memcpy(cfg_req,p+2,cfg_len);
    }else if(len==18u&&p[1]==0u&&p[0]!=cfg_seq&&!cfg_queued&&!cfg_processing&&!cfg_notify_pending){
        cfg_seq=p[0];cfg_part=0;cfg_status=0;cfg_first=true;cfg_fast=fast;cfg_dfu=dfu;cfg_len=32u;
        memset(cfg_reply,0,sizeof(cfg_reply));memcpy(cfg_req,p+2,16u);
    }else if(len==18u&&p[1]==1u&&cfg_fast==fast&&cfg_dfu==dfu&&cfg_first&&p[0]==cfg_seq&&!cfg_queued&&!cfg_processing&&!cfg_notify_pending){
        memcpy(cfg_req+16,p+2,16u);cfg_first=false;cfg_queued=true;
    }else rc=BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    k_spin_unlock(&cfg_lock,k);return rc;
}
static ssize_t cfg_write(struct bt_conn *c,const struct bt_gatt_attr *attr,
                         const void *buf,uint16_t len,uint16_t offset,uint8_t flags)
{return cfg_write_common(c,attr,buf,len,offset,flags,false,false);}
static ssize_t cfg_fast_write(struct bt_conn *c,const struct bt_gatt_attr *attr,
                         const void *buf,uint16_t len,uint16_t offset,uint8_t flags)
{
    if(!cfg_authorized(c)||!bt_gatt_is_subscribed(c,attr,BT_GATT_CCC_NOTIFY))
        return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    return cfg_write_common(c,attr,buf,len,offset,flags,true,false);
}
static ssize_t dfu_write(struct bt_conn *c,const struct bt_gatt_attr *attr,
                         const void *buf,uint16_t len,uint16_t offset,uint8_t flags)
{return cfg_write_common(c,attr,buf,len,offset,flags,false,true);}
static ssize_t cfg_read(struct bt_conn *c,const struct bt_gatt_attr *attr,
                        void *buf,uint16_t len,uint16_t offset)
{
    if(!cfg_authorized(c))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    uint8_t frame[20]={0};
    k_spinlock_key_t k=k_spin_lock(&cfg_lock);
    if(cfg_epoch==(uint32_t)atomic_get(&link_epoch)){
        frame[0]=cfg_seq;frame[1]=cfg_status;frame[2]=cfg_part;
        memcpy(frame+4,cfg_reply+16u*cfg_part,16u);
    }
    k_spin_unlock(&cfg_lock,k);
    return bt_gatt_attr_read(c,attr,buf,len,offset,frame,sizeof(frame));
}
/* Read-on-demand physical test events, not a keylogger. Only collect while
 * the encrypted Test App is actively polling; discard on link change. */
#define TEST_EVENT_DEPTH 64u
struct ble_test_event {uint8_t type,a,b,d;};
static struct k_spinlock test_lock;
static struct ble_test_event test_events[TEST_EVENT_DEPTH];
static uint32_t test_epoch,test_seen;
static unsigned int test_head,test_count;
static bool test_active,test_overflow;
void wireless_ble_test_event(uint8_t type,uint8_t a,uint8_t b,uint8_t d)
{
    if(!wireless_ble_ready())return;
    k_spinlock_key_t k=k_spin_lock(&test_lock);
    if(test_active&&test_epoch==(uint32_t)atomic_get(&link_epoch)&&
       k_uptime_get_32()-test_seen<=500u){
        if(test_count==TEST_EVENT_DEPTH)test_overflow=true;
        else{
            test_events[(test_head+test_count)%TEST_EVENT_DEPTH]=(struct ble_test_event){type,a,b,d};
            ++test_count;
        }
    }else{test_active=false;test_head=test_count=0;test_overflow=false;}
    k_spin_unlock(&test_lock,k);
}
static ssize_t test_read(struct bt_conn *c,const struct bt_gatt_attr *attr,
                         void *buf,uint16_t len,uint16_t offset)
{
    if(!cfg_authorized(c))return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if(offset||len<20u)return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    uint8_t frame[20]={0};
    k_spinlock_key_t k=k_spin_lock(&test_lock);
    uint32_t epoch=(uint32_t)atomic_get(&link_epoch),now=k_uptime_get_32();
    if(!test_active||test_epoch!=epoch||now-test_seen>500u){
        test_head=test_count=0;test_overflow=false;
    }
    test_active=true;test_epoch=epoch;test_seen=now;
    frame[0]=(uint8_t)MIN(test_count,4u);frame[1]=test_overflow;test_overflow=false;
    for(unsigned int i=0;i<frame[0];++i){
        struct ble_test_event e=test_events[test_head];
        frame[4+4*i]=e.type;frame[5+4*i]=e.a;frame[6+4*i]=e.b;frame[7+4*i]=e.d;
        test_head=(test_head+1u)%TEST_EVENT_DEPTH;--test_count;
    }
    frame[2]=(uint8_t)test_count;
    k_spin_unlock(&test_lock,k);
    return bt_gatt_attr_read(c,attr,buf,len,offset,frame,sizeof(frame));
}
BT_GATT_SERVICE_DEFINE(wl_config,
    BT_GATT_PRIMARY_SERVICE(CFG_UUID(1)),
    BT_GATT_CHARACTERISTIC(CFG_UUID(2),BT_GATT_CHRC_WRITE,BT_GATT_PERM_WRITE_ENCRYPT,NULL,cfg_write,NULL),
    BT_GATT_CHARACTERISTIC(CFG_UUID(3),BT_GATT_CHRC_READ,BT_GATT_PERM_READ_ENCRYPT,cfg_read,NULL,NULL),
    BT_GATT_CHARACTERISTIC(CFG_UUID(4),BT_GATT_CHRC_READ,BT_GATT_PERM_READ_ENCRYPT,test_read,NULL,NULL),
    BT_GATT_CHARACTERISTIC(CFG_UUID(5),BT_GATT_CHRC_WRITE|BT_GATT_CHRC_NOTIFY,
        BT_GATT_PERM_WRITE_ENCRYPT,NULL,cfg_fast_write,NULL),
    BT_GATT_CCC(NULL,BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT),
    BT_GATT_CHARACTERISTIC(CFG_UUID(6),BT_GATT_CHRC_WRITE,BT_GATT_PERM_WRITE_ENCRYPT,NULL,dfu_write,NULL),
    BT_GATT_CHARACTERISTIC(CFG_UUID(7),BT_GATT_CHRC_READ,BT_GATT_PERM_READ_ENCRYPT,cfg_read,NULL,NULL)
);
/* Standard BAS UUIDs. No fabricated 100% when gauge data is unavailable. */
static ssize_t bas_read(struct bt_conn *c,const struct bt_gatt_attr *attr,
                        void *buf,uint16_t len,uint16_t offset)
{
    int value=(int)atomic_get(&bas_level);
    if(value<0)return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    uint8_t level=(uint8_t)value;
    return bt_gatt_attr_read(c,attr,buf,len,offset,&level,sizeof(level));
}
BT_GATT_SERVICE_DEFINE(wl_bas,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_16(0x180f)),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0x2a19),BT_GATT_CHRC_READ|BT_GATT_CHRC_NOTIFY,
        BT_GATT_PERM_READ_ENCRYPT,bas_read,NULL,NULL),
    BT_GATT_CCC(NULL,BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT),
    BT_GATT_CHARACTERISTIC(CFG_UUID(6),BT_GATT_CHRC_WRITE,BT_GATT_PERM_WRITE_ENCRYPT,NULL,dfu_write,NULL),
    BT_GATT_CHARACTERISTIC(CFG_UUID(7),BT_GATT_CHRC_READ,BT_GATT_PERM_READ_ENCRYPT,cfg_read,NULL,NULL)
);
/* Fast path is read-only. Destructive and mutation requests keep the legacy
 * acknowledged RPC, including factory-reset and all USB-only DFU gates. */
static bool cfg_fast_read_only(const uint8_t q[32])
{
    if(q[0]!=0xfau)return false;
    switch(q[1]){
    case 1:case 2:case 4:case 0x68:case 0x69:case 0x6a:case 0x6b:
    case 0x70:case 0x71:case 0x72:case 0xc0:case 0xc3:case 0xc4:case 0xc7:
        return true;
    case 3: /* power telemetry only: never admit factory reset */
        for(unsigned int i=2;i<32u;++i)if(q[i])return false;
        return true;
    default:return false;
    }
}
static void cfg_notify_service(struct bt_conn *c,uint32_t epoch)
{
    uint8_t frame[36]={0};uint8_t pending;uint16_t size=20u,mtu=bt_gatt_get_mtu(c);
    k_spinlock_key_t k=k_spin_lock(&cfg_lock);
    pending=cfg_notify_pending;
    if(!pending||cfg_epoch!=epoch){k_spin_unlock(&cfg_lock,k);return;}
    if(k_uptime_get()>=cfg_notify_deadline){cfg_notify_pending=0;k_spin_unlock(&cfg_lock,k);return;}
    frame[0]=cfg_seq;frame[1]=cfg_status;
    if(pending==1u&&cfg_status==1u&&mtu>=39u){
        frame[2]=2u;size=36u;memcpy(frame+4,cfg_reply,32u);
    }else{
        frame[2]=pending-1u;memcpy(frame+4,cfg_reply+16u*(pending-1u),16u);
    }
    k_spin_unlock(&cfg_lock,k);
    if(!cfg_authorized(c)||epoch!=(uint32_t)atomic_get(&link_epoch)||
       !bt_gatt_is_subscribed(c,&wl_config.attrs[8],BT_GATT_CCC_NOTIFY))return;
    if(bt_gatt_notify(c,&wl_config.attrs[8],frame,size))return;
    k=k_spin_lock(&cfg_lock);
    if(cfg_epoch==epoch&&frame[0]==cfg_seq&&cfg_notify_pending==pending)
        cfg_notify_pending=(pending==1u&&size==20u&&cfg_status==1u)?2u:0u;
    k_spin_unlock(&cfg_lock,k);
}
/* Request a short interval once per sustained fast-read burst. The central
 * may reject it. Restore the observed pre-burst parameters after idle; never
 * force PHY or affect pairing/HID-only connections. */
static void cfg_perf_service(struct bt_conn *c,uint32_t epoch,bool activity)
{
    static uint32_t seen_epoch;
    static struct bt_le_conn_param previous;
    static bool attempted,restore;
    static int64_t last;
    if(seen_epoch!=epoch){seen_epoch=epoch;attempted=false;restore=false;}
    int64_t now=k_uptime_get();
    if(activity){
        last=now;
        if(!attempted){
            attempted=true;
            struct bt_conn_info info;
            if(!bt_conn_get_info(c,&info)&&(info.le.interval>12u||info.le.latency)){
                previous=(struct bt_le_conn_param){.interval_min=info.le.interval,
                    .interval_max=info.le.interval,.latency=info.le.latency,.timeout=info.le.timeout};
                const struct bt_le_conn_param fast={.interval_min=6u,.interval_max=12u,.latency=0u,.timeout=info.le.timeout};
                int rc=bt_conn_le_param_update(c,&fast);
                restore=rc==0;
                printk("[BT_PERF] fast_interval_request rc=%d mtu=%u\n",rc,(unsigned)bt_gatt_get_mtu(c));
            }
        }
    }else if(attempted&&now-last>=5000){
        if(restore){
            int rc=bt_conn_le_param_update(c,&previous);
            printk("[BT_PERF] restore_interval_request rc=%d\n",rc);
        }
        attempted=false;restore=false;
    }
}
void wireless_ble_config_service(void)
{
    static uint32_t bas_epoch;
    static int sent=-1;
    uint32_t epoch=(uint32_t)atomic_get(&link_epoch);
    int level=wireless_power_soc();
    atomic_set(&bas_level,level);
    if(epoch!=bas_epoch){bas_epoch=epoch;sent=-1;}
    if(!wireless_ble_ready())return;
    struct bt_conn *c=peer_get();
    if(!c)return;
    hid_mtu_service(c);
    if(level>=0&&bt_gatt_is_subscribed(c,&wl_bas.attrs[2],BT_GATT_CCC_NOTIFY)){
        if(sent!=level){
            uint8_t v=(uint8_t)level;
            if(!bt_gatt_notify(c,&wl_bas.attrs[2],&v,1))sent=level;
        }
    }else sent=-1;
    uint8_t req[DFU_BLE_MAX_DATA+7u],reply[32]={0},seq=0;bool fast=false,dfu=false;size_t len=0;
    k_spinlock_key_t k=k_spin_lock(&cfg_lock);
    if(cfg_epoch!=epoch)cfg_reset_locked(epoch);
    if(cfg_queued&&!cfg_processing){
        seq=cfg_seq;fast=cfg_fast;dfu=cfg_dfu;len=cfg_len;memcpy(req,cfg_req,len);cfg_queued=false;cfg_processing=true;
    }
    k_spin_unlock(&cfg_lock,k);
    if(seq&&cfg_authorized(c)&&epoch==(uint32_t)atomic_get(&link_epoch)){
        int rc=dfu?dfu_ble_api(req,len,reply,epoch,(uint8_t)atomic_get(&selected_id)):fast&&!cfg_fast_read_only(req)?-ENOTSUP:raw_api_transport_dispatch(req,len,reply,true);
        k=k_spin_lock(&cfg_lock);
        if(cfg_epoch==epoch&&cfg_seq==seq&&epoch==(uint32_t)atomic_get(&link_epoch)){
            cfg_processing=false;cfg_part=0;
            cfg_status=rc==1?1:rc==0?2:3;
            if(rc<0)sys_put_le32((uint32_t)rc,reply);
            memcpy(cfg_reply,reply,sizeof(reply));if(fast){cfg_notify_pending=1u;cfg_notify_deadline=k_uptime_get()+3000;}
        }
        k_spin_unlock(&cfg_lock,k);
    }
    cfg_notify_service(c,epoch);
    if(cfg_authorized(c)&&epoch==(uint32_t)atomic_get(&link_epoch))cfg_perf_service(c,epoch,seq&&(fast||dfu));
    bt_conn_unref(c);
}
static void notify_changed(enum bt_hids_notify_evt evt)
{ printk("[BT_HID] CCC event=%u\n",(unsigned)evt);atomic_inc(&link_epoch); }
static void output_changed(struct bt_hids_rep *rep,struct bt_conn *c,bool write)
{
    if(write&&selected_peer(c)&&rep&&rep->data&&rep->size==1u)
        atomic_set(&leds,rep->data[0]&7u);
}
static void mode_changed(enum bt_hids_pm_evt evt,struct bt_conn *c)
{
    if(!selected_peer(c))return;
    atomic_set(&boot,evt==BT_HIDS_PM_EVT_BOOT_MODE_ENTERED);
    atomic_inc(&link_epoch);
}
static void control_changed(enum bt_hids_cp_evt evt,struct bt_conn *c)
{
    if(!selected_peer(c))return;
    if(evt==BT_HIDS_CP_EVT_HOST_SUSP)atomic_set(&suspended,1);
    else if(evt==BT_HIDS_CP_EVT_HOST_EXIT_SUSP)atomic_clear(&suspended);
    else return;
    atomic_inc(&link_epoch);
}
static int hid_init(void)
{
    struct bt_hids_init_param p={0};
    p.info.bcd_hid=0x0101;
    p.rep_map.data=km_hid_descriptor;p.rep_map.size=km_hid_descriptor_size;
    p.inp_rep_group_init.cnt=2;
    p.inp_rep_group_init.reports[0].id=1;
    p.inp_rep_group_init.reports[0].size=KM_KBD_REPORT_SIZE-1;
    p.inp_rep_group_init.reports[0].handler=notify_changed;
    p.inp_rep_group_init.reports[1].id=2;
    p.inp_rep_group_init.reports[1].size=KM_MEDIA_REPORT_SIZE-1;
    p.inp_rep_group_init.reports[1].handler=notify_changed;
    p.outp_rep_group_init.cnt=1;
    p.outp_rep_group_init.reports[0].id=1;
    p.outp_rep_group_init.reports[0].size=1;
    p.outp_rep_group_init.reports[0].handler=output_changed;
    p.is_kb=true;p.boot_kb_notif_handler=notify_changed;
    p.boot_kb_outp_rep_handler=output_changed;
    p.pm_evt_handler=mode_changed;p.conn_cp_evt_handler=control_changed;
    return bt_hids_init(&wl_hids,&p);
}
static void connected(struct bt_conn *c,uint8_t err)
{
    atomic_inc(&conn_transition);
    atomic_clear(&advertising);
    if(err){
        atomic_set(&link_failed,1);printk("[BT] CONNECT_FAIL rc=%u\n",(unsigned)err);
        transition_end();return;
    }
    if(!selected_peer(c)||bt_hids_connected(&wl_hids,c)){
        (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        atomic_set(&link_failed,1);
        transition_end();return;
    }
    atomic_clear(&secured);atomic_clear(&suspended);
    atomic_clear(&boot);atomic_clear(&leds);
    atomic_clear(&mtu_requested);
    atomic_clear(&pair_uncertain);
    k_spinlock_key_t k=k_spin_lock(&lock);
    peer=bt_conn_ref(c);atomic_inc(&link_epoch);
    k_spin_unlock(&lock,k);
    printk("[BT] CONNECT BT%d\n",(int)atomic_get(&selected_id));
    int rc=bt_conn_set_security(c,BT_SECURITY_L2);
    if(rc){
        connection_security_failed();
        printk("[BT] SECURITY_REQUEST rc=%d\n",rc);
        (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    }
    transition_end();
}
static void disconnected(struct bt_conn *c,uint8_t reason)
{
    atomic_inc(&conn_transition);
    printk("[BT] DISCONNECT reason=0x%02x\n",(unsigned)reason);
    struct bt_conn *old=NULL;
    k_spinlock_key_t k=k_spin_lock(&lock);
    if(peer==c){
        if(atomic_set(&pair_uncertain,0)){
            if(atomic_get(&pairing)){
                if(wl_ch_pair_establish_retry(true,reason==BT_HCI_ERR_CONN_FAIL_TO_ESTAB,
                    (unsigned int)atomic_get(&pair_establish_retries))){
                    atomic_inc(&pair_establish_retries);atomic_set(&link_failed,1);
                }else connection_security_failed();
            }else{
                /* Reconnect: keep the bond, and retry only through the
                 * same selected identity's filtered advertising path. */
                atomic_set(&link_failed,1);
            }
        }
        old=peer;peer=NULL;atomic_clear(&secured);
        atomic_clear(&leds);atomic_inc(&link_epoch);}
    k_spin_unlock(&lock,k);
    if(old){
        if(reason==BT_HCI_ERR_CONN_FAIL_TO_ESTAB&&atomic_get(&pairing))
            printk("[BT] PAIR_LINK_RETRY count=%u\n",(unsigned)atomic_get(&pair_establish_retries));
        (void)bt_hids_disconnected(&wl_hids,c);bt_conn_unref(old);
    }
    transition_end();
}
static void cfg_param_updated(struct bt_conn *c,uint16_t interval,uint16_t latency,uint16_t timeout)
{
    if(selected_peer(c))printk("[BT_PERF] interval_units=%u latency=%u timeout_units=%u mtu=%u\n",
        (unsigned)interval,(unsigned)latency,(unsigned)timeout,(unsigned)bt_gatt_get_mtu(c));
}
static void security_changed(struct bt_conn *c,bt_security_t level,enum bt_security_err err)
{
    if(!selected_peer(c)||!current_peer(c))return;
    atomic_set(&secured,!err&&level>=BT_SECURITY_L2);atomic_inc(&link_epoch);
    printk("[BT] SECURITY BT%d level=%u err=%d\n",(int)atomic_get(&selected_id),(unsigned)level,(int)err);
    if(err||level<BT_SECURITY_L2){
        security_error(c,err);
    }else {atomic_clear(&pair_uncertain);atomic_set(&link_secure_event,1);}
}
BT_CONN_CB_DEFINE(wl_callbacks)={
    .connected=connected,.disconnected=disconnected,.security_changed=security_changed,.le_param_updated=cfg_param_updated
};
static void pairing_complete(struct bt_conn *c,bool bonded)
{
    if(!selected_peer(c))return;
    if(!bonded){
        connection_security_failed();
        (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        return;
    }
    if(atomic_cas(&pairing,1,0)){
        int id=(int)atomic_get(&selected_id);
        atomic_set(&paired_channel,id-1);
        printk("[BT] BONDED BT%d\n",id);
    }
}
static void pairing_failed(struct bt_conn *c,enum bt_security_err reason)
{
    printk("[BT] PAIR_FAIL rc=%d\n",(int)reason);
    if(!current_peer(c))return;
    if(selected_peer(c))security_error(c,reason);
    else (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
static struct bt_conn_auth_info_cb pairing_cb={
    .pairing_complete=pairing_complete,.pairing_failed=pairing_failed
};
static int channel_bond_snapshot(unsigned int counts[BT_CHANNELS]);
static int identities(void)
{
    bt_addr_le_t addresses[CONFIG_BT_ID_MAX];
    size_t count=ARRAY_SIZE(addresses);
    bt_id_get(addresses,&count);
    if(!count||(dfu_ble_trial_slot()&&count!=CONFIG_BT_ID_MAX))return -EIO;
    for(size_t i=1;i<count&&i<=BT_CHANNELS;++i){
        /* Existing IDs must be static random, never the public/default ID.
         * An empty slot is reset in place, not assigned to a different channel. */
        if(!bt_addr_le_cmp(&addresses[i],BT_ADDR_LE_ANY)){
            if(dfu_ble_trial_slot())return -EIO; int id=bt_id_reset((uint8_t)i,NULL,NULL);
            if(id!=(int)i)return id<0?id:-EIO;
        }else if(addresses[i].type!=BT_ADDR_LE_RANDOM||
                 (addresses[i].a.val[5]&0xc0u)!=0xc0u)return -EINVAL;
    }
    for(size_t i=count;i<=BT_CHANNELS;++i){
        int id=bt_id_create(NULL,NULL);
        if(id!=(int)i)return id<0?id:-EIO;
    }
    return 0;
}
int wireless_ble_init(void)
{
    const char *stage="settings_subsys_init";
    int rc=settings_subsys_init();
    if(!rc){stage="settings_register";rc=bt_settings_shared_register();}
    if(!rc){stage="auth_callback";rc=bt_conn_auth_info_cb_register(&pairing_cb);}
    if(!rc){stage="hid_init";rc=hid_init();}
    if(!rc){stage="bt_enable";rc=bt_enable(NULL);}
    if(!rc){stage="settings_load";rc=settings_load();}
    if(!rc){stage="identities";rc=identities();}
    if(!rc){
        stage="bond_check";
        int saved=bt_settings_shared_count_bonds();
        printk("[BT] STORED_BONDS=%d\n",saved);
        unsigned int counts[BT_CHANNELS];
        int live=channel_bond_snapshot(counts);
        if(saved<0||live!=saved)rc=saved<0?saved:-EIO;
        else{
            uint8_t slot=0xff;
            int slot_rc=km_nv_bt_slot_read(&slot);
            resume_channel=wl_ch_restore(slot,counts);
            printk("[BT] RESTORE_SLOT BT%u saved_rc=%d counts=%u,%u,%u,%u\n",
                resume_channel+1u,slot_rc,counts[0],counts[1],counts[2],counts[3]);
        }
    }
    initialized=!rc;init_error=rc;
    printk("[BT] INIT rc=%d channels=%u stage=%s\n",rc,initialized?BT_CHANNELS:0u,rc?stage:"ready");
    return rc;
}
struct bond_list { unsigned int count; int error; };
static void bond_entry(const struct bt_bond_info *info,void *data)
{
    struct bond_list *b=data;
    ++b->count;
    if(!b->error)b->error=bt_le_filter_accept_list_add(&info->addr);
}
static void count_only(const struct bt_bond_info *info,void *data)
{ ARG_UNUSED(info);++((struct bond_list *)data)->count; }
/* Product policy: exactly zero or one bond per channel. No default-ID bond. */
static int channel_bond_snapshot(unsigned int counts[BT_CHANNELS])
{
    struct bond_list entry={0};
    bt_foreach_bond(BT_ID_DEFAULT,count_only,&entry);
    if(entry.count)return -EIO;
    int total=0;
    for(uint8_t id=1;id<=BT_CHANNELS;++id){
        entry.count=0;
        bt_foreach_bond(id,count_only,&entry);
        if(entry.count>1u)return -EIO;
        counts[id-1u]=entry.count;
        total+=(int)entry.count;
    }
    return total;
}
static bool channel_bonds_match(uint8_t channel,bool paired)
{
    unsigned int live[BT_CHANNELS];
    int total=channel_bond_snapshot(live);
    if(channel>=BT_CHANNELS||total!=expected_bonds+(paired?1:0))return false;
    return wl_ch_bond_scope_matches(expected_channel_bonds,live,channel,paired);
}
static bool identity_scope_matches(const bt_addr_le_t *live,size_t count,uint8_t id)
{
    if(count!=CONFIG_BT_ID_MAX||!id||id>BT_CHANNELS)return false;
    for(size_t i=0;i<count;++i){
        bool same=bt_addr_le_cmp(&live[i],&previous_identities[i])==0;
        if(same==(i==id))return false;
    }
    return live[id].type==BT_ADDR_LE_RANDOM&&(live[id].a.val[5]&0xc0u)==0xc0u;
}
static int start_adv(uint8_t id,bool pair)
{
    if(!id||id>BT_CHANNELS)return -EINVAL;
    if(!bt_settings_shared_healthy())return -EIO;
    atomic_set(&selected_id,id);
    if(!handoff_ready())return -EAGAIN;
    int rc=bt_le_filter_accept_list_clear();
    struct bond_list b={0};
    if(!rc&&!pair)bt_foreach_bond(id,bond_entry,&b);
    if(!rc)rc=b.error;
    if(rc)return rc;
    if(!pair&&!b.count)return -ENOENT; /* short press never opens pairing */
    struct bt_le_adv_param param=BT_LE_ADV_PARAM_INIT(
        BT_LE_ADV_OPT_CONN|(pair?0:BT_LE_ADV_OPT_FILTER_CONN),
        BT_GAP_ADV_FAST_INT_MIN_2,BT_GAP_ADV_FAST_INT_MAX_2,NULL);
    param.id=id;
    int n=snprintf(channel_name,sizeof(channel_name),"nRF54LM20A Keyboard BT%u",id);
    if(n<0||n>29||(size_t)n>=sizeof(channel_name))return -EINVAL;
    rc=dfu_ble_trial_slot()?0:bt_set_name(channel_name);
    if(rc)return rc;
    const struct bt_data sd[]={BT_DATA(BT_DATA_NAME_COMPLETE,channel_name,(size_t)n)};
    atomic_set(&selected_id,id);
    bt_set_bondable(pair);
    adv_started_at=k_uptime_get_32();
    atomic_set(&advertising,1);
    rc=bt_le_adv_start(&param,ad,ARRAY_SIZE(ad),sd,ARRAY_SIZE(sd));
    if(rc)atomic_clear(&advertising);
    if(!pair)printk("[BT] ADV_FILTER BT%u peers=%u rc=%d refresh=%u\n",
        (unsigned)id,b.count,rc,adv_refreshes);
    return rc;
}
static void stop_adv(void)
{
    if(atomic_get(&advertising)){
        int rc=bt_le_adv_stop();
        if(!rc||rc==-EALREADY){
            atomic_set(&conn_transition_at,(atomic_val_t)k_uptime_get_32());
            atomic_clear(&advertising);
        }
    }
}
int wireless_ble_factory_reset(void)
{
    if(!initialized||!bt_settings_shared_healthy())return -EIO;
    stop_adv();
    if(atomic_get(&advertising))return -EBUSY;
    bt_set_bondable(false);
    pending=false;identity_wait=false;awaiting_pair=false;pair_candidate=-1;
    atomic_clear(&pairing);atomic_set(&paired_channel,-1);
    atomic_clear(&secured);atomic_inc(&link_epoch);
    atomic_set(&selected_id,0);requested_channel=0;resume_channel=0;
    atomic_clear(&pair_abort);atomic_clear(&link_failed);atomic_clear(&link_secure_event);
    atomic_clear(&pair_uncertain);atomic_clear(&pair_establish_retries);
    pair_failed_notice=false;retry_failures=0;adv_refreshes=0;
    int rc=0;
    for(uint8_t id=1;id<=BT_CHANNELS;++id){
        int err=bt_unpair(id,NULL);
        if(err&&!rc)rc=err;
        err=km_nv_bt_host_clear(id);
        if(err&&!rc)rc=err;
    }
    unsigned int counts[BT_CHANNELS];
    int live=channel_bond_snapshot(counts),saved=bt_settings_shared_count_bonds();
    if(!rc&&(live!=0||saved!=0||!bt_settings_shared_healthy()))rc=-EIO;
    if(!rc)rc=km_nv_bt_slot_write(0);
    struct bt_conn *c=peer_get();
    if(c){(void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);bt_conn_unref(c);}
    printk("[BT] FACTORY_BONDS live=%d stored=%d rc=%d\n",live,saved,rc);
    return rc;
}
int wireless_ble_bond_status(uint8_t out[32])
{
    unsigned int counts[BT_CHANNELS]={0};
    int live=initialized?channel_bond_snapshot(counts):-EIO;
    int saved=bt_settings_shared_count_bonds();
    memset(out,0,32);memcpy(out,"BND\x01",4);
    for(unsigned int i=0;i<BT_CHANNELS;++i)out[4+i]=(uint8_t)counts[i];
    out[8]=(uint8_t)atomic_get(&selected_id);
    sys_put_le32((uint32_t)live,out+12);sys_put_le32((uint32_t)saved,out+16);
    return 1;
}
/* BTH1: flags paired/connected/manual/name; high bit denotes errno.
 * Address is the bonded peer identity, not our local controller address. */
struct host_bond { unsigned int count; bt_addr_le_t addr; };
static void host_bond_entry(const struct bt_bond_info *info,void *ctx)
{
    struct host_bond *b=ctx;
    ++b->count;b->addr=info->addr;
}
static int host_error(uint8_t out[32],int rc)
{
    out[5]=0x80u;sys_put_le32((uint32_t)rc,out+8);return 1;
}
static bool host_name_valid(const uint8_t *p,uint8_t n)
{
    if(!n||n>18u)return false;
    /* Accept UTF-8 scalar values, reject ASCII controls and malformed UTF-8. */
    for(unsigned int i=0;i<n;){
        unsigned int c=p[i++],v,extra,min;
        if(c<0x80u){if(c<0x20u||c==0x7fu)return false;continue;}
        if(c>=0xc2u&&c<=0xdfu){v=c&31u;extra=1;min=0x80u;}
        else if(c>=0xe0u&&c<=0xefu){v=c&15u;extra=2;min=0x800u;}
        else if(c>=0xf0u&&c<=0xf4u){v=c&7u;extra=3;min=0x10000u;}
        else return false;
        if(i+extra>n)return false;
        while(extra--){c=p[i++];if((c&0xc0u)!=0x80u)return false;v=(v<<6)|(c&63u);}
        if(v<min||v>0x10ffffu||(v>=0xd800u&&v<=0xdfffu))return false;
    }
    return true;
}
int wireless_ble_host_api(const uint8_t *q,size_t len,uint8_t out[32],bool ble)
{
    memset(out,0,32);memcpy(out,"BTH\x01",4);
    if(len<3u)return host_error(out,-EINVAL);
    uint8_t slot=q[2];out[4]=slot;
    if(slot<1u||slot>BT_CHANNELS)return host_error(out,-EINVAL);
    if(!initialized||!bt_settings_shared_healthy())return host_error(out,-EIO);
    if(ble&&!wireless_ble_ready())return host_error(out,-EACCES);
    struct host_bond b={0};bt_foreach_bond(slot,host_bond_entry,&b);
    if(b.count>1u)return host_error(out,-EIO);
    if(!b.count)return q[1]==5u?1:host_error(out,-ENOENT);
    bt_addr_le_t ids[BT_CHANNELS+1u];size_t count=ARRAY_SIZE(ids);
    bt_id_get(ids,&count);
    if(count<=slot)return host_error(out,-EIO);
    out[5]=1u;
    if(wireless_ble_ready()&&(uint8_t)atomic_get(&selected_id)==slot)out[5]|=2u;
    out[6]=b.addr.type;memcpy(out+8,b.addr.a.val,6);
    uint8_t record[KM_BT_HOST_BYTES]={0};
    int rc=km_nv_bt_host_read(slot,record);
    if(rc&&rc!=-ENOENT)return host_error(out,rc);
    bool valid=!rc&&record[0]==1u&&record[1]<=1u&&record[2]==b.addr.type&&
        !memcmp(record+3,b.addr.a.val,6)&&record[9]==ids[slot].type&&
        !memcmp(record+10,ids[slot].a.val,6)&&host_name_valid(record+17,record[16]);
    if(q[1]==6u){
        if(len<30u||q[3]>2u||q[4]!=b.addr.type||memcmp(q+5,b.addr.a.val,6))
            return host_error(out,-EINVAL);
        if(dfu_usb_locked()||dfu_ble_trial_slot())return host_error(out,-EBUSY);
        if(q[3]==0u&&(!ble||!(out[5]&2u)))return host_error(out,-EACCES);
        if(q[3]==2u){
            if(q[11])return host_error(out,-EINVAL);
            rc=km_nv_bt_host_clear(slot);valid=false;
        }else if(q[3]==0u&&valid&&record[1]==1u){
            /* Automatic synchronization never overwrites a manual alias. */
            rc=0;
        }else{
            if(!host_name_valid(q+12,q[11]))return host_error(out,-EINVAL);
            memset(record,0,sizeof(record));record[0]=1u;record[1]=q[3];
            record[2]=b.addr.type;memcpy(record+3,b.addr.a.val,6);
            record[9]=ids[slot].type;memcpy(record+10,ids[slot].a.val,6);
            record[16]=q[11];memcpy(record+17,q+12,q[11]);
            rc=km_nv_bt_host_write(slot,record);valid=!rc;
        }
        if(rc)return host_error(out,rc);
    }
    if(valid){out[5]|=8u;if(record[1])out[5]|=4u;out[7]=record[16];memcpy(out+14,record+17,out[7]);}
    return 1;
}
void wireless_ble_enable(bool on)
{
    if(!initialized||!bt_settings_shared_healthy())on=false;
    if(on==!!atomic_get(&enabled))return;
    atomic_set(&enabled,on);atomic_clear(&secured);atomic_inc(&link_epoch);
    printk("[BT] MODE=%s\n",on?"WIRELESS":"USB_OR_DISABLED");
    pending=true;disconnect_requested=false;
    identity_wait=false;
    awaiting_pair=false;
    pair_candidate=-1;
    requested_event=on?WL_CH_SELECT:WL_CH_CANCEL;
    if(on)requested_channel=dfu_ble_trial_slot()?dfu_ble_trial_slot()-1u:resume_channel;
    atomic_clear(&pair_abort);atomic_clear(&link_failed);atomic_clear(&link_secure_event);
    atomic_clear(&pair_uncertain);atomic_clear(&pair_establish_retries);
    pair_failed_notice=false;retry_failures=0;retry_at=0;adv_refreshes=0;
    if(on)printk("[BT] RESUME_SLOT BT%u\n",requested_channel+1u);
    if(!on){atomic_clear(&pairing);atomic_set(&paired_channel,-1);}
}
void wireless_ble_request(enum wl_ch_event e,uint8_t channel)
{
    if(dfu_usb_locked()||!atomic_get(&enabled)||channel>WL_CH_RF)return;
    if(e!=WL_CH_SELECT&&e!=WL_CH_PAIR&&e!=WL_CH_RF_RESERVED&&e!=WL_CH_PAIR_TIMEOUT)return;
    requested_channel=channel;requested_event=e;pending=true;
    const char *action=e==WL_CH_PAIR?"PAIR":e==WL_CH_SELECT?"SELECT":
        e==WL_CH_RF_RESERVED?"RF_RESERVED":"PAIR_TIMEOUT";
    if(channel==WL_CH_RF)printk("[BT] REQUEST RF action=%s\n",action);
    else printk("[BT] REQUEST BT%u action=%s\n",(unsigned)channel+1u,action);
    identity_wait=false;
    awaiting_pair=false;
    pair_candidate=-1;
    disconnect_requested=false;
    atomic_clear(&secured);atomic_clear(&pairing);atomic_set(&paired_channel,-1);
    atomic_clear(&pair_abort);atomic_clear(&link_failed);atomic_clear(&link_secure_event);
    atomic_clear(&pair_uncertain);atomic_clear(&pair_establish_retries);
    pair_failed_notice=false;retry_failures=0;adv_refreshes=0;
    atomic_inc(&link_epoch);
}
void wireless_ble_service(void)
{
    bt_settings_shared_service();
    if(!initialized&&!pending)return;
    if(!bt_settings_shared_healthy()&&atomic_get(&enabled)){
        printk("[BT] STORAGE_FAULT; disable radio\n");
        wireless_ble_enable(false);
        /* Initialization and storage health are separate. Keep radio disabled
         * while unhealthy; a verified transient replay can restore health. */
    }
    if(atomic_get(&pair_uncertain)&&
       (uint32_t)(k_uptime_get_32()-(uint32_t)atomic_get(&pair_uncertain_since))>=1000u&&
       atomic_cas(&pair_uncertain,1,0)){
        /* No establishment-failure disconnect arrived: fail closed. */
        connection_security_failed();
        struct bt_conn *c=peer_get();
        if(c){(void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);bt_conn_unref(c);}
    }
    if(atomic_cas(&pair_abort,1,0)&&awaiting_pair){
        printk("[BT] PAIR_ABORT BT%u; remove stale host entry, long press to retry\n",
            requested_channel+1u);
        wireless_ble_request(WL_CH_PAIR_TIMEOUT,requested_channel);
        pair_failed_notice=true;
    }
    bool failed=atomic_set(&link_failed,0)!=0;
    if(atomic_set(&link_secure_event,0)&&!failed){retry_failures=0;adv_refreshes=0;}
    if(failed&&!pending)retry_schedule();
    if(pending){
        stop_adv();
        if(atomic_get(&advertising))return;
        struct bt_conn *c=peer_get();
        if(c){
            if(!disconnect_requested){
                int rc=bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
                disconnect_requested=!rc||rc==-EALREADY;
            }
            bt_conn_unref(c);return;
        }
        if(!handoff_ready())return;
        pending=false;disconnect_requested=false;
        atomic_clear(&leds);atomic_set(&selected_id,0);
        bt_set_bondable(false);
        if(!atomic_get(&enabled)||requested_channel>=BT_CHANNELS||
           requested_event==WL_CH_CANCEL||requested_event==WL_CH_PAIR_TIMEOUT)return;
        uint8_t id=requested_channel+1u;
        bool pair=requested_event==WL_CH_PAIR;
        int rc=0;
        if(pair){
            /* bt_id_reset clears only this identity's bonds, and generates
             * a new static random identity. Never use BT_ID_DEFAULT. */
            int saved=bt_settings_shared_count_bonds();
            int live=channel_bond_snapshot(expected_channel_bonds);
            size_t identity_count=ARRAY_SIZE(previous_identities);
            bt_id_get(previous_identities,&identity_count);
            if(saved<0||live!=saved||identity_count!=ARRAY_SIZE(previous_identities))rc=-EIO;
            else{
                unsigned int old=expected_channel_bonds[id-1u];
                expected_bonds=saved-(int)old;
                printk("[BT] RESET BT%u saved=%d selected=%u expect=%d\n",(unsigned)id,saved,old,expected_bonds);
                /* Failure to erase optional metadata must not prevent pairing.
                 * It is also bound to the old local identity, so cannot be reused. */
                int meta_rc=km_nv_bt_host_clear(id);
                if(meta_rc)printk("[BT] HOST_CLEAR BT%u rc=%d\n",id,meta_rc);
                int next=bt_id_reset(id,NULL,NULL);
                rc=next==id?0:next<0?next:-EIO;
            }
            if(!rc){
                /* bt/id persistence may run asynchronously. Do not open
                 * discovery until the stored identities match live IDs. */
                identity_wait=true;identity_deadline=k_uptime_get()+3000;
                return;
            }
        }
        if(!rc)rc=start_adv(id,pair);
        retry_at=k_uptime_get()+1000;
        printk("[BT] %s BT%u rc=%d\n",pair?"PAIR":"SELECT",id,rc);
        if(rc&&pair){
            atomic_clear(&pairing);atomic_set(&selected_id,0);pair_failed_notice=true;
        }else if(!pair&&rc==-ENOENT){
            atomic_set(&selected_id,0);
            printk("[BT] SELECT_UNBONDED BT%u; long press to pair\n",id);
        }else if(!pair&&!rc)remember_channel(requested_channel);
        else if(rc)retry_schedule();
        return;
    }
    if(identity_wait){
        bt_addr_le_t live[CONFIG_BT_ID_MAX],stored[CONFIG_BT_ID_MAX];
        size_t count=ARRAY_SIZE(live);bt_id_get(live,&count);
        int len=bt_settings_shared_read("bt/id",(uint8_t *)stored,sizeof(stored));
        if(count>0&&count<=ARRAY_SIZE(live)&&len==(int)(count*sizeof(live[0]))&&
           !memcmp(live,stored,(size_t)len)&&bt_settings_shared_healthy()&&
           bt_settings_shared_count_bonds()==expected_bonds&&
           channel_bonds_match(requested_channel,false)&&
           identity_scope_matches(live,count,requested_channel+1u)){
            identity_wait=false;
            atomic_set(&pairing,1);
            awaiting_pair=true;
            retry_at=k_uptime_get()+1000;
            atomic_set(&selected_id,requested_channel+1u);
            int rc=start_adv(requested_channel+1u,true);
            printk("[BT] PAIR BT%u rc=%d\n",requested_channel+1u,rc);
        }else if(k_uptime_get()>=identity_deadline){
            identity_wait=false;
            printk("[BT] ID_PERSIST_TIMEOUT; no advertising\n");
            pair_failed_notice=true;
        }
        return;
    }
    /* A successful adv_start does not prove the host can reconnect.
     * Reapply the selected identity's accept/resolving-list configuration
     * at most twice, never open pairing or modify any bond. */
    bool active=atomic_get(&enabled)&&atomic_get(&selected_id);
    bool adv=atomic_get(&advertising);
    if(wl_ch_adv_refresh_due(active,adv,awaiting_pair||atomic_get(&pairing),
        dfu_usb_locked()||dfu_ble_trial_slot(),adv_refreshes,adv_started_at,k_uptime_get_32())
        &&handoff_ready()&&k_uptime_get()>=retry_at){
        struct bt_conn *c=peer_get();
        if(c){bt_conn_unref(c);return;}
        stop_adv();
        if(!atomic_get(&advertising)){
            ++adv_refreshes;
            retry_at=k_uptime_get()+WL_CH_HANDOFF_MS;
            printk("[BT] ADV_REFRESH BT%d attempt=%u\n",(int)atomic_get(&selected_id),adv_refreshes);
        }else retry_at=k_uptime_get()+1000;
        return;
    }
    /* Retry in the same identity; only explicit pairing may advertise open. */
    if(!active||adv||!handoff_ready()||k_uptime_get()<retry_at)return;
    bool pair=awaiting_pair&&atomic_get(&pairing);
    if(awaiting_pair&&!pair)return; /* bond persistence in progress */
    struct bt_conn *c=peer_get();
    if(c){bt_conn_unref(c);return;}
    retry_at=k_uptime_get()+1000;
    int rc=start_adv((uint8_t)atomic_get(&selected_id),pair);
    if(pair)printk("[BT] PAIR_RETRY BT%d rc=%d\n",(int)atomic_get(&selected_id),rc);
    if(rc==-ENOENT&&!pair)atomic_set(&selected_id,0);
    else if(rc)retry_schedule();
    else if(!pair&&resume_channel!=requested_channel)remember_channel(requested_channel);
}
bool wireless_ble_available(void){return initialized&&bt_settings_shared_healthy();}
int wireless_ble_factory_error(void)
{
    if(!initialized)return init_error?init_error:-EIO;
    return bt_settings_shared_error();
}
bool wireless_ble_ready(void)
{
    return initialized&&atomic_get(&enabled)&&atomic_get(&secured)&&
           !atomic_get(&suspended)&&!pending&&!awaiting_pair;
}
bool wireless_ble_hid_ready(void)
{
    static unsigned int last=UINT_MAX;
    unsigned int mtu=0,flags=0;
    bool ready=false;
    if(wireless_ble_ready()){
        struct bt_conn *c=peer_get();
        if(c){
            bool boot_mode=atomic_get(&boot)!=0;
            mtu=bt_gatt_get_mtu(c);
            bool keyboard=hid_subscribed(c,boot_mode,0);
            bool media=!boot_mode&&hid_subscribed(c,false,1);
            ready=wl_ch_hid_fits(mtu,boot_mode?8u:KM_KBD_REPORT_SIZE-1u,keyboard);
            flags=(unsigned int)keyboard|((unsigned int)media<<1)|((unsigned int)boot_mode<<2)|((unsigned int)ready<<3);
            bt_conn_unref(c);
        }
    }
    unsigned int state=(mtu<<4)|flags;
    if(state!=last){
        last=state;
        printk("[BT_HID] BT%d mtu=%u keyboard_ccc=%u media_ccc=%u boot=%u ready=%u\n",
            (int)atomic_get(&selected_id),mtu,flags&1u,(flags>>1)&1u,(flags>>2)&1u,(unsigned)ready);
    }
    return ready;
}
struct dfu_bond_match {const bt_addr_le_t *addr;bool found;};
static void dfu_bond_check(const struct bt_bond_info *info,void *data)
{
    struct dfu_bond_match *m=data;
    if(!bt_addr_le_cmp(m->addr,&info->addr))m->found=true;
}
bool wireless_ble_dfu_link(uint32_t epoch,uint8_t slot)
{
    if(!wireless_ble_ready()||!bt_settings_shared_healthy()||
       epoch!=(uint32_t)atomic_get(&link_epoch)||!slot||slot>BT_CHANNELS||
       slot!=(uint8_t)atomic_get(&selected_id))return false;
    struct bt_conn *c=peer_get();
    if(!c)return false;
    /* Stored bond consistency checked once per link epoch; every subsequent
     * packet still checks encrypted peer identity, epoch and backend health. */
    static uint32_t checked_epoch;
    static bool checked;
    unsigned int counts[BT_CHANNELS];
    int live=channel_bond_snapshot(counts);
    if(!checked||checked_epoch!=epoch){
        int saved=bt_settings_shared_count_bonds();
        checked=live>=0&&live==saved;checked_epoch=epoch;
    }
    struct dfu_bond_match m={.addr=bt_conn_get_dst(c)};
    if(m.addr)bt_foreach_bond(slot,dfu_bond_check,&m);
    bool ok=cfg_authorized(c)&&m.found&&checked&&live>=0&&counts[slot-1u]==1u;
    bt_conn_unref(c);return ok;
}
uint32_t wireless_ble_epoch(void){return (uint32_t)atomic_get(&link_epoch);}
uint8_t wireless_ble_leds(void){return wireless_ble_ready()?(uint8_t)atomic_get(&leds):0;}
int wireless_ble_pair_success(void)
{
    if(pair_failed_notice){pair_failed_notice=false;return -2;}
    int channel=(int)atomic_set(&paired_channel,-1);
    if(channel>=0){
        bt_set_bondable(false);
        pair_candidate=channel;pair_persist_deadline=k_uptime_get()+3000;
    }
    if(pair_candidate>=0){
        if(bt_settings_shared_healthy()&&bt_settings_shared_count_bonds()==expected_bonds+1&&
           channel_bonds_match((uint8_t)pair_candidate,true)){
            channel=pair_candidate;pair_candidate=-1;awaiting_pair=false;
            printk("[BT] PAIR_PERSIST_OK BT%d total=%d\n",channel+1,expected_bonds+1);
            remember_channel((uint8_t)channel);
            atomic_inc(&link_epoch);return channel;
        }
        if(k_uptime_get()>=pair_persist_deadline){
            printk("[BT] BOND_PERSIST_TIMEOUT; disconnect\n");
            wireless_ble_request(WL_CH_PAIR_TIMEOUT,(uint8_t)pair_candidate);
            pair_failed_notice=true;
            pair_candidate=-1;
        }
    }
    return -1;
}
int wireless_ble_send(const uint8_t *canonical,unsigned int len)
{
    if(!wireless_ble_ready())return -ENOTCONN;
    struct bt_conn *c=peer_get();
    if(!c)return -ENOTCONN;
    uint8_t report[KM_KBD_REPORT_SIZE];
    int rc=-EINVAL;
    if(len==KM_KBD_REPORT_SIZE||len==KM_MEDIA_REPORT_SIZE){
        memcpy(report,canonical,len);
        bool boot_mode=atomic_get(&boot)!=0;
        unsigned int n=km_lab_format_report(report,len,boot_mode);
        if(!n)rc=0;
        else{
            unsigned int index=canonical[0]==1?0u:1u;
            bool subscribed=hid_subscribed(c,boot_mode,index);
            unsigned int mtu=bt_gatt_get_mtu(c);
            /* Never queue unsubscribed consumer events ahead of the keyboard. */
            if(!boot_mode&&index==1u&&!subscribed)rc=0;
            else if(!wl_ch_hid_fits(mtu,boot_mode?8u:n-1u,subscribed))rc=-EAGAIN;
            else if(boot_mode)rc=bt_hids_boot_kb_inp_rep_send(&wl_hids,c,report,n,NULL);
            else rc=bt_hids_inp_rep_send(&wl_hids,c,index,report+1,n-1,NULL);
            static int previous_rc=INT_MIN;
            static uint32_t tx_log_epoch;
            uint32_t epoch=(uint32_t)atomic_get(&link_epoch);
            if(rc!=previous_rc||epoch!=tx_log_epoch){
                previous_rc=rc;tx_log_epoch=epoch;
                printk("[BT_HID] TX rc=%d mtu=%u report=%u\n",rc,mtu,index);
            }
        }
    }
    bt_conn_unref(c);return rc;
}

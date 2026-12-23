/* Product BLE transport prototype. Main-loop serializes channel transitions.
 * Keep disconnected/USB paths silent; one connection and one selected ID. */
#include "wireless_ble.h"
#include "bt_settings_shared.h"
#include "keymap_hid_lab.h"
#include <zephyr/sys/printk.h>
#include <errno.h>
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
#define BT_NAME CONFIG_BT_DEVICE_NAME
BT_HIDS_DEF(wl_hids,KM_KBD_REPORT_SIZE-1,KM_MEDIA_REPORT_SIZE-1,1);
static const struct bt_data ad[]={
    BT_DATA_BYTES(BT_DATA_FLAGS,BT_LE_AD_GENERAL|BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE,0xc1,0x03),
    BT_DATA_BYTES(BT_DATA_UUID16_ALL,BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL))
};
static const struct bt_data sd[]={BT_DATA(BT_DATA_NAME_COMPLETE,BT_NAME,sizeof(BT_NAME)-1)};
static struct k_spinlock lock;
static struct bt_conn *peer;
static atomic_t link_epoch,secured,suspended,boot,leds,advertising,enabled;
static atomic_t selected_id,pairing,paired_channel=ATOMIC_INIT(-1);
static bool initialized,pending,disconnect_requested;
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

static struct bt_conn *peer_get(void)
{
    k_spinlock_key_t k=k_spin_lock(&lock);
    struct bt_conn *c=peer?bt_conn_ref(peer):NULL;
    k_spin_unlock(&lock,k);return c;
}
static bool selected_peer(struct bt_conn *c)
{
    struct bt_conn_info info;
    return atomic_get(&enabled)&&!bt_conn_get_info(c,&info)&&
           info.id==(uint8_t)atomic_get(&selected_id)&&info.id!=0u;
}
static void notify_changed(enum bt_hids_notify_evt evt)
{ ARG_UNUSED(evt);atomic_inc(&link_epoch); }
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
    atomic_clear(&advertising);
    if(err){printk("[BT] CONNECT_FAIL rc=%u\n",(unsigned)err);return;}
    if(!selected_peer(c)||bt_hids_connected(&wl_hids,c)){
        (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);return;
    }
    atomic_clear(&secured);atomic_clear(&suspended);
    atomic_clear(&boot);atomic_clear(&leds);
    k_spinlock_key_t k=k_spin_lock(&lock);
    peer=bt_conn_ref(c);atomic_inc(&link_epoch);
    k_spin_unlock(&lock,k);
    printk("[BT] CONNECT BT%d\n",(int)atomic_get(&selected_id));
    if(bt_conn_set_security(c,BT_SECURITY_L2))
        (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
static void disconnected(struct bt_conn *c,uint8_t reason)
{
    printk("[BT] DISCONNECT reason=0x%02x\n",(unsigned)reason);
    struct bt_conn *old=NULL;
    k_spinlock_key_t k=k_spin_lock(&lock);
    if(peer==c){old=peer;peer=NULL;atomic_clear(&secured);
        atomic_clear(&leds);atomic_inc(&link_epoch);}
    k_spin_unlock(&lock,k);
    if(old){(void)bt_hids_disconnected(&wl_hids,c);bt_conn_unref(old);}
}
static void security_changed(struct bt_conn *c,bt_security_t level,enum bt_security_err err)
{
    if(!selected_peer(c))return;
    atomic_set(&secured,!err&&level>=BT_SECURITY_L2);atomic_inc(&link_epoch);
    printk("[BT] SECURITY BT%d level=%u err=%d\n",(int)atomic_get(&selected_id),(unsigned)level,(int)err);
    if(err||level<BT_SECURITY_L2)(void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
BT_CONN_CB_DEFINE(wl_callbacks)={
    .connected=connected,.disconnected=disconnected,.security_changed=security_changed
};
static void pairing_complete(struct bt_conn *c,bool bonded)
{
    if(bonded&&selected_peer(c)&&atomic_cas(&pairing,1,0)){
        int id=(int)atomic_get(&selected_id);
        atomic_set(&paired_channel,id-1);
        printk("[BT] BONDED BT%d\n",id);
    }
}
static void pairing_failed(struct bt_conn *c,enum bt_security_err reason)
{
    printk("[BT] PAIR_FAIL rc=%d\n",(int)reason);
    (void)bt_conn_disconnect(c,BT_HCI_ERR_REMOTE_USER_TERM_CONN);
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
    if(!count)return -EIO;
    for(size_t i=1;i<count&&i<=BT_CHANNELS;++i){
        /* Existing IDs must be static random, never the public/default ID.
         * An empty slot is reset in place, not assigned to a different channel. */
        if(!bt_addr_le_cmp(&addresses[i],BT_ADDR_LE_ANY)){
            int id=bt_id_reset((uint8_t)i,NULL,NULL);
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
    }
    initialized=!rc;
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
    atomic_set(&selected_id,id);
    bt_set_bondable(pair);
    atomic_set(&advertising,1);
    rc=bt_le_adv_start(&param,ad,ARRAY_SIZE(ad),sd,ARRAY_SIZE(sd));
    if(rc)atomic_clear(&advertising);
    return rc;
}
static void stop_adv(void)
{
    if(atomic_get(&advertising)){
        int rc=bt_le_adv_stop();
        if(!rc||rc==-EALREADY)atomic_clear(&advertising);
    }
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
    if(!on){atomic_clear(&pairing);atomic_set(&paired_channel,-1);}
}
void wireless_ble_request(enum wl_ch_event e,uint8_t channel)
{
    if(!atomic_get(&enabled)||channel>WL_CH_RF)return;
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
    atomic_inc(&link_epoch);
}
void wireless_ble_service(void)
{
    if(!initialized&&!pending)return;
    if(!bt_settings_shared_healthy()&&atomic_get(&enabled)){
        printk("[BT] STORAGE_FAULT; disable radio\n");
        wireless_ble_enable(false);
        initialized=false;
        /* Still finish the pending disconnect below. */
    }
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
        if(rc)atomic_clear(&pairing);
        retry_at=k_uptime_get()+1000;
        printk("[BT] %s BT%u rc=%d\n",pair?"PAIR":"SELECT",id,rc);
        if(!pair&&rc==-ENOENT)printk("[BT] SELECT_UNBONDED BT%u; long press to pair\n",id);
        if(rc&&pair)atomic_set(&selected_id,0);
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
        }
        return;
    }
    /* Retry a failed connection in the same explicit pairing window only.
     * Do not regenerate the identity. The channel policy cancels at timeout. */
    if(!atomic_get(&enabled)||atomic_get(&advertising)||
       !atomic_get(&selected_id)||k_uptime_get()<retry_at)return;
    bool pair=awaiting_pair&&atomic_get(&pairing);
    if(awaiting_pair&&!pair)return; /* bond persistence in progress */
    struct bt_conn *c=peer_get();
    if(c){bt_conn_unref(c);return;}
    retry_at=k_uptime_get()+1000;
    int rc=start_adv((uint8_t)atomic_get(&selected_id),pair);
    if(pair)printk("[BT] PAIR_RETRY BT%d rc=%d\n",(int)atomic_get(&selected_id),rc);
}
bool wireless_ble_available(void){return initialized&&bt_settings_shared_healthy();}
bool wireless_ble_ready(void)
{
    return initialized&&atomic_get(&enabled)&&atomic_get(&secured)&&
           !atomic_get(&suspended)&&!pending&&!awaiting_pair;
}
uint32_t wireless_ble_epoch(void){return (uint32_t)atomic_get(&link_epoch);}
uint8_t wireless_ble_leds(void){return wireless_ble_ready()?(uint8_t)atomic_get(&leds):0;}
int wireless_ble_pair_success(void)
{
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
            atomic_inc(&link_epoch);return channel;
        }
        if(k_uptime_get()>=pair_persist_deadline){
            printk("[BT] BOND_PERSIST_TIMEOUT; disconnect\n");
            wireless_ble_request(WL_CH_PAIR_TIMEOUT,(uint8_t)pair_candidate);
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
        else if(boot_mode)rc=bt_hids_boot_kb_inp_rep_send(&wl_hids,c,report,n,NULL);
        else rc=bt_hids_inp_rep_send(&wl_hids,c,canonical[0]==1?0:1,report+1,n-1,NULL);
    }
    bt_conn_unref(c);return rc;
}

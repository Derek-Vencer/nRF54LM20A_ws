#ifndef NRF54LM20A_WIRELESS_CHANNEL_POLICY_H
#define NRF54LM20A_WIRELESS_CHANNEL_POLICY_H
#include <stdbool.h>
#include <stdint.h>

/* Pure policy; caller supplies debounced physical edges and time.
 * USB, transition, invalid power or DFU must pass enable=false. */
/* Local rendering/input may run without a usable BLE stack. Neither may
 * bypass qualified power or exclusive DFU ownership. */
static inline bool wl_local_allowed(bool power,bool dfu_locked,bool dfu_owned)
{ return power&&!dfu_locked&&!dfu_owned; }
static inline bool wl_ble_allowed(bool local,bool available)
{ return local&&available; }
#define WL_CH_COUNT 5u
#define WL_CH_RF 4u
#define WL_CH_HOLD_MS 5000u
#define WL_CH_PAIR_WINDOW_MS 60000u
#define WL_CH_PAIR_HALF_MS 50u
#define WL_CH_SWITCH_HALF_MS 150u
#define WL_CH_SWITCH_MS (6u * WL_CH_SWITCH_HALF_MS)
enum wl_ch_event { WL_CH_NONE, WL_CH_SELECT, WL_CH_PAIR, WL_CH_RF_RESERVED,
                   WL_CH_PAIR_TIMEOUT, WL_CH_CANCEL };
enum wl_ch_indicator { WL_CH_DARK, WL_CH_FLASH_THREE, WL_CH_PAIR_FLASH };
struct wl_ch_policy {
    bool enabled, held, long_sent;
    uint8_t selected, held_channel, held_r, held_s;
    uint8_t led_r, led_s;
    uint32_t pressed_at, indicator_at;
    enum wl_ch_indicator indicator;
};
static inline void wl_ch_init(struct wl_ch_policy *p)
{ *p=(struct wl_ch_policy){0}; }
static inline enum wl_ch_event wl_ch_enable(struct wl_ch_policy *p,bool enabled)
{
    if(!enabled){
        bool was_enabled=p->enabled;
        p->enabled=false;p->held=false;p->long_sent=false;p->indicator=WL_CH_DARK;
        return was_enabled?WL_CH_CANCEL:WL_CH_NONE;
    }
    p->enabled=true;
    return WL_CH_NONE;
}
static inline enum wl_ch_event wl_ch_trigger(struct wl_ch_policy *p,bool long_press,uint32_t now)
{
    p->selected=p->held_channel;
    p->led_r=p->held_r;p->led_s=p->held_s;p->indicator_at=now;
    if(long_press&&p->selected!=WL_CH_RF){
        p->indicator=WL_CH_PAIR_FLASH;
        return WL_CH_PAIR;
    }
    p->indicator=WL_CH_FLASH_THREE;
    return long_press?WL_CH_RF_RESERVED:WL_CH_SELECT;
}
static inline enum wl_ch_event wl_ch_edge(struct wl_ch_policy *p,uint8_t channel,
                                         uint8_t r,uint8_t s,bool down,uint32_t now)
{
    if(!p->enabled||channel>=WL_CH_COUNT)return WL_CH_NONE;
    if(down){
        if(p->held)return WL_CH_NONE;
        p->held=true;p->long_sent=false;p->held_channel=channel;
        p->held_r=r;p->held_s=s;p->pressed_at=now;
        return WL_CH_NONE;
    }
    if(!p->held||p->held_r!=r||p->held_s!=s)return WL_CH_NONE;
    p->held=false;
    if(p->long_sent)return WL_CH_NONE;
    return wl_ch_trigger(p,(uint32_t)(now-p->pressed_at)>=WL_CH_HOLD_MS,now);
}
static inline enum wl_ch_event wl_ch_tick(struct wl_ch_policy *p,uint32_t now)
{
    if(!p->enabled)return WL_CH_NONE;
    if(p->held&&!p->long_sent&&(uint32_t)(now-p->pressed_at)>=WL_CH_HOLD_MS){
        p->long_sent=true;
        return wl_ch_trigger(p,true,now);
    }
    if(p->indicator==WL_CH_FLASH_THREE&&(uint32_t)(now-p->indicator_at)>=WL_CH_SWITCH_MS)
        p->indicator=WL_CH_DARK;
    if(p->indicator==WL_CH_PAIR_FLASH&&(uint32_t)(now-p->indicator_at)>=WL_CH_PAIR_WINDOW_MS){
        p->indicator=WL_CH_DARK;
        return WL_CH_PAIR_TIMEOUT;
    }
    return WL_CH_NONE;
}
static inline bool wl_ch_pair_done(struct wl_ch_policy *p,uint8_t channel)
{
    if(!p->enabled||p->indicator!=WL_CH_PAIR_FLASH||p->selected!=channel)return false;
    p->indicator=WL_CH_DARK;
    return true;
}
static inline bool wl_ch_indicator_active(const struct wl_ch_policy *p)
{ return p->enabled&&p->indicator!=WL_CH_DARK; }
static inline bool wl_ch_led_on(const struct wl_ch_policy *p,uint32_t now)
{
    if(!wl_ch_indicator_active(p))return false;
    uint32_t age=now-p->indicator_at;
    uint32_t limit=p->indicator==WL_CH_PAIR_FLASH?WL_CH_PAIR_WINDOW_MS:WL_CH_SWITCH_MS;
    uint32_t half=p->indicator==WL_CH_PAIR_FLASH?WL_CH_PAIR_HALF_MS:WL_CH_SWITCH_HALF_MS;
    return age<limit && (age/half)%2u==0;
}
/* Restore the saved bonded BT slot, or the first retained bond. Blank or
 * invalid records default to BT1; never start open advertising on restore. */
static inline uint8_t wl_ch_restore(uint8_t saved,const unsigned int live[WL_CH_RF])
{
    if(saved<WL_CH_RF&&live[saved]==1u)return saved;
    for(uint8_t i=0;i<WL_CH_RF;++i)if(live[i]==1u)return i;
    return 0;
}
/* 1, 2, 4, 8, 16, 30 seconds; saturating even on persistent stale host keys. */
static inline uint32_t wl_ch_retry_ms(unsigned int failures)
{ return failures>=5u?30000u:1000u<<failures; }

/* Retry only an ambiguous security failure followed by HCI connection
 * establishment failure; actual authentication/key failures remain fatal.
 * The original explicit pairing window and selected identity are unchanged. */
#define WL_CH_PAIR_ESTABLISH_RETRIES 3u
static inline bool wl_ch_pair_establish_retry(bool ambiguous,bool establish_failed,
                                             unsigned int retries)
{ return ambiguous&&establish_failed&&retries<WL_CH_PAIR_ESTABLISH_RETRIES; }
/* Non-blocking handoff and bounded filtered advertising refresh. Unsigned
 * subtraction handles the 32-bit monotonic millisecond wrap. */
#define WL_CH_HANDOFF_MS 200u
#define WL_CH_ADV_REFRESH_MAX 2u
static inline bool wl_ch_handoff_ready(bool transition,uint32_t ended,uint32_t now)
{ return !transition&&(uint32_t)(now-ended)>=WL_CH_HANDOFF_MS; }
static inline bool wl_ch_adv_refresh_due(bool active,bool advertising,bool pairing,
    bool dfu,unsigned int refreshes,uint32_t started,uint32_t now)
{
    return active&&advertising&&!pairing&&!dfu&&refreshes<WL_CH_ADV_REFRESH_MAX&&
           (uint32_t)(now-started)>=(8000u<<refreshes);
}
/* ATT notification contains opcode and 16-bit attribute handle. */
static inline bool wl_ch_hid_fits(unsigned int mtu,unsigned int payload,bool subscribed)
{ return subscribed&&mtu>=3u&&payload<=mtu-3u; }

/* Compare the live per-identity bond counts after scoped reset or pairing.
 * Each BT channel permits one peer, RF and default identity are excluded. */
static inline bool wl_ch_bond_scope_matches(const unsigned int before[WL_CH_RF],
    const unsigned int live[WL_CH_RF],uint8_t channel,bool paired)
{
    if(channel>=WL_CH_RF)return false;
    for(unsigned int i=0;i<WL_CH_RF;++i){
        if(before[i]>1u||live[i]>1u)return false;
        if(live[i]!=(i==channel?(paired?1u:0u):before[i]))return false;
    }
    return true;
}
#endif

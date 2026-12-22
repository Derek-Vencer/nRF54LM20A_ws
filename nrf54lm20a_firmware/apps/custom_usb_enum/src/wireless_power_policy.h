#ifndef NRF54LM20A_WIRELESS_POWER_POLICY_H
#define NRF54LM20A_WIRELESS_POWER_POLICY_H
#include <stdint.h>
#include <stdbool.h>
/* SW_STATUS bit 0, VBUS_DETECT bit 1, raw active-low.
 * Reports intent, not measured supply source. */
enum wl_supply_mode { WL_UNKNOWN, WL_USB, WL_WIRELESS_USB, WL_BATTERY_REQUEST, WL_OFF_REQUEST };
static inline enum wl_supply_mode wl_mode(uint8_t stable, uint8_t stable_valid, uint8_t raw, uint8_t raw_valid)
{
    if ((stable_valid & raw_valid & 3u) != 3u || ((stable ^ raw) & 3u)) return WL_UNKNOWN;
    switch (stable & 3u) {
    case 0: return WL_WIRELESS_USB;
    case 1: return WL_USB;
    case 2: return WL_BATTERY_REQUEST;
    default: return WL_OFF_REQUEST;
    }
}
/* TI SLUSEG2D REG16, REG18. Never initiate ship/reset/shutdown or OTG.
 * REG16: clear FORCE_IBATDIS, EN_CHG, EN_HIZ, FORCE_PMID_DIS and WD_RST;
 * disable watchdog while charging remains inhibited; preserve auto battery OVP discharge.
 * REG18: clear EN_OTG, BATFET_CTRL_WVBUS and BATFET_CTRL. */
static inline uint8_t wl_ctrl1_inhibit(uint8_t v) { return (uint8_t)(v & ~0x7fu); }
static inline uint8_t wl_ctrl3_normal(uint8_t v) { return (uint8_t)(v & ~0x4bu); }
static inline bool wl_id_ok(uint8_t v) { return (v & 0xf8u) == 0 && (v & 7u) != 0; }
static inline bool wl_can_write(enum wl_supply_mode mode, bool ce_high, bool vbus_now)
{
    return ce_high && vbus_now && mode == WL_USB;
}
/* BQ27427 TRM 5.1: only query subcommands (no configuration mutations). */
static inline bool wl_gauge_query_allowed(uint16_t cmd)
{
    return cmd==0x0000u || cmd==0x0001u || cmd==0x0002u ||
           cmd==0x0004u || cmd==0x0008u;
}
/* Maintain the latch through VBUS debounce; switch-off or invalid switch
 * releases immediately. Never arm solely from a cable/USB event. */
static inline bool wl_hold_wanted(bool was_held,bool wireless_switch,bool path_ready)
{
    return wireless_switch && (was_held || path_ready);
}
static inline bool wl_path_normal(uint8_t c1,uint8_t c3,uint8_t fault)
{
    return !(c1 & 0x7bu) && !(c3 & 0x4bu) && !(fault & 0x78u);
}
/* VBUS_STAT=0 alone is not proof of battery operation (auto detection
 * can be disabled). Require independent VBUS/PG/mode agreement. */
enum wl_source { WL_SOURCE_UNKNOWN, WL_SOURCE_USB, WL_SOURCE_BATTERY_CANDIDATE };
static inline enum wl_source wl_source_eval(enum wl_supply_mode mode,int pg_raw,
    uint8_t stat1,uint8_t c3,uint8_t fault)
{
    if((c3 & 0x4bu) || (fault & 0x78u))return WL_SOURCE_UNKNOWN;
    if((mode==WL_USB||mode==WL_WIRELESS_USB)&&pg_raw==0&&
       (stat1&7u)!=0u&&(stat1&7u)!=7u)return WL_SOURCE_USB;
    if(mode==WL_BATTERY_REQUEST&&pg_raw==1&&(stat1&7u)==0)
        return WL_SOURCE_BATTERY_CANDIDATE;
    return WL_SOURCE_UNKNOWN;
}
#endif

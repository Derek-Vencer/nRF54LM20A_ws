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
 * REG16: clear FORCE_IBATDIS, EN_CHG and WD_RST; preserve remaining bits.
 * REG18: clear EN_OTG, BATFET_CTRL_WVBUS and BATFET_CTRL. */
static inline uint8_t wl_ctrl1_inhibit(uint8_t v) { return (uint8_t)(v & ~0x64u); }
static inline uint8_t wl_ctrl3_normal(uint8_t v) { return (uint8_t)(v & ~0x4bu); }
static inline bool wl_id_ok(uint8_t v) { return (v & 0xf8u) == 0 && (v & 7u) != 0; }
static inline bool wl_can_write(enum wl_supply_mode mode, bool ce_high, bool vbus_now)
{
    return ce_high && vbus_now && (mode == WL_USB || mode == WL_WIRELESS_USB);
}
#endif

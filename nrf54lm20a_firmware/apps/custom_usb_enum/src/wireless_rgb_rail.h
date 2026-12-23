#ifndef WIRELESS_RGB_RAIL_H
#define WIRELESS_RGB_RAIL_H
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include "debug_hid.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include <zephyr/sys/printk.h>
/* Essential transition/error events remain visible with USB debug disabled. */
#define RGB_EVENT_LOG(fmt, ...) printk(fmt "\n", __VA_ARGS__)
#else
#define RGB_EVENT_LOG(...) nrf54lm20a_usb_debug_printf(__VA_ARGS__)
#endif

/* Both RGB paths already serialize ownership through rgb_lab/rgb_fx.
 * SDB is held inactive for power-up/reset and lowered before boost-off.
 * LCD_PWR remains inactive; no LCD, charger or battery control here. */
#ifdef NRF54LM20A_WIRELESS_FULL
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
bool wireless_rgb_permission(bool vbus);
#endif
#define RGB_WL_NODE DT_NODELABEL(wireless_bsp)
static const struct gpio_dt_spec rgb_boost=GPIO_DT_SPEC_GET(RGB_WL_NODE,dcdc_en_gpios);
static const struct gpio_dt_spec rgb_lcd=GPIO_DT_SPEC_GET(RGB_WL_NODE,lcd_pwr_gpios);
static const struct gpio_dt_spec rgb_sw=GPIO_DT_SPEC_GET(RGB_WL_NODE,sw_status_gpios);
static const struct gpio_dt_spec rgb_vbus=GPIO_DT_SPEC_GET(RGB_WL_NODE,vbus_detect_gpios);
static inline bool rgb_rail_allowed(void)
{
    /* Immediate raw guard in the worker; stable mode + USB configuration
     * are checked in main before admitting any session. */
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    if(gpio_pin_get_raw(rgb_sw.port,rgb_sw.pin)==0){
        int vbus=gpio_pin_get_raw(rgb_vbus.port,rgb_vbus.pin);
        return vbus>=0&&wireless_rgb_permission(vbus==0);
    }
#endif
    return gpio_pin_get_raw(rgb_sw.port,rgb_sw.pin)==1 &&
           gpio_pin_get_raw(rgb_vbus.port,rgb_vbus.pin)==0;
}
static inline int rgb_rail_init(void)
{
    if(!gpio_is_ready_dt(&rgb_boost)||!gpio_is_ready_dt(&rgb_lcd))return -ENODEV;
    int rc=gpio_pin_configure_dt(&rgb_boost,GPIO_OUTPUT_INACTIVE);
    if(!rc)rc=gpio_pin_configure_dt(&rgb_lcd,GPIO_OUTPUT_INACTIVE);
    RGB_EVENT_LOG("[RGB_RAIL] INIT boost=OFF lcd=OFF rc=%d",rc);
    return rc;
}
static inline int rgb_rail_on(void)
{
    if(!rgb_rail_allowed())return -ECANCELED;
    int rc=gpio_pin_set_dt(&rgb_lcd,0);
    if(!rc)rc=gpio_pin_set_dt(&rgb_boost,1);
    RGB_EVENT_LOG("[RGB_RAIL] DCDC_EN=1 lcd=OFF rc=%d",rc);
    /* Bench settling guard, not a voltage measurement. */
    return rc;
}
static inline int rgb_rail_off(void)
{
    int rc=gpio_pin_set_dt(&rgb_boost,0);
    RGB_EVENT_LOG("[RGB_RAIL] DCDC_EN=0 rc=%d",rc);
    return rc;
}
static inline bool rgb_probe_slot(unsigned int i){return i!=2u;}
#else
static inline bool rgb_rail_allowed(void){return true;}
static inline int rgb_rail_init(void){return 0;}
static inline int rgb_rail_on(void){return 0;}
static inline int rgb_rail_off(void){return 0;}
static inline bool rgb_probe_slot(unsigned int i){(void)i;return true;}
#endif
#endif

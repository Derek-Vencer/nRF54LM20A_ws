/* Wireless PCBA input diagnostics. The separately gated power lab consumes
 * validated samples; this module itself does not control rails or charging. */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include "gpio_input_filter.h"
#include "wireless_input.h"
#include "debug_hid.h"
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
#include "wireless_power.h"
#endif

#define BSP DT_NODELABEL(wireless_bsp)
#define PIN(prop) GPIO_DT_SPEC_GET(BSP, prop)
#define SAMPLE_MS 10
#define CHANGE_LOG_MS 100
#define PERIODIC_LOG_MS 1000
enum { SW, VBUS, TIER1, TIER2, PG, VBAT_INT, CHG_SENSE, ALARM };
#define B(i) ((uint8_t)(1u << (i)))
static const struct gpio_dt_spec pins[] = {
    PIN(sw_status_gpios), PIN(vbus_detect_gpios),
    PIN(tier_select1_gpios), PIN(tier_select2_gpios),
    PIN(pg_gpios), PIN(vbat_int_gpios), PIN(chg_sense_gpios), PIN(alarm_gpios),
};
static const char *const names[] = {
    "SW_STATUS", "VBUS_DETECT", "TIER_SELECT1", "TIER_SELECT2",
    "PG", "VBAT_INT", "CHG_SENSE", "ALARM",
};
BUILD_ASSERT(ARRAY_SIZE(pins) == GPIO_INPUT_COUNT);
BUILD_ASSERT(ARRAY_SIZE(names) == GPIO_INPUT_COUNT);
static struct gpio_input_filter filtered;
static uint8_t configured, raw, valid;
static bool dirty, usb_seen;
static int64_t next_sample, next_report;
static unsigned int read_errors, irq_falls;
static char level(uint8_t values, uint8_t mask, unsigned int i)
{
    return !(mask & B(i)) ? '?' : (values & B(i)) ? 'H' : 'L';
}
static const char *layout_name(void)
{
    if ((filtered.valid & (B(TIER1) | B(TIER2))) != (B(TIER1) | B(TIER2))) return "UNKNOWN";
    unsigned int tier = ((filtered.stable & B(TIER1)) ? 2u : 0u) |
                        ((filtered.stable & B(TIER2)) ? 1u : 0u);
    static const char *const layouts[] = {"US", "EU_RESERVED", "JP", "UNKNOWN"};
    return layouts[tier];
}
static const char *mode_name(void)
{
    if ((filtered.valid & (B(SW) | B(VBUS))) != (B(SW) | B(VBUS))) return "UNKNOWN";
    if (!(filtered.stable & B(SW))) return "WIRELESS";
    return (filtered.stable & B(VBUS)) ? "OFF_REQUEST" : "USB";
}
void wireless_input_init(void)
{
    int rc = gpio_input_filter_selftest();
    if (rc) {
        printk("[WIRELESS_GPIO] FILTER_SELFTEST FAIL line=%d; GPIO blocked\n", rc);
        return;
    }
    printk("[WIRELESS_GPIO] FILTER_SELFTEST PASS; poll=10ms stable=3 samples\n");
    for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
        if (!gpio_is_ready_dt(&pins[i])) {
            printk("[WIRELESS_GPIO] CONFIG %s controller not ready\n", names[i]);
            continue;
        }
        /* VBUS detector Q4 is open drain; only this input gets a weak
         * pull-up. All others have external straps/pulls, especially 100k
         * language straps. Raw reads deliberately ignore active-low flags. */
        gpio_flags_t flags = GPIO_INPUT | (i == VBUS ? GPIO_PULL_UP : 0);
        rc = gpio_pin_configure_dt(&pins[i], flags);
        printk("[WIRELESS_GPIO] CONFIG %s rc=%d pull=%s\n", names[i], rc,
               i == VBUS ? "UP" : "NONE");
        if (!rc) configured |= B(i);
    }
    dirty = true;
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
    wireless_power_init();
#endif
}
static void report(bool usb_configured)
{
    nrf54lm20a_usb_debug_printf(
        "[WIRELESS_GPIO] SW_STATUS=%c VBUS_DETECT=%c TIER_SELECT1=%c TIER_SELECT2=%c layout=%s mode=%s usb_cfg=%u",
        level(filtered.stable, filtered.valid, SW),
        level(filtered.stable, filtered.valid, VBUS),
        level(filtered.stable, filtered.valid, TIER1),
        level(filtered.stable, filtered.valid, TIER2),
        layout_name(), mode_name(), (unsigned int)usb_configured);
#ifdef NRF54LM20A_WIRELESS_FULL
    nrf54lm20a_usb_debug_printf("[LAYOUT] detected=%s active=JP override=1",layout_name());
#endif
    const bool known=(filtered.valid & (B(SW)|B(VBUS)))==(B(SW)|B(VBUS));
    const bool cable=known && !(filtered.stable & B(VBUS));
    const bool wireless=known && !(filtered.stable & B(SW));
    nrf54lm20a_usb_debug_printf("[WIRELESS_SUPPLY] t=%ums intent=%s usb_cfg=%u vbus=%c pg=%c source=UNVERIFIED",
        (unsigned)k_uptime_get(), !known ? "UNKNOWN" : cable ? "USB_PRESENT" : wireless ? "BATTERY_REQUEST" : "OFF_REQUEST",
        (unsigned)usb_configured,level(raw,valid,VBUS),level(raw,valid,PG));
    nrf54lm20a_usb_debug_printf(
        "[WIRELESS_POWER] PG=%c VBAT_INT=%c CHG_SENSE=%c ALARM=%c raw=0x%02x valid=0x%02x stable=0x%02x stable_valid=0x%02x cfg=0x%02x read_err=%u int_fall_sampled=%u",
        level(raw, valid, PG), level(raw, valid, VBAT_INT),
        level(raw, valid, CHG_SENSE), level(raw, valid, ALARM),
        (unsigned int)raw, (unsigned int)valid, (unsigned int)filtered.stable,
        (unsigned int)filtered.valid, (unsigned int)configured, read_errors, irq_falls);
}
void wireless_input_service(int64_t now, bool usb_configured)
{
    static int64_t last_report = -CHANGE_LOG_MS;
    if (now >= next_sample) {
        uint8_t new_raw = 0, new_valid = 0;
        next_sample = now + SAMPLE_MS; /* no synthetic catch-up samples */
        for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
            if (!(configured & B(i))) continue;
            int value = gpio_pin_get_raw(pins[i].port, pins[i].pin);
            if (value < 0) { ++read_errors; continue; }
            new_valid |= B(i);
            if (value) new_raw |= B(i);
        }
        if ((valid & new_valid & B(VBAT_INT)) &&
            (raw & B(VBAT_INT)) && !(new_raw & B(VBAT_INT))) ++irq_falls;
        if (raw != new_raw || valid != new_valid) dirty = true;
        raw = new_raw; valid = new_valid;
        if (gpio_input_filter_step(&filtered, raw, valid)) dirty = true;
    }
    if (usb_configured != usb_seen) {
        usb_seen = usb_configured;
        dirty = true;
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] USB_EDGE cfg=%u SW_RAW=%c VBUS_RAW=%c VBUS_STABLE=%c PG_RAW=%c PWR_EN=SCOPE",
            (unsigned)usb_configured, level(raw, valid, SW), level(raw, valid, VBUS),
            level(filtered.stable, filtered.valid, VBUS), level(raw, valid, PG));
        report(usb_configured);
        dirty = false;
        last_report = now;
        next_report = now + PERIODIC_LOG_MS;
    }
    if (now >= next_report || (dirty && now - last_report >= CHANGE_LOG_MS)) {
        report(usb_configured);
        dirty = false;
        last_report = now;
        next_report = now + PERIODIC_LOG_MS;
    }
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
    wireless_power_service(now, wl_mode(filtered.stable, filtered.valid, raw, valid), usb_configured);
#endif
}

/* DFU gate: validated sample AND immediate physical level, main-loop only. */
bool wireless_input_vbus_present(void)
{
    return (configured & filtered.valid & B(VBUS)) &&
        !(filtered.stable & B(VBUS)) &&
        gpio_pin_get_raw(pins[VBUS].port, pins[VBUS].pin)==0;
}

bool wireless_input_vbus_absent(void)
{
    return (configured & filtered.valid & B(VBUS)) &&
        (filtered.stable & B(VBUS)) &&
        gpio_pin_get_raw(pins[VBUS].port,pins[VBUS].pin)==1;
}

bool wireless_input_usb_mode(void)
{
    return wireless_input_vbus_present() &&
        (configured & filtered.valid & B(SW)) &&
        (filtered.stable & B(SW)) &&
        gpio_pin_get_raw(pins[SW].port,pins[SW].pin)==1;
}

bool wireless_input_wireless_switch(void)
{
    return (configured & filtered.valid & B(SW)) &&
        !(filtered.stable & B(SW)) &&
        gpio_pin_get_raw(pins[SW].port,pins[SW].pin)==0;
}
int wireless_input_pg_raw(void)
{
    return (configured & B(PG)) ? gpio_pin_get_raw(pins[PG].port,pins[PG].pin) : -1;
}

int wireless_input_alarm_raw(void)
{
    return (configured & B(ALARM)) ? gpio_pin_get_raw(pins[ALARM].port,pins[ALARM].pin) : -1;
}

/* Live raw reads only: STAT and INT are open-drain inputs, never driven. */
int wireless_input_chg_sense_raw(void)
{
    return (configured & B(CHG_SENSE)) ? gpio_pin_get_raw(pins[CHG_SENSE].port,pins[CHG_SENSE].pin) : -1;
}
int wireless_input_vbat_int_raw(void)
{
    return (configured & B(VBAT_INT)) ? gpio_pin_get_raw(pins[VBAT_INT].port,pins[VBAT_INT].pin) : -1;
}

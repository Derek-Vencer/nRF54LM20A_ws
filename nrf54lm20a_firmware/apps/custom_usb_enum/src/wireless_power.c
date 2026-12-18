/* Signed JP_WIRELESS battery-path lab. TI SLUSEG2D / SLUUCD5B.
 * No charge voltage/current, NTC, QON, PWR_CTRL, boost, LCD or radio writes. */
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include <errno.h>
#include "wireless_input.h"
#include "wireless_power.h"
#include "debug_hid.h"
#define CHARGER 0x6b
#define GAUGE 0x55
#define CTRL1 0x16
#define CTRL3 0x18
static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(battery_bus));
static const struct gpio_dt_spec ce = GPIO_DT_SPEC_GET(DT_NODELABEL(wireless_bsp), chg_en_gpios);
static bool ce_configured;
static int64_t next_poll;
static enum wl_supply_mode last_mode;
static int rd8(uint8_t reg, uint8_t *v)
{
    return i2c_reg_read_byte(bus, CHARGER, reg, v);
}
static int gauge16(uint8_t reg, uint16_t *v)
{
    uint8_t data[2];
    int rc = i2c_write_read(bus, GAUGE, &reg, 1, data, sizeof(data));
    if (!rc) *v = sys_get_le16(data);
    return rc;
}
static bool charge_disabled_pin(void)
{
    return ce_configured && gpio_pin_get_raw(ce.port, ce.pin) == 1;
}
static int update_ctrl(uint8_t reg, uint8_t prev, uint8_t wanted, uint8_t *actual,
                       enum wl_supply_mode mode)
{
    if (prev == wanted) return 0;
    if (!wl_can_write(mode, charge_disabled_pin(), wireless_input_vbus_present()))
        return -EAGAIN;
    int rc = i2c_reg_write_byte(bus, CHARGER, reg, wanted);
    if (rc) return rc;
    rc = rd8(reg, actual);
    if (rc) return rc;
    uint8_t mask = reg == CTRL1 ? 0x60u : 0x4bu;
    return (*actual & mask) == (wanted & mask) ? 0 : -EIO;
}
void wireless_power_init(void)
{
    /* Active-low CE: inactive high with input buffer enabled for readback.
     * External pull-up keeps CE high during MCU reset. */
    int rc = gpio_is_ready_dt(&ce) ?
        gpio_pin_configure_dt(&ce, GPIO_OUTPUT_INACTIVE | GPIO_INPUT) : -ENODEV;
    ce_configured = rc == 0;
    printk("[WIRELESS_POWER] INIT CE_INHIBIT rc=%d readback=%u i2c_ready=%u PWR_CTRL=UNTOUCHED QON=UNTOUCHED\n",
        rc, (unsigned)charge_disabled_pin(), (unsigned)device_is_ready(bus));
}
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured)
{
    static const char *const names[] = {"UNKNOWN","USB","WIRELESS_USB","BATTERY_REQUEST","OFF_REQUEST"};
    if (mode == WL_UNKNOWN || (now < next_poll && mode == last_mode)) return;
    last_mode = mode;
    next_poll = now + 2000;
    if (!device_is_ready(bus) || !charge_disabled_pin()) {
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s BLOCKED ce=%u i2c=%u",
            names[mode], (unsigned)charge_disabled_pin(), (unsigned)device_is_ready(bus));
        return;
    }
    uint8_t id=0, ctrl1=0, ctrl3=0, st0=0, st1=0, fault=0;
    int rc = rd8(0x38, &id);
    if (!rc && !wl_id_ok(id)) rc = -ENODEV;
    if (!rc) rc = rd8(CTRL1, &ctrl1);
    if (!rc) rc = rd8(CTRL3, &ctrl3);
    if (!rc && usb_configured && wl_can_write(mode, charge_disabled_pin(), wireless_input_vbus_present())) {
        rc = update_ctrl(CTRL1, ctrl1, wl_ctrl1_inhibit(ctrl1), &ctrl1, mode);
        if (!rc) rc = update_ctrl(CTRL3, ctrl3, wl_ctrl3_normal(ctrl3), &ctrl3, mode);
    }
    if (!rc) rc = rd8(0x1d, &st0);
    if (!rc) rc = rd8(0x1e, &st1);
    if (!rc) rc = rd8(0x1f, &fault);
    if (rc) {
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s U6 rc=%d id=0x%02x no_verified_path",
            names[mode], rc, (unsigned)id);
    } else {
        bool normal = (ctrl3 & 0x4bu) == 0;
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s U6 rc=0 id=0x%02x CE=H C1=0x%02x C3=0x%02x BATFET=%s STAT0=0x%02x STAT1=0x%02x FAULT=0x%02x",
            names[mode], (unsigned)id, (unsigned)ctrl1, (unsigned)ctrl3,
            normal ? "NORMAL" : "NOT_NORMAL", (unsigned)st0, (unsigned)st1, (unsigned)fault);
    }
    /* BQ27427 standard commands: read only, one command per 2 s at most.
     * Track failing register separately, preserving the other diagnostics.
     * Never enter CFGUPDATE or unseal the gauge. */
    static const uint8_t regs[] = {0x04, 0x06, 0x10, 0x1c};
    static const char *const labels[] = {"VOLT", "FLAGS", "AVG_CURRENT", "SOC"};
    static uint16_t values[4];
    static uint8_t index, valid;
    static int64_t next_gauge;
    if (now < next_gauge) return;
    next_gauge = now + 2000;
    int grc = gauge16(regs[index], &values[index]);
    if (grc) valid &= (uint8_t)~(1u << index);
    else valid |= (uint8_t)(1u << index);
    nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 addr=0x55 reg=0x%02x %s rc=%d raw=0x%04x valid=0x%02x",
        (unsigned)regs[index], labels[index], grc,
        grc ? 0u : (unsigned)values[index], (unsigned)valid);
    index = (uint8_t)((index + 1u) % 4u);
    if (index == 0 && valid == 0x0f) {
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 mV=%u mA=%d SOC_RAW=%u FLAGS=0x%04x gauge_model=UNVERIFIED",
            (unsigned)values[0], (int)(int16_t)values[2], (unsigned)values[3], (unsigned)values[1]);
    }
}

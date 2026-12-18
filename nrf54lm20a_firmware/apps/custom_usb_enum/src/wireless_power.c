/* Signed JP_WIRELESS battery-path lab. TI SLUSEG2D / SLUUCD5B.
 * PWR_CTRL hold is qualified by physical switch and U6 readback.
 * No charge voltage/current, NTC, QON, boost, LCD or radio writes. */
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
static const struct gpio_dt_spec hold = GPIO_DT_SPEC_GET(DT_NODELABEL(wireless_bsp), pwr_ctrl_gpios);
static bool ce_configured, hold_configured, hold_active;
static int64_t next_watchdog, next_alive;
static enum wl_source last_source, previous_source;
static const char *source_name(enum wl_source source)
{
    return source==WL_SOURCE_USB?"USB":source==WL_SOURCE_BATTERY_CANDIDATE?"BATTERY_CANDIDATE":"UNKNOWN";
}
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
    uint8_t mask = reg == CTRL1 ? 0x78u : 0x4bu; /* WD_RST self-clears */
    return (*actual & mask) == (wanted & mask) ? 0 : -EIO;
}
/* Called even while VBUS sampling is unsettled, so unplug cannot drop
 * the hold and switching out of Wireless promptly releases it. */
static void service_hold(bool path_ready)
{
    if(!hold_configured)return;
    bool want=wl_hold_wanted(hold_active,wireless_input_wireless_switch(),path_ready);
    if(want==hold_active)return;
    int rc=gpio_pin_set_dt(&hold,want?1:0);
    int readback=rc?rc:gpio_pin_get_raw(hold.port,hold.pin);
    if(!rc&&readback==(want?1:0))hold_active=want;
    else {
        /* Failed assertion must not leave an unverified high output. A
         * failed release is retried next main-loop pass. */
        if(want&&gpio_pin_set_dt(&hold,0)){
            /* If the rollback fails, disconnect the optional hold output. */
            (void)gpio_pin_configure_dt(&hold,GPIO_INPUT);
            hold_configured=false;
        }
        if(!rc)rc=-EIO;
    }
    printk("[POWER_HOLD] request=%u pin=%d rc=%d active=%u\n",
        (unsigned)want,readback,rc,(unsigned)hold_active);
}
void wireless_power_init(void)
{
    /* Active-low CE: inactive high with input buffer enabled for readback.
     * External pull-up keeps CE high during MCU reset. */
    int rc = gpio_is_ready_dt(&ce) ?
        gpio_pin_configure_dt(&ce, GPIO_OUTPUT_INACTIVE | GPIO_INPUT) : -ENODEV;
    ce_configured = rc == 0;
    printk("[WIRELESS_POWER] INIT CE_INHIBIT rc=%d readback=%u i2c_ready=%u QON=UNTOUCHED\n",
        rc, (unsigned)charge_disabled_pin(), (unsigned)device_is_ready(bus));
    rc=gpio_is_ready_dt(&hold)?
        gpio_pin_configure_dt(&hold,GPIO_OUTPUT_INACTIVE|GPIO_INPUT):-ENODEV;
    hold_configured=rc==0;
    printk("[POWER_HOLD] INIT rc=%d pin=%d (inactive)\n",rc,
        hold_configured?gpio_pin_get_raw(hold.port,hold.pin):-1);
}
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured)
{
    static const char *const names[] = {"UNKNOWN","USB","WIRELESS_USB","BATTERY_REQUEST","OFF_REQUEST"};
    service_hold(false);
    if(now>=next_alive){
        next_alive=now+1000;
        printk("[BATTERY_ALIVE] t=%ums mode=%s usb_cfg=%u hold=%u source=%s\n",
            (unsigned)now,names[mode],(unsigned)usb_configured,(unsigned)hold_active,
            mode!=last_mode?"UNKNOWN":source_name(last_source));
    }
    if (mode == WL_UNKNOWN || (now < next_poll && mode == last_mode)) return;
    bool mode_changed=mode!=last_mode;
    last_mode = mode;
    next_poll = now + 2000;
    last_source=WL_SOURCE_UNKNOWN;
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
    /* Prepare before USB enumeration; only validated external VBUS and
     * CE-high permit charger writes. Never request ship/reset/OTG. */
    if (!rc && wl_can_write(mode, charge_disabled_pin(), wireless_input_vbus_present())) {
        uint8_t wanted=wl_ctrl1_inhibit(ctrl1);
        bool kick=(ctrl1&3u)&&now>=next_watchdog;
        if(kick)wanted|=0x04u;
        rc=update_ctrl(CTRL1,ctrl1,wanted,&ctrl1,mode);
        if(!rc&&kick)next_watchdog=now+20000;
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
        int pg=wireless_input_pg_raw();
        last_source=wl_source_eval(mode,pg,st1,ctrl3,fault);
        /* Arm while USB still supplies SYS. Also permit a clean battery-only
         * cold boot; EN_CHG may be defaulted by watchdog without a cable,
         * but the physical CE inhibit remains mandatory. */
        bool ready=mode==WL_WIRELESS_USB ?
            (wl_path_normal(ctrl1,ctrl3,fault)&&pg==0&&wireless_input_vbus_present()) :
            (mode==WL_BATTERY_REQUEST&&last_source==WL_SOURCE_BATTERY_CANDIDATE&&!(ctrl1&0x58u));
        service_hold(ready);
        if(last_source!=WL_SOURCE_UNKNOWN&&last_source!=previous_source){
            printk("[POWER_PATH] transition=%s->%s t=%ums\n",source_name(previous_source),source_name(last_source),(unsigned)now);
            previous_source=last_source;
        }
        printk("[POWER_PATH] t=%ums mode=%s source=%s PG=%d VBUS_STAT=%u WD=%u armed=%u hold=%u\n",
            (unsigned)now,names[mode],source_name(last_source),
            pg,(unsigned)(st1&7u),(unsigned)(st0&1u),(unsigned)ready,(unsigned)hold_active);
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s U6 rc=0 id=0x%02x CE=H C1=0x%02x C3=0x%02x BATFET=%s STAT0=0x%02x STAT1=0x%02x FAULT=0x%02x",
            names[mode], (unsigned)id, (unsigned)ctrl1, (unsigned)ctrl3,
            normal ? "NORMAL" : "NOT_NORMAL", (unsigned)st0, (unsigned)st1, (unsigned)fault);
    }
    /* BQ27427 standard commands: read only. Use fresh coherent sets in
     * wireless position, keep the low-rate round-robin in USB keyboard mode.
     * Never enter CFGUPDATE or unseal the gauge. */
    static const uint8_t regs[] = {0x04, 0x06, 0x10, 0x1c};
    static const char *const labels[] = {"VOLT", "FLAGS", "AVG_CURRENT", "SOC"};
    static uint16_t values[4];
    static uint8_t index, valid;
    static int64_t next_gauge;
    if(mode_changed){index=0;valid=0;}
    if (now < next_gauge && !mode_changed) return;
    next_gauge = now + 2000;
    unsigned count=1;
    if(mode==WL_WIRELESS_USB||mode==WL_BATTERY_REQUEST){index=0;valid=0;count=4;}
    for(unsigned i=0;i<count;++i){
    int grc = gauge16(regs[index], &values[index]);
    if (grc) valid &= (uint8_t)~(1u << index);
    else valid |= (uint8_t)(1u << index);
    nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 addr=0x55 reg=0x%02x %s rc=%d raw=0x%04x valid=0x%02x",
        (unsigned)regs[index], labels[index], grc,
        grc ? 0u : (unsigned)values[index], (unsigned)valid);
    index = (uint8_t)((index + 1u) % 4u);
    }
    if (index == 0 && valid == 0x0f) {
        if(mode==WL_BATTERY_REQUEST)
            printk("[BATTERY] t=%ums mV=%u mA=%d SOC_RAW=%u FLAGS=0x%04x gauge_model=UNVERIFIED\n",
                (unsigned)now,(unsigned)values[0],(int)(int16_t)values[2],(unsigned)values[3],(unsigned)values[1]);
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 mV=%u mA=%d SOC_RAW=%u FLAGS=0x%04x gauge_model=UNVERIFIED",
            (unsigned)values[0], (int)(int16_t)values[2], (unsigned)values[3], (unsigned)values[1]);
    }
}

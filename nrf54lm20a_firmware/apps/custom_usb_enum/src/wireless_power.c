/* Signed JP_WIRELESS battery-path lab. TI SLUSEG2D / SLUUCD5B.
 * PWR_CTRL is asserted during early MCU initialization, independently of transport.
 * Charge writes require a reviewed pack profile; no NTC, QON, boost, LCD or radio writes. */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <errno.h>
#include "wireless_input.h"
#include "wireless_power.h"
#include "wireless_power_diag.h"
#include "wireless_u6_adc.h"
#include "wireless_u6_charge_diag.h"
#include "wireless_u6_pack_profile.h"
#include "wireless_battery_verify.h"
#include "debug_hid.h"
#define CHARGER 0x6b
#define GAUGE 0x55
#define CTRL1 0x16
#define CTRL3 0x18
static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(battery_bus));
static const struct gpio_dt_spec ce = GPIO_DT_SPEC_GET(DT_NODELABEL(wireless_bsp), chg_en_gpios);
static const struct gpio_dt_spec hold = GPIO_DT_SPEC_GET(DT_NODELABEL(wireless_bsp), pwr_ctrl_gpios);
static bool ce_configured, hold_configured, hold_active;
static int64_t next_alive,next_recorder;
static bool recorder_gauge_verified;
static struct power_telemetry_sample recorder_sample;
static int64_t recorder_stamp = -1;
static int battery_soc=-1;
static struct wl_hold_policy hold_policy;
static bool hold_safety_latched, u6_comm_ready, u6_path_ready;
static bool usb_path_prepared, gauge_prepared;
static struct u6_charge_control charge;
static const struct gpio_dt_spec sda = GPIO_DT_SPEC_GET(DT_NODELABEL(battery_bus), sda_gpios);
static const struct gpio_dt_spec scl = GPIO_DT_SPEC_GET(DT_NODELABEL(battery_bus), scl_gpios);
static enum wl_source last_source, previous_source;
static const char *source_name(enum wl_source source)
{
    return source==WL_SOURCE_USB?"USB":source==WL_SOURCE_BATTERY_CANDIDATE?"BATTERY_CANDIDATE":"UNKNOWN";
}
static int64_t next_poll;
static enum wl_supply_mode last_mode, service_mode;
static bool service_usb_configured, configured_source_seen;
static bool external_mode_live(enum wl_supply_mode mode)
{
    return u6_external_mode_ok(mode,wireless_input_vbus_present(),wireless_input_pg_raw()) &&
        ((mode==WL_USB && wireless_input_usb_mode()) ||
         (mode==WL_WIRELESS_USB && wireless_input_wireless_switch()));
}
static int rd8(uint8_t reg, uint8_t *v)
{
    return i2c_reg_read_byte(bus, CHARGER, reg, v);
}
static int gauge16(uint8_t reg, uint16_t *v)
{
    uint8_t data[2];
    /* SLUUCD5B section 3.3: at least 66 us between gauge transactions. */
    k_busy_wait(100);
    int rc = i2c_write_read(bus, GAUGE, &reg, 1, data, sizeof(data));
    k_busy_wait(100);
    if (!rc) *v = sys_get_le16(data);
    return rc;
}
static bool charge_disabled_pin(void)
{
    return ce_configured && gpio_pin_get_raw(ce.port, ce.pin) == 1;
}
/* Main-loop is the sole battery_bus owner; stock gpio-i2c is idle
 * during this bounded diagnostic. DTS open-drain flags are unchanged. */
static int64_t next_diag;
static bool diag_usb_seen;
static int diag_set(bool clock,int release)
{
    const struct gpio_dt_spec *p=clock?&scl:&sda;
    return gpio_pin_set_dt(p,release);
}
static int diag_get(bool clock)
{
    const struct gpio_dt_spec *p=clock?&scl:&sda;
    return gpio_pin_get_raw(p->port,p->pin);
}
static bool diag_allowed(void)
{
    return wireless_input_usb_mode() && charge_disabled_pin();
}
static void diag_delay(unsigned us){k_busy_wait(us);}
static void gauge_diagnostics(void)
{
    const struct wl_diag_bus b={diag_set,diag_get,diag_allowed,diag_delay};
    printk("[U8_GPOUT] level=%d drive=INPUT_ONLY wake=BLOCKED_ELECTRICAL_UNVERIFIED shutdown=NOT_SENT\n",
        wireless_input_alarm_raw());
    for(unsigned half=5;half<=10;half+=5){
        struct wl_diag_result r=wl_diag_probe(&b,half);
        printk("[U8_ACK] nominal_khz=%u addr=0x55 W_ACK=%d REG_ACK=%d R_ACK=%d rc=%d stop_rc=%d VOLT_RAW=0x%04x SDA=%d SCL=%d\n",
            500u/half,r.address_w,r.pointer,r.address_r,r.rc,r.stop_rc,
            (unsigned)r.voltage,diag_get(false),diag_get(true));
        if(!diag_allowed())break;
    }
}
static void reset_diagnostics(void)
{
    uint32_t cause=0,supported=0;
    int rc=hwinfo_get_reset_cause(&cause);
    int src=hwinfo_get_supported_reset_cause(&supported);
    printk("[MCU_RESET] rc=%d cause=0x%08x supported_rc=%d supported=0x%08x sticky=1\n",
        rc,(unsigned)cause,src,(unsigned)supported);
    if(!rc){
        printk("[MCU_RESET] PIN=%u SOFTWARE=%u BROWNOUT=%u POR=%u WATCHDOG=%u DEBUG=%u LOCKUP=%u LOW_POWER_WAKE=%u (unsupported bits not evidence)\n",
            !!(cause&RESET_PIN),!!(cause&RESET_SOFTWARE),!!(cause&RESET_BROWNOUT),
            !!(cause&RESET_POR),!!(cause&RESET_WATCHDOG),!!(cause&RESET_DEBUG),
            !!(cause&RESET_CPU_LOCKUP),!!(cause&RESET_LOW_POWER_WAKE));
    }
}
/* Only non-mutating Control queries, accessible even when sealed.
 * No battery-model, unseal, CFGUPDATE, reset or shutdown command. */
static int gauge_query(uint16_t command, uint16_t *value)
{
    if (!wl_gauge_query_allowed(command) || !wireless_input_usb_mode() ||
        !charge_disabled_pin()) return -EAGAIN;
    uint8_t msg[3] = {0, (uint8_t)command, (uint8_t)(command >> 8)};
    k_busy_wait(100);
    int rc = i2c_write(bus, msg, sizeof(msg), GAUGE);
    printk("[U8_INIT] CONTROL_WRITE cmd=0x%04x rc=%d\n", (unsigned)command, rc);
    if (rc) return rc;
    k_busy_wait(100);
    if (!wireless_input_usb_mode()) return -EAGAIN;
    rc = gauge16(0x00, value);
    printk("[U8_INIT] CONTROL_READBACK cmd=0x%04x rc=%d raw=0x%04x\n",
        (unsigned)command, rc, rc ? 0u : (unsigned)*value);
    return rc;
}
static int gauge_preinit(void)
{
    uint16_t id=0, status=0, fw=0, dm=0, chem=0;
    printk("[U8_INIT] START mode=USB addr=0x55 SDA=%d SCL=%d\n",
        gpio_pin_get_raw(sda.port,sda.pin),gpio_pin_get_raw(scl.port,scl.pin));
    int rc=gauge_query(0x0001,&id);
    if (!rc && id!=0x0427u) rc=-ENODEV;
    if (!rc) rc=gauge_query(0x0000,&status);
    if (!rc) rc=gauge_query(0x0002,&fw);
    if (!rc) rc=gauge_query(0x0004,&dm);
    if (!rc) rc=gauge_query(0x0008,&chem);
    printk("[U8_INIT] QUERY rc=%d device=0x%04x status=0x%04x fw=0x%04x dm=0x%04x chem=0x%04x MODEL_WRITE=BLOCKED_UNAPPROVED\n",
        rc,(unsigned)id,(unsigned)status,(unsigned)fw,(unsigned)dm,(unsigned)chem);
    return rc;
}
static int update_ctrl(uint8_t reg, uint8_t prev, uint8_t wanted, uint8_t *actual,
                       enum wl_supply_mode mode)
{
    if (prev == wanted) return 0;
    if (!charge_disabled_pin() || !external_mode_live(mode))
        return -EAGAIN;
    int rc = i2c_reg_write_byte(bus, CHARGER, reg, wanted);
    if (rc) return rc;
    rc = rd8(reg, actual);
    if (rc) return rc;
    uint8_t mask = reg == CTRL1 ? 0x7bu : 0x4bu; /* WD_RST self-clears */
    return (*actual & mask) == (wanted & mask) ? 0 : -EIO;
}
/* ADC diagnostics never change charge policy or depend on U8. */
static bool adc_ready, adc_pre_cached, adc_battery_reinit;
static int64_t adc_next, adc_warm_until, adc_post_due;
static atomic_t adc_usb_removed;
static atomic_val_t adc_removed_seen;
static bool unplug_observed;
static int64_t unplug_at;
struct adc_sample {
    int64_t t;
    int values[U6_ADC_COUNT];
    uint8_t read, valid;
    uint16_t raw[U6_ADC_COUNT];
};
static struct adc_sample adc_pre, adc_latest;
static atomic_val_t charge_removed_start, configured_edge;
bool wireless_power_transport_allowed(int64_t now)
{
    if(!wireless_input_wireless_switch()||!hold_active||!u6_path_ready||hold_safety_latched)
        return false;
    if(service_mode==WL_WIRELESS_USB)return external_mode_live(service_mode);
    if(service_mode==WL_BATTERY_REQUEST&&!wireless_input_vbus_absent())return false;
    const unsigned int mask=(1u<<U6_VBAT)|(1u<<U6_VSYS)|(1u<<U6_VBUS);
    bool valid=adc_ready&&now>=adc_latest.t&&now-adc_latest.t<=1500&&
               (adc_latest.valid&mask)==mask;
    return wl_battery_candidate(service_mode,wireless_input_vbus_present(),
       service_usb_configured,true,last_source,valid,adc_latest.values[U6_VBAT],
       adc_latest.values[U6_VSYS],adc_latest.values[U6_VBUS]);
}
static bool charge_active(void){return charge.state==U6_CHARGE_ACTIVE;}
void wireless_power_usb_removed_notify(void)
{
    atomic_inc(&adc_usb_removed);
}
static int adc_write(uint8_t reg, uint8_t value, enum wl_supply_mode mode)
{
    if (!u6_comm_ready || !u6_path_ready || hold_safety_latched ||
        !charge_disabled_pin() || !external_mode_live(mode)) return -EAGAIN;
    int rc=i2c_reg_write_byte(bus,CHARGER,reg,value);
    uint8_t actual=0;
    if (!rc) rc=rd8(reg,&actual);
    if (!rc && actual!=value) rc=-EIO;
    return rc;
}
/* Only for measurement bootstrap on battery. Keep the ordinary ADC/charger
 * writer restricted to external power. Recheck the actual pins and fresh
 * charger registers before every write, never use U6 ADC itself as a gate
 * to start the ADC. The live U8 voltage is a bounded diagnostic check only. */
static bool battery_adc_bootstrap_ok(enum wl_supply_mode mode)
{
    if(mode!=WL_BATTERY_REQUEST||!hold_active||hold_safety_latched||
       !u6_comm_ready||!u6_path_ready||charge_active()||!charge_disabled_pin()||
       !wireless_input_wireless_switch()||!wireless_input_vbus_absent()||
       service_usb_configured||wireless_input_pg_raw()!=1||!device_is_ready(bus))
        return false;
    uint8_t id=0,c1=0,c3=0,status1=0,fault=0;
    uint16_t gauge_mv=0;
    int rc=rd8(0x38,&id);
    if(!rc)rc=rd8(CTRL1,&c1);
    if(!rc)rc=rd8(CTRL3,&c3);
    if(!rc)rc=rd8(0x1e,&status1);
    if(!rc)rc=rd8(0x1f,&fault);
    if(!rc)rc=gauge16(0x04,&gauge_mv);
    return wl_battery_adc_bootstrap_ok(mode,wireless_input_wireless_switch(),
        wireless_input_vbus_absent(),service_usb_configured,
        hold_active&&!hold_safety_latched&&u6_comm_ready&&u6_path_ready,
        charge_disabled_pin(),charge_active(),device_is_ready(bus),!rc,
        id,c1,c3,status1,fault,wireless_input_pg_raw(),(int)gauge_mv);
}
static int adc_config_write(uint8_t reg,uint8_t value,enum wl_supply_mode mode)
{
    if(mode!=WL_BATTERY_REQUEST)return adc_write(reg,value,mode);
    if(!wl_battery_adc_write_ok(reg,value)||!battery_adc_bootstrap_ok(mode))
        return -EAGAIN;
    /* Never touch charger control, BATFET, QON, watchdog, gauge model or
     * charge limits from this battery-only path. */
    int rc=i2c_reg_write_byte(bus,CHARGER,reg,value);
    uint8_t actual=0;
    if(!rc)rc=rd8(reg,&actual);
    if(!rc&&actual!=value)rc=-EIO;
    return rc;
}
static void adc_configure(enum wl_supply_mode mode)
{
    if (adc_ready || !u6_comm_ready || !u6_path_ready || hold_safety_latched ||
        !charge_disabled_pin()) return;
    bool battery=mode==WL_BATTERY_REQUEST;
    if(battery){
        if(!battery_adc_bootstrap_ok(mode)){
            printk("[U6_ADC_BOOT] BATTERY BLOCKED; awaiting qualified path/gauge\n");
            return;
        }
        adc_latest.valid=0;
        printk("[U6_ADC_BOOT] BATTERY QUALIFIED; measurement registers only\n");
    }else if(!external_mode_live(mode))return;
    uint8_t ctrl=0, mask=0;
    int rc=rd8(U6_ADC_CTRL,&ctrl);
    if (!rc) rc=rd8(U6_ADC_MASK,&mask);
    if (!rc && ((battery&&adc_battery_reinit)||ctrl!=U6_ADC_CONFIG || mask!=U6_ADC_CHANNELS)) {
        if (ctrl & 0x80u) rc=adc_config_write(U6_ADC_CTRL,0,mode);
        if (!rc) rc=adc_config_write(U6_ADC_MASK,U6_ADC_CHANNELS,mode);
        if (!rc) rc=adc_config_write(U6_ADC_CTRL,U6_ADC_CONFIG,mode);
    }
    if (!rc) rc=rd8(U6_ADC_CTRL,&ctrl);
    if (!rc) rc=rd8(U6_ADC_MASK,&mask);
    if (!rc && (ctrl!=U6_ADC_CONFIG || mask!=U6_ADC_CHANNELS)) rc=-EIO;
    if(battery&&!rc&&!battery_adc_bootstrap_ok(mode))rc=-EAGAIN;
    adc_ready=rc==0;
    adc_warm_until=k_uptime_get()+U6_ADC_SETTLE_MS;
    if(battery&&adc_ready){adc_battery_reinit=false;adc_next=adc_warm_until;}
    printk("[U6_ADC_INIT] mode=%u rc=%d ready=%u CTRL=0x%02x MASK=0x%02x\n",(unsigned)mode,rc,(unsigned)adc_ready,(unsigned)ctrl,(unsigned)mask);
    nrf54lm20a_usb_debug_printf("[U6_ADC_INIT] rc=%d ready=%u CTRL=0x%02x MASK=0x%02x",
        rc,(unsigned)adc_ready,(unsigned)ctrl,(unsigned)mask);
}
static void adc_service(int64_t now, const char *mode)
{
    atomic_val_t removed=atomic_get(&adc_usb_removed);
    bool edge=removed!=adc_removed_seen;
    if (edge) {
        adc_removed_seen=removed;
        unplug_observed=true;
        unplug_at=now;
        printk("[BATTERY_UNPLUG] EDGE seq=%u t=%ums PRE_VALID=0x%02x VBAT=%d VSYS=%d VBUS=%d\n",
            (unsigned)removed,(unsigned)now,adc_pre_cached?(unsigned)adc_pre.valid:0u,
            adc_pre_cached?adc_pre.values[U6_VBAT]:0,adc_pre_cached?adc_pre.values[U6_VSYS]:0,
            adc_pre_cached?adc_pre.values[U6_VBUS]:0);
        adc_post_due=now+U6_ADC_SETTLE_MS;
        nrf54lm20a_usb_debug_printf("[U6_ADC_EDGE] VBUS_REMOVED seq=%u t=%ums",
            (unsigned)removed,(unsigned)now);
        if (adc_pre_cached) {
            nrf54lm20a_usb_debug_printf("[U6_ADC_EDGE] PRE_CACHED age=%ums VBAT=%d VSYS=%d VBUS=%d valid=0x%02x",
                (unsigned)(now-adc_pre.t),adc_pre.values[U6_VBAT],
                adc_pre.values[U6_VSYS],adc_pre.values[U6_VBUS],(unsigned)adc_pre.valid);
        } else {
            nrf54lm20a_usb_debug_printf("[U6_ADC_EDGE] PRE_CACHED unavailable");
        }
        adc_pre_cached=false;
    }
    bool post=adc_post_due && now>=adc_post_due;
    if (!edge && !post && now<adc_next) return;
    if (post) adc_post_due=0;
    if (now>=adc_next) adc_next=now+1000;
    const char *phase=edge?"EDGE":post?"POST_SETTLE":"PERIODIC";
    struct adc_sample sample={.t=now};
    uint8_t ctrl=0, mask=0, c1=0;
    int rc=-EAGAIN;
    bool ibat_inhibited=false;
    bool vbus_before=wireless_input_vbus_present();
    bool attempted=adc_ready&&now>=adc_warm_until&&!hold_safety_latched&&
        (charge_disabled_pin()||charge_active())&&device_is_ready(bus);
    if (adc_ready && now>=adc_warm_until && !hold_safety_latched &&
        (charge_disabled_pin() || charge_active()) && device_is_ready(bus)) {
        rc=rd8(U6_ADC_CTRL,&ctrl);
        if (!rc) rc=rd8(U6_ADC_MASK,&mask);
        if (!rc && (ctrl!=U6_ADC_CONFIG || mask!=U6_ADC_CHANNELS)) {
            adc_ready=false;
            rc=-EIO;
        }
        if (!rc) rc=rd8(CTRL1,&c1);
        if (!rc && (c1&0x10u)) rc=-EAGAIN; /* HIZ suspends the ADC. */
        if (!rc) {
            ibat_inhibited=!(c1&0x20u); /* EN_CHG=0 resets IBAT reading. */
            for (unsigned i=0;i<U6_ADC_COUNT;++i) {
                uint8_t data[2],reg=u6_adc_regs[i];
                int r=i2c_write_read(bus,CHARGER,&reg,1,data,sizeof(data));
                if (r) { if (!rc) rc=r; continue; }
                sample.read|=(uint8_t)(1u<<i);
                sample.raw[i]=sys_get_le16(data);
                if (u6_adc_decode((enum u6_adc_channel)i,sample.raw[i],&sample.values[i]) &&
                    !(i==U6_IBAT && ibat_inhibited)) sample.valid|=(uint8_t)(1u<<i);
            }
        }
    }
    nrf54lm20a_usb_debug_printf("[U6_ADC] t=%ums %s %s VBAT=%d VSYS=%d VBUS=%d mV valid=0x%02x",
        (unsigned)now,phase,mode,sample.values[U6_VBAT],sample.values[U6_VSYS],
        sample.values[U6_VBUS],(unsigned)sample.valid);
    nrf54lm20a_usb_debug_printf("[U6_ADC] t=%ums IBAT=%d IBUS=%d mA read=0x%02x rc=%d IBAT_INHIBITED=%u",
        (unsigned)now,sample.values[U6_IBAT],sample.values[U6_IBUS],
        (unsigned)sample.read,rc,(unsigned)ibat_inhibited);
    if(service_mode==WL_BATTERY_REQUEST&&attempted){
        const unsigned int required=(1u<<U6_VBAT)|(1u<<U6_VSYS)|(1u<<U6_VBUS);
        if(rc||(sample.valid&required)!=required){
            adc_ready=false;
            sample.valid=0;
            adc_battery_reinit=true; /* requalify on the normal 2-second path poll */
            printk("[U6_ADC_RECOVERY] BATTERY invalid critical sample rc=%d; requalify\n",rc);
        }
    }
    adc_latest=sample;
    printk("[BATTERY_ADC_RTT] t=%ums phase=%s mode=%s VBAT=%d VSYS=%d VBUS=%d valid=0x%02x rc=%d\n",
        (unsigned)now,phase,mode,sample.values[U6_VBAT],sample.values[U6_VSYS],
        sample.values[U6_VBUS],(unsigned)sample.valid,rc);
    printk("[BATTERY_CURRENT_RTT] IBAT=%d IBUS=%d IBAT_VALID=%u ACTIVE=%u ADC_FRESHNESS=UNPROVEN\n",
        sample.values[U6_IBAT],sample.values[U6_IBUS],!!(sample.valid&(1u<<U6_IBAT)),
        (unsigned)charge_active());
    nrf54lm20a_usb_debug_printf("[U6_IBAT] mA=%d valid=%u charging_enabled=%u freshness=UNPROVEN",
        sample.values[U6_IBAT],!!(sample.valid&(1u<<U6_IBAT)),(unsigned)charge_active());
    nrf54lm20a_usb_debug_printf("[U6_ADC_RAW] t=%ums VBAT30=%04x VSYS32=%04x VBUS2C=%04x PMID2E=%04x",
        (unsigned)now,(unsigned)sample.raw[U6_VBAT],(unsigned)sample.raw[U6_VSYS],
        (unsigned)sample.raw[U6_VBUS],(unsigned)sample.raw[U6_VPMID]);
    nrf54lm20a_usb_debug_printf("[U6_ADC_RAW] t=%ums IBAT2A=%04x IBUS28=%04x PMID=%d mV",
        (unsigned)now,(unsigned)sample.raw[U6_IBAT],(unsigned)sample.raw[U6_IBUS],
        sample.values[U6_VPMID]);
    if (sample.valid & (1u<<U6_VBAT)) {
        int mv=sample.values[U6_VBAT];
        nrf54lm20a_usb_debug_printf("[U6_BAT_CHECK] VBAT=%d mV state=%s FRESHNESS=UNPROVEN",
            mv,mv<U6_BAT_DIAG_LOW_MV?"BELOW_IC_START_RANGE":
            mv>U6_BAT_REPORTED_MAX_MV?"ABOVE_REPORTED_PACK_MAX":"WITHIN_DIAG_WINDOW");
    }
    /* Continuous mode has no ADC_DONE: valid means decoded, not proven fresh.
     * Cache only a sample bracketed by USB presence and no removal event. */
    if (vbus_before && wireless_input_vbus_present() &&
        removed==atomic_get(&adc_usb_removed) && sample.valid) {
        adc_pre=sample;
        adc_pre_cached=true;
    }
}
/* Safety teardown is independent of U8 and is the only reason to
 * clear EN_CHG outside the USB start window. CE inactive first. */
static bool charge_usb_ok(void)
{
    return external_mode_live(service_mode) && u6_charge_start_source_ok(service_mode,
        service_usb_configured,wireless_input_vbus_present(),wireless_input_pg_raw(),
        atomic_get(&adc_usb_removed)==charge_removed_start);
}
/* Start accepts either stable connected mode; active hold also tolerates
 * brief selector debounce with the same verified physical USB session. */
static bool charge_hold_usb_ok(enum wl_supply_mode mode,bool usb_configured)
{
    return u6_charge_hold_source_ok(mode,usb_configured,
        wireless_input_vbus_present(),wireless_input_pg_raw(),
        atomic_get(&adc_usb_removed)==charge_removed_start);
}
/* USB-only fresh VBAT + TS conversion. Never change charge protection.
 * Start qualification also needs a recent matching continuous sample. */
static int64_t next_ts_probe;
static struct {
    bool valid;
    int mv;
    unsigned ratio_ppm;
    int64_t t;
    atomic_val_t edge;
} fresh_probe;
static bool ts_usb_guard(enum wl_supply_mode mode, atomic_val_t edge)
{
    return service_usb_configured && external_mode_live(mode) &&
        charge_disabled_pin() && !charge_active() &&
        atomic_get(&adc_usb_removed)==edge && u6_comm_ready && u6_path_ready &&
        !hold_safety_latched;
}
static void ts_probe(int64_t now, enum wl_supply_mode mode)
{
    atomic_val_t edge=atomic_get(&adc_usb_removed);
    if (now<next_ts_probe || !adc_ready || now<adc_warm_until ||
        !ts_usb_guard(mode,edge)) return;
    next_ts_probe=now+10000;
    fresh_probe.valid=false;
    fresh_probe.edge=edge;
    uint8_t status=0,ctrl=0,c1=0,reg=0x34,data[2]={0},vdata[2]={0};
    unsigned ratio=0;
    int mv=0;
    bool periodic_valid=(adc_latest.valid&(1u<<U6_VBAT)) &&
        now>=adc_latest.t && now-adc_latest.t<=1500;
    int previous=adc_latest.values[U6_VBAT];
    int rc=rd8(CTRL1,&c1);
    if (!rc && (c1&0x30u)) rc=-EAGAIN; /* No HIZ or EN_CHG. */
    if (!rc) rc=rd8(0x1d,&status);
    if (!rc && (status&0x40u)) rc=-EIO;
    if (rc) {
        printk("[U6_VBAT_FRESH] rc=%d valid=0 reason=PRECONDITION\n",rc);
        return;
    }
    adc_ready=false;
    rc=adc_write(U6_ADC_CTRL,0,mode);
    if (!rc && !ts_usb_guard(mode,edge)) rc=-EAGAIN;
    if (!rc) rc=adc_write(U6_ADC_MASK,0xebu,mode); /* VBAT + TS only */
    if (!rc && !ts_usb_guard(mode,edge)) rc=-EAGAIN;
    if (!rc) rc=i2c_reg_write_byte(bus,CHARGER,U6_ADC_CTRL,0xc0);
    bool done=false;
    for (unsigned i=0;!rc && i<40;++i) {
        if (!ts_usb_guard(mode,edge)) {rc=-EAGAIN;break;}
        k_msleep(5);
        if (!ts_usb_guard(mode,edge)) {rc=-EAGAIN;break;}
        rc=rd8(0x1d,&status);
        if (!rc) rc=rd8(U6_ADC_CTRL,&ctrl);
        if (!rc && (status&0x40u) && ctrl==0x40u) {done=true;break;}
    }
    if (!rc && !done) rc=-ETIMEDOUT;
    if (!rc && !ts_usb_guard(mode,edge)) rc=-EAGAIN;
    uint8_t vreg=0x30;
    int vrc=rc?rc:i2c_write_read(bus,CHARGER,&vreg,1,vdata,sizeof(vdata));
    if (!rc && !ts_usb_guard(mode,edge)) rc=-EAGAIN;
    int trc=rc?rc:i2c_write_read(bus,CHARGER,&reg,1,data,sizeof(data));
    if (!ts_usb_guard(mode,edge)) {vrc=-EAGAIN;trc=-EAGAIN;}
    uint16_t vraw=sys_get_le16(vdata),raw=sys_get_le16(data);
    bool vvalid=!vrc && u6_adc_decode(U6_VBAT,vraw,&mv);
    bool valid=!trc && u6_pack_ts_ratio(raw,&ratio);
    if (!vrc && !vvalid) vrc=-ERANGE;
    if (!trc && !valid) trc=-ERANGE;
    int restore=-EAGAIN;
    if (ts_usb_guard(mode,edge)) {
        restore=adc_write(U6_ADC_CTRL,0,mode);
        if (!restore && ts_usb_guard(mode,edge))
            restore=adc_write(U6_ADC_MASK,U6_ADC_CHANNELS,mode);
        else if (!restore) restore=-EAGAIN;
        if (!restore && ts_usb_guard(mode,edge))
            restore=adc_write(U6_ADC_CTRL,U6_ADC_CONFIG,mode);
        else if (!restore) restore=-EAGAIN;
        if (!restore && !ts_usb_guard(mode,edge)) restore=-EAGAIN;
        adc_ready=restore==0;
        adc_warm_until=k_uptime_get()+U6_ADC_SETTLE_MS;
    }
    bool matches=u6_pack_adc_matches(vvalid,mv,periodic_valid,previous);
    bool agree=u6_pack_fresh_agrees(vvalid,mv,periodic_valid,previous);
    fresh_probe.valid=agree && valid && !restore;
    fresh_probe.ratio_ppm=ratio;
    fresh_probe.mv=mv;
    fresh_probe.t=k_uptime_get();
    fresh_probe.edge=edge;
    printk("[U6_VBAT_FRESH] raw=0x%04x mV=%d valid=%u previous=%d agree=%u rc=%d restore=%d\n",
        (unsigned)vraw,mv,(unsigned)vvalid,previous,(unsigned)agree,vrc,restore);
    nrf54lm20a_usb_debug_printf("[U6_VBAT_FRESH] raw=0x%04x mV=%d valid=%u previous=%d agree=%u rc=%d restore=%d",
        (unsigned)vraw,mv,(unsigned)vvalid,previous,(unsigned)agree,vrc,restore);
    printk("[U6_VBAT_COMPARE] MATCH=%u NORMAL_VOLTAGE=%u QUALIFIED=%u\n",
        (unsigned)matches,(unsigned)(vvalid && u6_pack_voltage_diagnostic_ok(mv)),(unsigned)fresh_probe.valid);
    printk("[U6_TS_ADC] raw=0x%04x ratio_ppm=%u valid=%u rc=%d restore=%d\n",
        (unsigned)raw,ratio,(unsigned)valid,trc,restore);
    nrf54lm20a_usb_debug_printf("[U6_TS_ADC] raw=0x%04x ratio_ppm=%u valid=%u rc=%d restore=%d",
        (unsigned)raw,ratio,(unsigned)valid,trc,restore);
}
static void charge_stop_impl(bool clean_removal)
{
    charge.state=U6_CHARGE_LATCHED;
    int rc=ce_configured?gpio_pin_set_dt(&ce,0):-ENODEV;
    if (!rc && !charge_disabled_pin()) rc=-EIO;
    uint8_t c1=0,id=0;
    int irc=device_is_ready(bus)?rd8(0x38,&id):-ENODEV;
    if(!irc && !wl_id_ok(id))irc=-ENODEV;
    if(!irc)irc=rd8(CTRL1,&c1);
    if(!irc && (c1&0x20u)){
        irc=i2c_reg_write_byte(bus,CHARGER,CTRL1,(uint8_t)(c1&~0x24u));
        if(!irc)irc=rd8(CTRL1,&c1);
        if(!irc && (c1&0x20u))irc=-EIO;
    }
    uint8_t fault=0xff,st0=0xff;
    int frc=irc?irc:rd8(0x1f,&fault);
    if(!frc)frc=rd8(0x1d,&st0);
    bool rearm=u6_clean_remove_ok(clean_removal,!rc,!irc,
        !frc && !fault && !(st0&3u) && !hold_safety_latched);
    if(rearm){charge.state=U6_CHARGE_BLOCKED;charge.good_count=0;}
    if(rc)hold_safety_latched=true;
    printk("[U6_CHARGE_STOP] CE_RC=%d EN_CHG_RC=%d FAULT=%02x REARM=%u LATCHED=%u\n",
        rc,irc,(unsigned)fault,(unsigned)rearm,(unsigned)(charge.state==U6_CHARGE_LATCHED));
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_STOP] CE_RC=%d EN_CHG_RC=%d REARM=%u LATCHED=%u",
        rc,irc,(unsigned)rearm,(unsigned)(charge.state==U6_CHARGE_LATCHED));
}
static void charge_stop(void){charge_stop_impl(false);}
/* One bounded register test per stable external-USB mode/session.
 * CE remains HIGH. Actual charge authorization and fault latch unchanged. */
static struct u6_probe_session enchg_session;
static int64_t enchg_next_attempt;
static struct {
    bool valid, readback_ok, iv, vv, unexpected;
    uint32_t seq;
    int rc,cleanup,restore,ma,mv;
    uint8_t before, after;
    uint16_t iraw,vraw;
} enchg_result;
static bool enchg_probe_live(enum wl_supply_mode mode,atomic_val_t edge)
{
    bool stable=(mode==WL_USB && wireless_input_usb_mode()) ||
        (mode==WL_WIRELESS_USB && wireless_input_wireless_switch());
    return stable && wireless_input_vbus_present() &&
        wireless_input_pg_raw()==0 && charge_disabled_pin() &&
        wireless_input_chg_sense_raw()==1 && !charge_active() &&
        atomic_get(&adc_usb_removed)==edge && u6_comm_ready && u6_path_ready &&
        !hold_safety_latched && charge.state!=U6_CHARGE_LATCHED;
}
/* Narrow diagnostic ADC writes; CE high and verified external supply. */
static int enchg_adc_write(uint8_t reg,uint8_t value,enum wl_supply_mode mode,atomic_val_t edge)
{
    if((reg!=U6_ADC_CTRL && reg!=U6_ADC_MASK) || !enchg_probe_live(mode,edge))return -EAGAIN;
    int rc=i2c_reg_write_byte(bus,CHARGER,reg,value);
    uint8_t actual=0;
    if(!rc)rc=rd8(reg,&actual);
    if(!rc && actual!=value)rc=-EIO;
    return rc;
}
static void enchg_probe_report(int64_t now,enum wl_supply_mode mode,bool usb_configured)
{
    const char *state=charge.state==U6_CHARGE_LATCHED || hold_safety_latched?"LATCHED":
        !enchg_session.external || !usb_configured?"WAIT_USB":
        enchg_session.attempted?"DONE":
        !adc_ready || now<adc_warm_until?"WAIT_ADC":
        !enchg_probe_live(mode,atomic_get(&adc_usb_removed))?"WAIT_PHYSICAL":
        now<enchg_next_attempt?"RATE_LIMIT":"READY";
    printk("[U6_CHARGE_RECHECK] SEQ=%u MODE=%u STATE=%s REAL_CHARGE=%u\n",
        (unsigned)enchg_session.seq,(unsigned)mode,state,(unsigned)charge_active());
    if(enchg_result.valid){
        printk("[U6_EN_CHG_CACHED] SEQ=%u CURRENT=%u SET=%u BEFORE=%02x AFTER=%02x RC=%d CLEAR_RC=%d RESTORE=%d\n",
            (unsigned)enchg_result.seq,(unsigned)(enchg_result.seq==enchg_session.seq),
            (unsigned)enchg_result.readback_ok,(unsigned)enchg_result.before,(unsigned)enchg_result.after,
            enchg_result.rc,enchg_result.cleanup,enchg_result.restore);
        printk("[U6_EN_CHG_CACHED_ADC] IBAT=%d raw=%04x valid=%u VBAT=%d raw=%04x valid=%u UNEXPECTED=%u\n",
            enchg_result.ma,(unsigned)enchg_result.iraw,(unsigned)enchg_result.iv,
            enchg_result.mv,(unsigned)enchg_result.vraw,(unsigned)enchg_result.vv,(unsigned)enchg_result.unexpected);
    }
}
static void enchg_probe(int64_t now,enum wl_supply_mode mode)
{
    atomic_val_t edge=atomic_get(&adc_usb_removed);
    if(enchg_session.attempted || !enchg_session.external ||
        enchg_session.mode!=mode || now<enchg_next_attempt ||
        charge.state==U6_CHARGE_LATCHED || !adc_ready || now<adc_warm_until ||
        !enchg_probe_live(mode,edge))return;
    uint8_t original=0,st1=0,fault=0,status=0,actual=0,ctrl=0;
    int rc=rd8(CTRL1,&original);
    if(!rc)rc=rd8(0x1e,&st1);
    if(!rc)rc=rd8(0x1f,&fault);
    if(!rc)rc=rd8(0x1d,&status);
    if(rc || (status&0x40u) ||
        !u6_enchg_probe_ok(enchg_probe_live(mode,edge),
            gpio_pin_get_raw(ce.port,ce.pin),wireless_input_chg_sense_raw(),
            original,st1,fault)){
        printk("[U6_EN_CHG_TEST] SKIP rc=%d C1=%02x ST1=%02x FAULT=%02x\n",
            rc,(unsigned)original,(unsigned)st1,(unsigned)fault);
        return;
    }
    enchg_session.attempted=true;
    enchg_next_attempt=now+3000;
    adc_ready=false;
    fresh_probe.valid=false;
    rc=enchg_adc_write(U6_ADC_CTRL,0,mode,edge);
    if(!rc && !enchg_probe_live(mode,edge))rc=-EAGAIN;
    if(!rc)rc=enchg_adc_write(U6_ADC_MASK,0xafu,mode,edge); /* IBAT + VBAT */
    if(!rc && !enchg_probe_live(mode,edge))rc=-EAGAIN;
    bool attempted=false,readback_ok=false,done=false,unexpected=false;
    if(!rc){
        attempted=true;
        rc=i2c_reg_write_byte(bus,CHARGER,CTRL1,(uint8_t)(original|0x20u));
        if(!rc)rc=rd8(CTRL1,&actual);
        readback_ok=!rc && actual==(uint8_t)(original|0x20u);
        if(!rc && !readback_ok)rc=-EIO;
    }
    if(!rc && !enchg_probe_live(mode,edge))rc=-EAGAIN;
    if(!rc)rc=i2c_reg_write_byte(bus,CHARGER,U6_ADC_CTRL,0xc0u);
    for(unsigned i=0;!rc && i<40;++i){
        if(!enchg_probe_live(mode,edge)){rc=-EAGAIN;break;}
        k_msleep(5);
        if(!enchg_probe_live(mode,edge)){rc=-EAGAIN;break;}
        rc=rd8(0x1e,&st1);
        if(!rc && (st1&0x18u)){unexpected=true;rc=-EIO;}
        if(!rc)rc=rd8(0x1f,&fault);
        if(!rc && (fault&0xf8u))rc=-EIO;
        if(!rc)rc=rd8(0x1d,&status);
        if(!rc)rc=rd8(U6_ADC_CTRL,&ctrl);
        if(!rc && (status&0x40u) && ctrl==0x40u){done=true;break;}
    }
    if(!rc && !done)rc=-ETIMEDOUT;
    if(!rc && !enchg_probe_live(mode,edge))rc=-EAGAIN;
    uint8_t ir=0x2a,vr=0x30,idata[2]={0},vdata[2]={0};
    if(!rc)rc=i2c_write_read(bus,CHARGER,&ir,1,idata,sizeof(idata));
    if(!rc && !enchg_probe_live(mode,edge))rc=-EAGAIN;
    if(!rc)rc=i2c_write_read(bus,CHARGER,&vr,1,vdata,sizeof(vdata));
    if(!rc)rc=rd8(CTRL1,&actual);
    if(!rc && (actual!=(uint8_t)(original|0x20u) || !enchg_probe_live(mode,edge)))rc=-EIO;
    int ma=0,mv=0;
    uint16_t iraw=sys_get_le16(idata),vraw=sys_get_le16(vdata);
    bool iv=!rc && u6_adc_decode(U6_IBAT,iraw,&ma);
    bool vv=!rc && u6_adc_decode(U6_VBAT,vraw,&mv);
    if(!rc && (!iv||!vv))rc=-ERANGE;
    /* If STAT/CE ever stops qualifying, treat it as an aborted test. */
    if(!charge_disabled_pin() || wireless_input_chg_sense_raw()!=1 || (iv && ma>0))unexpected=true;
    int cleanup=0; uint8_t off=original;
    if(attempted){
        /* Safety teardown may write EN_CHG=0 after a USB removal.
         * No other register write is authorized after disconnect. */
        int ce_rc=gpio_pin_set_dt(&ce,0);
        if(ce_rc || !charge_disabled_pin())unexpected=true;
        uint8_t id=0;
        cleanup=rd8(0x38,&id);
        if(!cleanup && !wl_id_ok(id))cleanup=-ENODEV;
        if(!cleanup)cleanup=rd8(CTRL1,&off);
        if(!cleanup && (off&0x20u))
            cleanup=i2c_reg_write_byte(bus,CHARGER,CTRL1,(uint8_t)(off&~0x24u));
        if(!cleanup)cleanup=rd8(CTRL1,&off);
        if(!cleanup && off!=original)cleanup=-EIO;
        if(cleanup || unexpected)charge_stop();
    }
    int restore=-EAGAIN;
    if(!cleanup && !unexpected && enchg_probe_live(mode,edge)){
        restore=enchg_adc_write(U6_ADC_CTRL,0,mode,edge);
        if(!restore && enchg_probe_live(mode,edge))
            restore=enchg_adc_write(U6_ADC_MASK,U6_ADC_CHANNELS,mode,edge);
        else if(!restore)restore=-EAGAIN;
        if(!restore && enchg_probe_live(mode,edge))
            restore=enchg_adc_write(U6_ADC_CTRL,U6_ADC_CONFIG,mode,edge);
        else if(!restore)restore=-EAGAIN;
        if(!restore && !enchg_probe_live(mode,edge))restore=-EAGAIN;
        adc_ready=restore==0;
        adc_warm_until=k_uptime_get()+U6_ADC_SETTLE_MS;
    }
    enchg_result.valid=true;
    enchg_result.seq=enchg_session.seq;
    enchg_result.readback_ok=readback_ok;
    enchg_result.iv=iv; enchg_result.vv=vv; enchg_result.unexpected=unexpected;
    enchg_result.rc=rc; enchg_result.cleanup=cleanup; enchg_result.restore=restore;
    enchg_result.ma=ma; enchg_result.mv=mv;
    enchg_result.before=original; enchg_result.after=off;
    enchg_result.iraw=iraw; enchg_result.vraw=vraw;
    printk("[U6_EN_CHG_TEST] SET_READBACK=%u CE_HIGH=%u BEFORE=%02x AFTER=%02x RC=%d CLEAR_RC=%d ADC_RESTORE=%d\n",
        (unsigned)readback_ok,(unsigned)charge_disabled_pin(),(unsigned)original,(unsigned)off,rc,cleanup,restore);
    nrf54lm20a_usb_debug_printf("[U6_EN_CHG_TEST] SET_READBACK=%u CE_HIGH=%u BEFORE=%02x AFTER=%02x RC=%d CLEAR_RC=%d ADC_RESTORE=%d",
        (unsigned)readback_ok,(unsigned)charge_disabled_pin(),(unsigned)original,(unsigned)off,rc,cleanup,restore);
    printk("[U6_EN_CHG_ADC] IBAT=%d raw=%04x valid=%u VBAT=%d raw=%04x valid=%u UNEXPECTED=%u DIAGNOSTIC_ONLY=1\n",
        ma,(unsigned)iraw,(unsigned)iv,mv,(unsigned)vraw,(unsigned)vv,(unsigned)unexpected);
    nrf54lm20a_usb_debug_printf("[U6_EN_CHG_ADC] IBAT=%d raw=%04x valid=%u VBAT=%d raw=%04x valid=%u DIAG=1",
        ma,(unsigned)iraw,(unsigned)iv,mv,(unsigned)vraw,(unsigned)vv);
}
static int charge_write16(uint8_t reg,uint16_t wanted)
{
    if(!charge_usb_ok() || !charge_disabled_pin())return -EAGAIN;
    uint8_t msg[3]={reg,(uint8_t)wanted,(uint8_t)(wanted>>8)},data[2];
    int rc=i2c_write(bus,msg,sizeof(msg),CHARGER);
    if(!rc)rc=i2c_write_read(bus,CHARGER,&reg,1,data,sizeof(data));
    if(!rc && sys_get_le16(data)!=wanted)rc=-EIO;
    return rc;
}
/* CE high during one-shot. First clear DONE via continuous configuration;
 * completed conversion and ADC_EN self-clear are both required. The
 * short wait runs only with a reviewed profile and USB still present. */
static int charge_fresh_vbat(int *mv)
{
    uint8_t status=0, ctrl=0, reg=0x30,data[2];
    if(!charge_usb_ok() || !charge_disabled_pin())return -EAGAIN;
    int rc=rd8(0x1d,&status);
    if(!rc && (status&0x40u))rc=-EIO;
    if(!rc)rc=i2c_reg_write_byte(bus,CHARGER,U6_ADC_CTRL,0);
    if(!rc)rc=rd8(U6_ADC_CTRL,&ctrl);
    if(!rc && ctrl!=0)rc=-EIO;
    if(!rc && !charge_usb_ok())rc=-EAGAIN;
    if(!rc)rc=i2c_reg_write_byte(bus,CHARGER,U6_ADC_CTRL,0xc0);
    if(!rc)rc=rd8(U6_ADC_CTRL,&ctrl);
    if(!rc && ctrl!=0xc0u)rc=-EIO;
    bool done=false;
    for(unsigned i=0;!rc && i<40;++i){
        if(!charge_usb_ok() || !charge_disabled_pin()){rc=-EAGAIN;break;}
        k_msleep(10);
        rc=rd8(0x1d,&status);
        if(!rc)rc=rd8(U6_ADC_CTRL,&ctrl);
        if(!rc && (status&0x40u) && ctrl==0x40u){done=true;break;}
    }
    if(!rc && !done)rc=-ETIMEDOUT;
    if(!rc && !charge_usb_ok())rc=-EAGAIN;
    if(!rc)rc=i2c_write_read(bus,CHARGER,&reg,1,data,sizeof(data));
    if(!rc && !u6_adc_decode(U6_VBAT,sys_get_le16(data),mv))rc=-EIO;
    adc_ready=false;
    if(charge_usb_ok() && charge_disabled_pin()){
        int rr=i2c_reg_write_byte(bus,CHARGER,U6_ADC_CTRL,U6_ADC_CONFIG);
        if(!rr)rr=rd8(U6_ADC_CTRL,&ctrl);
        if(!rr && ctrl!=U6_ADC_CONFIG)rr=-EIO;
        if(!rr){adc_ready=true;adc_warm_until=k_uptime_get()+U6_ADC_SETTLE_MS;adc_next=adc_warm_until;}
        if(!rc)rc=rr;
    }else if(!rc)rc=-EAGAIN;
    return rc;
}
static void charge_start(uint8_t c1)
{
    const struct u6_charge_profile *p=&u6_pack_profile;
    int mv=0,rc=-EAGAIN;
    uint8_t actual=0,st0=0,fault=0,st1=0;
    charge_removed_start=atomic_get(&adc_usb_removed);
    if(u6_charge_profile_valid(p) && charge_usb_ok() && charge_disabled_pin()){
        rc=charge_fresh_vbat(&mv);
        if(!rc && (!u6_charge_voltage_ok(p,mv) ||
            !u6_pack_fresh_agrees(true,mv,fresh_probe.valid,fresh_probe.mv) ||
            !u6_pack_ts_charge_window(fresh_probe.ratio_ppm)))rc=-ERANGE;
        if(!rc)rc=charge_write16(0x02,(uint16_t)((p->ichg_ma/80u)<<6));
        if(!rc)rc=charge_write16(0x04,(uint16_t)((p->vreg_mv/10u)<<3));
        if(!rc)rc=charge_write16(0x10,(uint16_t)((p->ipre_ma/20u)<<4));
        if(!rc)rc=charge_write16(0x12,(uint16_t)((p->iterm_ma/10u)<<3));
        /* Recheck input limit, protections, port and charge control just before CE. */
        uint8_t ntc[3]={0},chg0=0,timer=0,inreg=0x06,indata[2];
        for(unsigned i=0;!rc&&i<3;++i)rc=rd8((uint8_t)(0x1a+i),&ntc[i]);
        if(!rc)rc=rd8(0x14,&chg0);
        if(!rc)rc=rd8(0x15,&timer);
        if(!rc && !u6_charge_profile_protection(p,ntc,chg0,timer))rc=-EIO;
        if(!rc)rc=i2c_write_read(bus,CHARGER,&inreg,1,indata,sizeof(indata));
        if(!rc){
            uint16_t input=sys_get_le16(indata);
            unsigned ma=((input>>4)&255u)*20u;
            if((input&0xf00fu)||ma<100||ma>p->input_limit_ma)rc=-EIO;
        }
        if(!rc)rc=rd8(0x1d,&st0);
        if(!rc)rc=rd8(0x1e,&st1);
        if(!rc)rc=rd8(0x1f,&fault);
        if(!rc && ((st0&3u)||fault||(st1&7u)!=1u||
            !charge_usb_ok()||!charge_disabled_pin()))rc=-EAGAIN;
        if(!rc)rc=rd8(CTRL1,&actual);
        if(!rc && (actual!=c1 || (actual&0x7fu)))rc=-EIO;
        if(!rc && (!charge_usb_ok() || !charge_disabled_pin()))rc=-EAGAIN;
        if(!rc)rc=i2c_reg_write_byte(bus,CHARGER,CTRL1,(uint8_t)(actual|0x20u));
        if(!rc)rc=rd8(CTRL1,&actual);
        if(!rc && actual!=(uint8_t)(c1|0x20u))rc=-EIO;
        if(!rc && charge_usb_ok() && charge_disabled_pin()){
            rc=gpio_pin_set_dt(&ce,1); /* Active-low CE */
            if(!rc && gpio_pin_get_raw(ce.port,ce.pin)!=0)rc=-EIO;
            if(!rc && !charge_usb_ok())rc=-EAGAIN;
        }else if(!rc)rc=-EAGAIN;
    }
    if(rc)charge_stop();else charge.state=U6_CHARGE_ACTIVE;
    printk("[U6_CHARGE_START] rc=%d fresh_vbat=%d enabled=%u\n",rc,mv,(unsigned)charge_active());
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_START] rc=%d fresh_vbat=%d enabled=%u",
        rc,mv,(unsigned)charge_active());
}
/* U8 ACK failure cannot block charge-condition diagnostics. */
static void charge_diagnostics(int64_t now,enum wl_supply_mode mode,
    uint8_t c1,uint8_t st0,uint8_t st1,uint8_t fault,bool path_ok,bool usb_configured)
{
    static const uint8_t regs[]={0x02,0x04,0x06,0x10,0x12};
    uint16_t raw[5]={0};
    uint8_t ntc[3]={0}, chg0=0, timer=0;
    int rc=path_ok?0:-EIO;
    if (!rc) {
        for (unsigned i=0;i<5;++i) {
            uint8_t data[2];
            int r=i2c_write_read(bus,CHARGER,&regs[i],1,data,sizeof(data));
            if (r) { rc=r; break; }
            raw[i]=sys_get_le16(data);
        }
        for(unsigned i=0;!rc&&i<3;++i) rc=rd8((uint8_t)(0x1a+i),&ntc[i]);
        if (!rc) rc=rd8(0x14,&chg0);
        if (!rc) rc=rd8(0x15,&timer);
    }
    struct u6_charge_limits limits={0};
    bool limits_ok=!rc && u6_charge_decode(raw,&limits);
    int ce_raw=ce_configured?gpio_pin_get_raw(ce.port,ce.pin):-ENODEV;
    bool vbat_ok=adc_ready && (adc_latest.valid&(1u<<U6_VBAT)) &&
        now>=adc_latest.t && now-adc_latest.t<=1500;
    bool start_usb=external_mode_live(mode) && u6_charge_start_source_ok(mode,
        usb_configured,wireless_input_vbus_present(),wireless_input_pg_raw(),true);
    bool hold_usb=charge_active() && charge_hold_usb_ok(mode,usb_configured);
    bool usb=charge_active()?hold_usb:start_usb;
    unsigned block=u6_charge_blockers(usb,vbat_ok,adc_latest.values[U6_VBAT],
        !rc,limits_ok,limits.vreg_mv,ce_raw,c1,ntc[0],st0,fault);
    nrf54lm20a_usb_debug_printf("[U6_CHARGE] CE_RAW=%d EN_CHG=%u CHG_STAT=%u %s rc=%d",
        ce_raw,!!(c1&0x20u),(unsigned)((st1>>3)&3u),u6_charge_state(st1),rc);
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_LIMIT] ICHG=%u VREG=%u IINDPM=%u IPRE=%u ITERM=%u valid=%u",
        limits.ichg_ma,limits.vreg_mv,limits.iindpm_ma,limits.iprechg_ma,limits.iterm_ma,(unsigned)limits_ok);
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_RAW] 02=%04x 04=%04x 06=%04x 10=%04x 12=%04x 14=%02x 15=%02x",
        (unsigned)raw[0],(unsigned)raw[1],(unsigned)raw[2],(unsigned)raw[3],(unsigned)raw[4],
        (unsigned)chg0,(unsigned)timer);
    nrf54lm20a_usb_debug_printf("[U6_NTC] 1A=%02x 1B=%02x 1C=%02x TS_IGNORE=%u TS=%s rc=%d",
        (unsigned)ntc[0],(unsigned)ntc[1],(unsigned)ntc[2],!!(ntc[0]&0x80u),wl_ts_name(fault),rc);
    const struct u6_charge_profile *p=&u6_pack_profile;
    bool spec_voltage=vbat_ok && u6_pack_voltage_diagnostic_ok(adc_latest.values[U6_VBAT]);
    nrf54lm20a_usb_debug_printf("[U6_PACK] FT5936E2P SPEC=1 CAP=%u STANDARD=%u/%u TERM=%u",
        U6_PACK_CAPACITY_MAH,U6_PACK_STANDARD_MV,U6_PACK_STANDARD_MA,U6_PACK_TERMINATION_MA);
    printk("[U6_PACK] VBAT=%d valid=%u NORMAL_VOLTAGE=%u BOARD_APPROVED=%u NTC=%s\n",
        adc_latest.values[U6_VBAT],(unsigned)vbat_ok,(unsigned)spec_voltage,
        (unsigned)p->approved,wl_ts_name(fault));
    nrf54lm20a_usb_debug_printf("[U6_PACK_GATE] NORMAL_VOLTAGE=%u BOARD_APPROVED=%u",
        (unsigned)spec_voltage,(unsigned)p->approved);
    bool approved=u6_charge_profile_valid(p);
    printk("[U6_CHARGE_TARGET] ICHG=%u VREG=%u IPRE=%u ITERM=%u INPUT_MAX=%u MIN_MV=%u MAX_MV=%u\n",
        p->ichg_ma,p->vreg_mv,p->ipre_ma,p->iterm_ma,p->input_limit_ma,p->min_mv,p->max_mv);
    /* Readback audit only. 840 mA is the standard room-temperature
     * reference, not the maximum at every temperature. */
    printk("[U6_PROFILE_AUDIT] REG_VALID=%u ICHG=%u STD_MA=%u ABOVE_STD=%u VREG=%u STD_MV=%u ITERM=%u STD_TERM=%u\n",
        (unsigned)limits_ok,limits.ichg_ma,U6_PACK_STANDARD_MA,
        (unsigned)(limits_ok && limits.ichg_ma>U6_PACK_STANDARD_MA),
        limits.vreg_mv,U6_PACK_STANDARD_MV,limits.iterm_ma,U6_PACK_TERMINATION_MA);
    printk("[U6_PROTECTION_AUDIT] READ_OK=%u TS_IGNORE=%u TS_NORMAL=%u TERM_EN=%u TIMER_EN=%u BOARD_APPROVED=%u\n",
        (unsigned)!rc,!!(ntc[0]&0x80u),(unsigned)(!rc && !(fault&7u)),
        !!(chg0&4u),!!(timer&4u),(unsigned)approved);
    nrf54lm20a_usb_debug_printf("[U6_PROFILE_AUDIT] ICHG=%u STD_MA=%u VREG=%u ITERM=%u BOARD_APPROVED=%u",
        limits.ichg_ma,U6_PACK_STANDARD_MA,limits.vreg_mv,limits.iterm_ma,(unsigned)approved);
    bool protections=approved && !rc &&
        u6_charge_profile_protection(p,ntc,chg0,timer);
    bool voltage=approved && vbat_ok && u6_charge_voltage_ok(p,adc_latest.values[U6_VBAT]);
    bool input=usb && usb_configured && (st1&7u)==1u &&
        limits_ok && limits.iindpm_ma>=100 && limits.iindpm_ma<=p->input_limit_ma;
    bool common=approved && protections && voltage && input && !fault && !(st0&3u) &&
        path_ok && u6_path_ready && hold_active && !hold_safety_latched;
    bool active_ok=common && ce_raw==0 && (c1&0x20u) &&
        u6_charge_profile_limits(p,&limits) &&
        (now<adc_warm_until || (adc_latest.valid&(1u<<U6_IBAT))) &&
        hold_usb;
    bool fresh_ok=fresh_probe.valid && now>=fresh_probe.t &&
        now-fresh_probe.t<=12000 &&
        atomic_get(&adc_usb_removed)==fresh_probe.edge &&
        u6_pack_fresh_agrees(true,fresh_probe.mv,vbat_ok,adc_latest.values[U6_VBAT]) &&
        u6_pack_ts_charge_window(fresh_probe.ratio_ppm);
    bool eligible=common && start_usb && fresh_ok && ce_raw==1 && !(c1&0x7fu);
    int pg_raw=wireless_input_pg_raw(), stat_raw=wireless_input_chg_sense_raw(),
        int_raw=wireless_input_vbat_int_raw();
    printk("[U6_CHARGE_PINS] CE=%d PG=%d STAT=%d INT=%d EN_CHG=%u\n",
        ce_raw,pg_raw,stat_raw,int_raw,!!(c1&0x20u));
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_PINS] CE=%d PG=%d STAT=%d INT=%d EN_CHG=%u",
        ce_raw,pg_raw,stat_raw,int_raw,!!(c1&0x20u));
    printk("[U6_AUTO_CHARGE] REQUEST=1 APPROVED=%u FRESH_OK=%u TS_NORMAL=%u USB_CFG=%u ELIGIBLE=%u\n",
        (unsigned)approved,(unsigned)fresh_ok,(unsigned)(!rc && !(fault&7u) && !(ntc[0]&0x80u)),
        (unsigned)usb_configured,(unsigned)eligible);
    nrf54lm20a_usb_debug_printf("[U6_AUTO_CHARGE] REQUEST=1 APPROVED=%u FRESH_OK=%u TS_NORMAL=%u USB_CFG=%u ELIGIBLE=%u",
        (unsigned)approved,(unsigned)fresh_ok,(unsigned)(!rc && !(fault&7u) && !(ntc[0]&0x80u)),
        (unsigned)usb_configured,(unsigned)eligible);
    bool was_active=charge_active();
    enum u6_charge_action action=u6_charge_step(&charge,eligible,active_ok);
    if(action==U6_CHARGE_STOP)charge_stop();
    else if(action==U6_CHARGE_START)charge_start(c1);
    printk("[U6_CHARGE_HOLD] MODE=%u START_USB=%u HOLD_USB=%u APPROVED=%u ACTIVE=%u LATCHED=%u\n",
        (unsigned)mode,(unsigned)start_usb,(unsigned)hold_usb,(unsigned)approved,
        (unsigned)charge_active(),(unsigned)(charge.state==U6_CHARGE_LATCHED));
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_HOLD] MODE=%u START_USB=%u HOLD_USB=%u APPROVED=%u ACTIVE=%u LATCHED=%u",
        (unsigned)mode,(unsigned)start_usb,(unsigned)hold_usb,(unsigned)approved,
        (unsigned)charge_active(),(unsigned)(charge.state==U6_CHARGE_LATCHED));
    if(approved)block&=~U6_BLOCK_PACK_UNVERIFIED;
    if(was_active && ce_raw==0 && (c1&0x20u))block&=~U6_BLOCK_CE;
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_CONDITIONS] PROFILE=%u PROTECTION=%u VOLTAGE=%u INPUT=%u",
        (unsigned)approved,(unsigned)protections,(unsigned)voltage,(unsigned)input);
    nrf54lm20a_usb_debug_printf("[U6_CHARGE_GATE] ENABLE=%u BLOCK=0x%03x PROFILE=%u STATE=%u VBAT_VALID=%u",
        (unsigned)charge_active(),block,(unsigned)approved,(unsigned)charge.state,(unsigned)vbat_ok);
}
/* Only power policy owns this GPIO; transport transitions do not. */
static void service_hold(bool want)
{
    if(!hold_configured)return;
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
    printk("[BATTERY_POWER] EARLY_INIT ce=%u i2c=%u hold_gpio_rc=%d\n",
        (unsigned)charge_disabled_pin(),(unsigned)device_is_ready(bus),rc);
    /* Do not wait for the USB stack, filtered mode, or U8 query. */
    hold_safety_latched=!charge_disabled_pin();
    service_hold(!hold_safety_latched && device_is_ready(bus));
    printk("[BATTERY_POWER] EARLY_INIT HOLD=%u source=UNVERIFIED\n",(unsigned)hold_active);
    reset_diagnostics();
}
void wireless_power_abort_init(void)
{
    if(charge_active())charge_stop();
    hold_safety_latched=true;
    service_hold(false);
    if (hold_active && hold_configured) {
        int rc=gpio_pin_configure_dt(&hold,GPIO_INPUT);
        printk("[POWER_HOLD] ABORT_DISCONNECT rc=%d\n",rc);
        if (!rc) hold_configured=false;
    }
}
/* Read-only 1 Hz recorder; independent of charge state transitions and writes.
 * U8 current is signed; U6 IBAT may be invalid when charging is disabled. */
static void recorder_service(int64_t now,enum wl_supply_mode mode)
{
    if(recorder_stamp>=0 && (mode!=recorder_sample.mode ||
       wireless_input_vbus_present()!=(bool)recorder_sample.external ||
       charge_active()!=(bool)recorder_sample.charging))recorder_stamp=-1;
    if(now<next_recorder)return;
    next_recorder=now+1000;
    recorder_stamp=-1;
    battery_soc=-1;
    if(mode!=WL_USB&&mode!=WL_WIRELESS_USB&&mode!=WL_BATTERY_REQUEST)return;
    bool external=wireless_input_vbus_present();
    if((mode==WL_BATTERY_REQUEST&&external)||(mode!=WL_BATTERY_REQUEST&&!external))return;
    uint16_t bv=0,bi=0;
    unsigned valid=0;
    if((gauge_prepared||recorder_gauge_verified)&&u6_comm_ready&&!hold_safety_latched&&device_is_ready(bus)&&
       (charge_disabled_pin()||charge_active())){
        int grc=gauge16(0x04,&bv);
        if(!grc){
            if(bv!=0)valid|=1u;
            if(!gauge16(0x10,&bi))valid|=2u;
            uint16_t soc;
            /* BQ27427 standard read-only StateOfCharge, percent. */
            if(bv!=0&&!gauge16(0x1c,&soc)&&soc<=100u)battery_soc=(int)soc;
        }
    }
    bool fresh=adc_ready&&now>=adc_latest.t&&now-adc_latest.t<=1500;
    if(fresh){
        if(adc_latest.valid&(1u<<U6_VBAT))valid|=4u;
        if(charge_active()&&(adc_latest.valid&(1u<<U6_IBAT)))valid|=8u;
        if(external&&(adc_latest.valid&(1u<<U6_VBUS)))valid|=16u;
        if(external&&(adc_latest.valid&(1u<<U6_IBUS)))valid|=32u;
    }
    if(mode==WL_BATTERY_REQUEST)valid&=3u;
    recorder_sample=(struct power_telemetry_sample){
        .mode=(uint8_t)mode,.external=external,.charging=charge_active(),.valid=(uint8_t)valid,
        .t=(uint32_t)now,.adc_t=(uint32_t)adc_latest.t,.u8v=bv,.u8i=(int16_t)bi,
        .u6v=(uint16_t)adc_latest.values[U6_VBAT],.u6i=(int16_t)adc_latest.values[U6_IBAT],
        .vbus=(uint16_t)adc_latest.values[U6_VBUS],.ibus=(int16_t)adc_latest.values[U6_IBUS]
    };
    recorder_stamp=now;
#if NRF54LM20A_USB_DEBUG_LOG
    nrf54lm20a_usb_debug_printf("[POWER_SAMPLE] t=%u mode=%s ext=%u chg=%u u8v=%u u8i=%d u6v=%d u6i=%d vbus=%d ibus=%d adc_t=%u valid=%02x",
        (unsigned)now,mode==WL_USB?"USB":mode==WL_WIRELESS_USB?"WIRELESS_USB":"BATTERY_REQUEST",
        (unsigned)external,(unsigned)charge_active(),(unsigned)bv,(int)(int16_t)bi,
        adc_latest.values[U6_VBAT],adc_latest.values[U6_IBAT],
        adc_latest.values[U6_VBUS],adc_latest.values[U6_IBUS],(unsigned)adc_latest.t,valid);
#else
    printk("[POWER_SAMPLE] t=%u mode=%s ext=%u chg=%u u8v=%u u8i=%d u6v=%d u6i=%d vbus=%d ibus=%d adc_t=%u valid=%02x\n",
        (unsigned)now,mode==WL_USB?"USB":mode==WL_WIRELESS_USB?"WIRELESS_USB":"BATTERY_REQUEST",
        (unsigned)external,(unsigned)charge_active(),(unsigned)bv,(int)(int16_t)bi,
        adc_latest.values[U6_VBAT],adc_latest.values[U6_IBAT],
        adc_latest.values[U6_VBUS],adc_latest.values[U6_IBUS],(unsigned)adc_latest.t,valid);
#endif
}
/* Called by Raw HID service in the same main-loop context as recorder_service. */
int wireless_power_soc(void)
{
    int64_t now=k_uptime_get();
    if(recorder_stamp<0||now-recorder_stamp>1500||service_mode!=recorder_sample.mode||
       wireless_input_vbus_present()!=(bool)recorder_sample.external)return -ENODATA;
    return battery_soc<0?-ENODATA:battery_soc;
}
bool wireless_power_dfu_allowed(void)
{
    int64_t now=k_uptime_get();
    return wireless_power_transport_allowed(now)&&wireless_power_soc()>=50&&
           (recorder_sample.valid&1u)&&recorder_sample.u8v>=3800u&&adc_latest.values[U6_VBAT]>=3800&&
           adc_ready&&now>=adc_latest.t&&now-adc_latest.t<=1500&&
           ((adc_latest.valid&((1u<<U6_VBAT)|(1u<<U6_VSYS)))==((1u<<U6_VBAT)|(1u<<U6_VSYS)))&&adc_latest.values[U6_VSYS]>=3500;
}
void wireless_power_dfu_diagnose(void)
{
    int64_t now=k_uptime_get();
    int sample_age=recorder_stamp<0?-1:(int)(now-recorder_stamp);
    int adc_age=adc_ready?(int)(now-adc_latest.t):-1;
    printk("[DFU_POWER] transport=%u soc=%d recorder_age=%d adc_age=%d\n",
        (unsigned)wireless_power_transport_allowed(now),wireless_power_soc(),sample_age,adc_age);
    printk("[DFU_POWER] u8v=%u u6v=%d vsys=%d sample_valid=%02x adc_valid=%02x\n",
        (unsigned)recorder_sample.u8v,adc_latest.values[U6_VBAT],adc_latest.values[U6_VSYS],
        (unsigned)recorder_sample.valid,(unsigned)adc_latest.valid);
}
void wireless_power_telemetry_read(uint8_t out[POWER_TELEMETRY_SIZE])
{
    int64_t now=k_uptime_get();
    bool fresh=recorder_stamp>=0 && now>=recorder_stamp && now-recorder_stamp<=1500 &&
        service_mode==recorder_sample.mode && wireless_input_vbus_present()==(bool)recorder_sample.external &&
        charge_active()==(bool)recorder_sample.charging;
    power_telemetry_encode(out,fresh?&recorder_sample:NULL);
}
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured)
{
    static const char *const names[] = {"UNKNOWN","USB","WIRELESS_USB","BATTERY_REQUEST","OFF_REQUEST"};
    bool battery_entry=mode==WL_BATTERY_REQUEST&&service_mode!=WL_BATTERY_REQUEST;
    service_mode=mode;
    service_usb_configured=usb_configured;
    if(battery_entry){
        /* Never use a pre-switch sample to qualify a new battery session. */
        adc_latest.valid=0;
        adc_next=now;
        next_poll=0;
        printk("[U6_ADC_BOOT] BATTERY_ENTRY ADC_READY=%u; fresh sample required\n",(unsigned)adc_ready);
    }
    bool configured_source=usb_configured && wireless_input_vbus_present() &&
        wireless_input_pg_raw()==0;
    if(configured_source && (!configured_source_seen || configured_edge!=atomic_get(&adc_usb_removed)) && !charge_active()){
        configured_edge=atomic_get(&adc_usb_removed);
        adc_ready=false;
        adc_latest.valid=0;
        fresh_probe.valid=false;
        next_ts_probe=0;
        next_poll=0;
        printk("[U6_USB_RECONNECT] mode=%s ADC_REINIT=1 QUALIFY_AGAIN=1\n",names[mode]);
    }
    configured_source_seen=configured_source;
    if(u6_probe_session_update(&enchg_session,mode,
        usb_configured && wireless_input_vbus_present(),
        (uint32_t)atomic_get(&adc_usb_removed))){
        /* A switch requests fresh qualification only, never clears a fault. */
        if(charge.state==U6_CHARGE_QUALIFY){
            charge.state=U6_CHARGE_BLOCKED;
            charge.good_count=0;
        }
        printk("[U6_CHARGE_RECHECK] SWITCH SEQ=%u MODE=%s EXTERNAL=%u\n",
            (unsigned)enchg_session.seq,names[mode],(unsigned)enchg_session.external);
    }
    if(!configured_source || (mode!=WL_USB && mode!=WL_WIRELESS_USB && mode!=WL_UNKNOWN) ||
        atomic_get(&adc_usb_removed)!=fresh_probe.edge) {
        fresh_probe.valid=false;
        next_ts_probe=0;
    }
    if(charge_active() && (!charge_hold_usb_ok(mode,usb_configured) ||
        !ce_configured || gpio_pin_get_raw(ce.port,ce.pin)!=0 ||
        !device_is_ready(bus) || hold_safety_latched)){
        printk("[U6_CHARGE_HOLD] STOP physical USB/session/CE/safety check failed\n");
        bool removed=atomic_get(&adc_usb_removed)!=charge_removed_start ||
            (!wireless_input_vbus_present() && wireless_input_pg_raw()==1);
        bool clean=removed && ce_configured && gpio_pin_get_raw(ce.port,ce.pin)==0 &&
            device_is_ready(bus) && !hold_safety_latched;
        charge_stop_impl(clean);
    }
    if (!charge_active() && !charge_disabled_pin() && !hold_safety_latched) {
        hold_safety_latched=true;
        printk("[BATTERY_POWER] HOLD_SAFETY_LATCH CE_NOT_HIGH\n");
    }
    bool was_pending=hold_policy.off_pending;
    bool want=wl_hold_wanted(&hold_policy,mode,now,
        !hold_safety_latched && device_is_ready(bus));
    if (!was_pending && hold_policy.off_pending)
        printk("[POWER_HOLD] OFF_PENDING delay_ms=%u\n",
            hold_policy.usb_seen&&!hold_policy.battery_seen ?
            WL_OFF_DIAG_MS : WL_OFF_CONFIRMED_MS);
    service_hold(want);
    if (!wireless_input_usb_mode()) diag_usb_seen=false;
    if(now>=next_alive){
        next_alive=now+1000;
        printk("[BATTERY_ALIVE] t=%ums mode=%s usb_cfg=%u hold=%u source=%s u6_usb_ready=%u u8_usb_ready=%u u6_comm=%u u6_path=%u safety_latch=%u\n",
            (unsigned)now,names[mode],(unsigned)usb_configured,(unsigned)hold_active,
            mode!=last_mode?"UNKNOWN":source_name(last_source),
            (unsigned)usb_path_prepared,(unsigned)gauge_prepared,
            (unsigned)u6_comm_ready,(unsigned)u6_path_ready,(unsigned)hold_safety_latched);
    }
    adc_service(now,names[mode]);
    if(charge_active() && now>=adc_warm_until &&
        (!adc_ready || !(adc_latest.valid&(1u<<U6_VBAT)) ||
         !(adc_latest.valid&(1u<<U6_IBAT)) ||
         !u6_charge_voltage_ok(&u6_pack_profile,adc_latest.values[U6_VBAT]) ||
         adc_latest.values[U6_IBAT]>(int)U6_PACK_STANDARD_MA ||
         now-adc_latest.t>1500))charge_stop();
    recorder_service(now,mode);
    if (now < next_poll && mode == last_mode) return;
    bool mode_changed=mode!=last_mode;
    if(mode_changed && mode==WL_USB) gauge_prepared=false;
    last_mode = mode;
    next_poll = now + 2000;
    enchg_probe_report(now,mode,usb_configured);
    last_source=WL_SOURCE_UNKNOWN;
    if (!device_is_ready(bus) || (!charge_active() && !charge_disabled_pin())) {
        u6_comm_ready=false;
        u6_path_ready=false;
        gauge_prepared=false;
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s BLOCKED ce=%u i2c=%u",
            names[mode], (unsigned)charge_disabled_pin(), (unsigned)device_is_ready(bus));
        return;
    }
    uint8_t id=0, ctrl1=0, ctrl3=0, st0=0, st1=0, fault=0;
    int rc = rd8(0x38, &id);
    if (!rc && !wl_id_ok(id)) rc = -ENODEV;
    if (!rc) rc = rd8(CTRL1, &ctrl1);
    if (!rc) rc = rd8(CTRL3, &ctrl3);
    if (!rc) rc = rd8(0x1f, &fault);
    if (!rc && wl_hold_fault(fault) && !hold_safety_latched) {
        if(charge_active())charge_stop();
        hold_safety_latched=true;
        service_hold(false);
        printk("[BATTERY_POWER] HOLD_SAFETY_LATCH U6_FAULT=0x%02x\n",(unsigned)fault);
    }
    /* Prepare before USB enumeration; only validated external VBUS and
     * CE-high permit charger writes. Never request ship/reset/OTG. */
    if (!rc && !hold_safety_latched && charge_disabled_pin() && external_mode_live(mode)) {
        uint8_t wanted=wl_ctrl1_inhibit(ctrl1);
        rc=update_ctrl(CTRL1,ctrl1,wanted,&ctrl1,mode);
        if (!rc) rc = update_ctrl(CTRL3, ctrl3, wl_ctrl3_normal(ctrl3), &ctrl3, mode);
    }
    if (!rc) rc = rd8(0x1d, &st0);
    if (!rc) rc = rd8(0x1e, &st1);
    if (!rc) rc = rd8(0x1f, &fault);
    if (rc) {
        if(charge_active())charge_stop();
        u6_comm_ready=false;
        u6_path_ready=false;
        printk("[U6_INIT] mode=%s rc=%d id=0x%02x ready=0\n",names[mode],rc,(unsigned)id);
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s U6 rc=%d id=0x%02x no_verified_path",
            names[mode], rc, (unsigned)id);
    } else {
        printk("[U6_FAULT] raw=0x%02x VBUS=%u BAT=%u SYS=%u OTG=%u TSHUT=%u TS_STAT=%u TS=%s\n",
            (unsigned)fault,!!(fault&0x80),!!(fault&0x40),!!(fault&0x20),
            !!(fault&0x10),!!(fault&8),(unsigned)(fault&7),wl_ts_name(fault));
        bool normal = (ctrl3 & 0x4bu) == 0;
        int pg=wireless_input_pg_raw();
        last_source=wl_source_eval(mode,pg,st1,ctrl3,fault);
        u6_comm_ready=true;
        u6_path_ready=wl_path_normal((uint8_t)(ctrl1&~0x20u),ctrl3,fault);
        if (wl_hold_fault(fault) && !hold_safety_latched) {
            if(charge_active())charge_stop();
            hold_safety_latched=true;
            service_hold(false);
            printk("[BATTERY_POWER] HOLD_SAFETY_LATCH U6_FAULT=0x%02x\n",(unsigned)fault);
        }
        /* Historical USB preflight is not a live supply measurement and
         * no longer expires on entering Wireless. */
        bool external_ready=u6_path_ready && !hold_safety_latched &&
            last_source==WL_SOURCE_USB && wireless_input_vbus_present();
        if (mode==WL_USB) {
            if (external_ready) usb_path_prepared=true;
            printk("[U6_INIT] mode=USB C1=0x%02x C3=0x%02x watchdog_cfg=%u ready=%u\n",
                (unsigned)ctrl1,(unsigned)ctrl3,(unsigned)(ctrl1&3u),(unsigned)external_ready);
        }
        bool ready=u6_path_ready && !hold_safety_latched;
        if(last_source!=WL_SOURCE_UNKNOWN&&last_source!=previous_source){
            printk("[POWER_PATH] transition=%s->%s t=%ums\n",source_name(previous_source),source_name(last_source),(unsigned)now);
            previous_source=last_source;
        }
        printk("[POWER_PATH] t=%ums mode=%s source=%s PG=%d VBUS_STAT=%u WD=%u armed=%u hold=%u\n",
            (unsigned)now,names[mode],source_name(last_source),
            pg,(unsigned)(st1&7u),(unsigned)(st0&1u),(unsigned)ready,(unsigned)hold_active);
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] PATH mode=%s U6 rc=0 id=0x%02x CE=%s C1=0x%02x C3=0x%02x BATFET=%s STAT0=0x%02x STAT1=0x%02x FAULT=0x%02x",
            names[mode], (unsigned)id, charge_disabled_pin()?"H":"L", (unsigned)ctrl1, (unsigned)ctrl3,
            normal ? "NORMAL" : "NOT_NORMAL", (unsigned)st0, (unsigned)st1, (unsigned)fault);
    }
    if(charge_active() && hold_safety_latched)charge_stop();
    adc_configure(mode);
    charge_diagnostics(now,mode,ctrl1,st0,st1,fault,!rc && !hold_safety_latched,usb_configured);
    if (!rc && usb_configured) {
        ts_probe(now,mode);
        if(!u6_charge_profile_valid(&u6_pack_profile))enchg_probe(now,mode);
    }
    /* USB preflight is independent of U6 readiness: diagnose both devices
     * while external power is still available. Never defer Control writes
     * to Wireless mode, and never guess a pack configuration. */
    /* Track survival with RTT even when USB HID is no longer available.
     * A candidate is not proof of the absence of other bench supplies. */
    if(wireless_input_vbus_present() && usb_configured)unplug_observed=false;
    if(unplug_observed){
        const unsigned mask=(1u<<U6_VBAT)|(1u<<U6_VSYS)|(1u<<U6_VBUS);
        bool volts_ok=adc_ready && now>=adc_latest.t && now-adc_latest.t<=1500 &&
            (adc_latest.valid&mask)==mask;
        bool candidate=wl_battery_candidate(mode,wireless_input_vbus_present(),usb_configured,
            hold_active && u6_path_ready && !hold_safety_latched,last_source,volts_ok,
            adc_latest.values[U6_VBAT],adc_latest.values[U6_VSYS],adc_latest.values[U6_VBUS]);
        printk("[BATTERY_UNPLUG] LIVE elapsed_ms=%u mode=%s source=%s hold=%u VBAT=%d VSYS=%d VBUS=%d ADC_OK=%u CANDIDATE=%u\n",
            (unsigned)(now-unplug_at),names[mode],source_name(last_source),(unsigned)hold_active,
            adc_latest.values[U6_VBAT],adc_latest.values[U6_VSYS],adc_latest.values[U6_VBUS],
            (unsigned)volts_ok,(unsigned)candidate);
    }
    if (mode==WL_UNKNOWN || mode==WL_OFF_REQUEST || hold_safety_latched) return;
    const bool usb_mode=mode==WL_USB && wireless_input_usb_mode();
    if (!charge_active() && usb_mode && (!diag_usb_seen || (!gauge_prepared && now>=next_diag))) {
        gauge_diagnostics();
        diag_usb_seen=true;
        next_diag=now+10000;
    }
    if (!charge_active() && usb_mode && !gauge_prepared) {
        int grc=gauge_preinit();
        if(grc) {
            printk("[U8_INIT] USB_READY=0 rc=%d SDA=%d SCL=%d\n",grc,
                gpio_pin_get_raw(sda.port,sda.pin),gpio_pin_get_raw(scl.port,scl.pin));
            nrf54lm20a_usb_debug_printf("[U8_INIT] USB_READY=0 rc=%d MODEL_WRITE=BLOCKED_UNAPPROVED",grc);
            printk("[BATTERY_INIT] mode=%s U6_USB_READY=%u U8_USB_READY=0 U6_COMM=%u U6_PATH=%u HOLD=%u MODEL_WRITE=BLOCKED_UNAPPROVED\n",
                names[mode],(unsigned)usb_path_prepared,(unsigned)u6_comm_ready,(unsigned)u6_path_ready,(unsigned)hold_active);
            printk("[BATTERY_COMPARE] RESULT=0 U8_UNAVAILABLE rc=%d DIAG_ONLY=1\n",grc);
            return; /* retry next 2-second service pass */
        }
    }
    static const uint8_t regs[] = {0x04, 0x06, 0x10, 0x1c};
    static const char *const labels[] = {"VOLT", "FLAGS", "AVG_CURRENT", "SOC"};
    uint16_t values[4]={0};
    uint8_t valid=0;
    for(unsigned i=0;i<4;++i) {
        if (usb_mode && !wireless_input_usb_mode()) break;
        int grc=gauge16(regs[i],&values[i]);
        if(!grc) valid|=(uint8_t)(1u<<i);
        printk("[U8] mode=%s reg=0x%02x %s rc=%d raw=0x%04x valid=0x%02x\n",
            names[mode],(unsigned)regs[i],labels[i],grc,
            grc?0u:(unsigned)values[i],(unsigned)valid);
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 addr=0x55 reg=0x%02x %s rc=%d raw=0x%04x valid=0x%02x",
            (unsigned)regs[i],labels[i],grc,grc?0u:(unsigned)values[i],(unsigned)valid);
        if(grc) break; /* avoid repeated traffic to a nonresponding gauge */
    }
    if (usb_mode && !charge_active()) {
        gauge_prepared=valid==0x0f && wireless_input_usb_mode();
        printk("[U8_INIT] USB_READY=%u valid=0x%02x MODEL_WRITE=BLOCKED_UNAPPROVED\n",
            (unsigned)gauge_prepared,(unsigned)valid);
        nrf54lm20a_usb_debug_printf("[U8_INIT] USB_READY=%u valid=0x%02x MODEL_WRITE=BLOCKED_UNAPPROVED",
            (unsigned)gauge_prepared,(unsigned)valid);
    }
    bool u6_vvalid=adc_ready && (adc_latest.valid&(1u<<U6_VBAT)) &&
        now>=adc_latest.t && now-adc_latest.t<=1500;
    enum wl_battery_compare comparison=wl_battery_compare(u6_vvalid,adc_latest.values[U6_VBAT],
        !!(valid&1u),(int)values[0]);
    printk("[BATTERY_COMPARE] U6=%d U8=%u U6_VALID=%u U8_VALID=%u RESULT=%u DELTA_MV=%d DIAG_ONLY=1\n",
        adc_latest.values[U6_VBAT],(unsigned)values[0],(unsigned)u6_vvalid,!!(valid&1u),
        (unsigned)comparison,u6_vvalid&&(valid&1u)?adc_latest.values[U6_VBAT]-(int)values[0]:0);
    nrf54lm20a_usb_debug_printf("[BATTERY_COMPARE] U6=%d U8=%u U6_VALID=%u U8_VALID=%u RESULT=%u",
        adc_latest.values[U6_VBAT],(unsigned)values[0],(unsigned)u6_vvalid,!!(valid&1u),(unsigned)comparison);
    recorder_gauge_verified=valid==0x0f;
    if (valid==0x0f) {
        printk("[BATTERY] t=%ums mode=%s mV=%u mA=%d SOC_RAW=%u FLAGS=0x%04x BAT_DET=%u ITPOR=%u CFGUP=%u gauge_model=UNVERIFIED\n",
            (unsigned)now,names[mode],(unsigned)values[0],(int)(int16_t)values[2],
            (unsigned)values[3],(unsigned)values[1],(unsigned)!!(values[1]&8u),
            (unsigned)!!(values[1]&0x20u),(unsigned)!!(values[1]&0x10u));
        nrf54lm20a_usb_debug_printf("[WIRELESS_POWER] U8 mV=%u mA=%d SOC_RAW=%u FLAGS=0x%04x gauge_model=UNVERIFIED",
            (unsigned)values[0],(int)(int16_t)values[2],(unsigned)values[3],(unsigned)values[1]);
    }
    printk("[BATTERY_INIT] mode=%s U6_USB_READY=%u U8_USB_READY=%u U6_COMM=%u U6_PATH=%u HOLD=%u MODEL_WRITE=BLOCKED_UNAPPROVED\n",
        names[mode],(unsigned)usb_path_prepared,(unsigned)gauge_prepared,
        (unsigned)u6_comm_ready,(unsigned)u6_path_ready,(unsigned)hold_active);
}

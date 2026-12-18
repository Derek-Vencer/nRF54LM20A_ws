/* Dedicated DK-only USB lab application; no product GPIOs or auto typing.
 * API reference: Nordic sdk-zephyr ncs-v3.4.3 USB device-next HID sample.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>
#include "hid_report.h"

#if !defined(CONFIG_BOARD_NRF54LM20DK)
#error "USB lab application may only target the official DK"
#endif
/* Unassigned IDs are compile-test sentinels. Never enable USB with them. */
static volatile uint16_t lab_vid = NRF54LM20A_USB_VID;
static volatile uint16_t lab_pid = NRF54LM20A_USB_PID;
USBD_DEVICE_DEFINE(lab_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   NRF54LM20A_USB_VID, NRF54LM20A_USB_PID);
USBD_DESC_LANG_DEFINE(lab_lang);
USBD_DESC_MANUFACTURER_DEFINE(lab_mfr, "nRF54LM20A Lab");
USBD_DESC_PRODUCT_DEFINE(lab_product, "nRF54LM20A NKRO DK Test");
USBD_CONFIGURATION_DEFINE(lab_fs, USB_SCD_SELF_POWERED, 50, NULL);
USBD_CONFIGURATION_DEFINE(lab_hs, USB_SCD_SELF_POWERED, 50, NULL);

static const struct device *const hid_dev = DEVICE_DT_GET_ONE(zephyr_hid_device);
static const struct gpio_dt_spec buttons[] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(sw1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(sw2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(sw3), gpios),
};
UDC_STATIC_BUF_DEFINE(tx_report, NRF54LM20A_NKRO_SIZE);
static uint8_t last_report[NRF54LM20A_NKRO_SIZE];
static struct k_spinlock report_lock;
static atomic_t ready, epoch, busy, idle_ms, leds;

static void iface_ready(const struct device *dev, bool active)
{
    ARG_UNUSED(dev);
    k_spinlock_key_t key = k_spin_lock(&report_lock);
    memset(last_report, 0, sizeof(last_report));
    atomic_set(&ready, active);
    atomic_inc(&epoch);
    atomic_set(&idle_ms, 0);
    atomic_set(&leds, 0);
    k_spin_unlock(&report_lock, key);
    /* Do not clear busy here; a queued transfer may still own tx_report. */
}
static void input_done(const struct device *dev, const uint8_t *const report)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(report);
    atomic_clear(&busy);
}
static int get_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (id != 0 || !buf) return -ENOTSUP;
    if (type == HID_REPORT_TYPE_OUTPUT) {
        if (len < 1) return 0;
        buf[0] = (uint8_t)atomic_get(&leds);
        return 1;
    }
    if (type != HID_REPORT_TYPE_INPUT) return -ENOTSUP;
    unsigned int n = MIN(len, NRF54LM20A_NKRO_SIZE);
    k_spinlock_key_t key = k_spin_lock(&report_lock);
    memcpy(buf, last_report, n);
    k_spin_unlock(&report_lock, key);
    return (int)n;
}
static int set_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, const uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (type != HID_REPORT_TYPE_OUTPUT || id != 0 || len != 1 || !buf)
        return -ENOTSUP;
    atomic_set(&leds, buf[0] & NRF54LM20A_LED_MASK);
    return 0;
}
static void set_idle(const struct device *dev, uint8_t id, uint32_t ms)
{
    ARG_UNUSED(dev);
    if (id == 0) atomic_set(&idle_ms, (atomic_val_t)ms);
}
static const struct hid_device_ops hid_ops = {
    .iface_ready = iface_ready,
    .get_report = get_report,
    .set_report = set_report,
    .set_idle = set_idle,
    .input_report_done = input_done,
};

static void usb_msg(struct usbd_context *const ctx, const struct usbd_msg *const msg)
{
    int rc = 0;
    if (usbd_can_detect_vbus(ctx)) {
        if (msg->type == USBD_MSG_VBUS_READY) rc = usbd_enable(ctx);
        if (msg->type == USBD_MSG_VBUS_REMOVED) rc = usbd_disable(ctx);
    }
    if (msg->type == USBD_MSG_CONFIGURATION)
        printk("[USB] configuration=%d speed=%s\n", msg->status,
               usbd_bus_speed(ctx) == USBD_SPEED_HS ? "HS" : "FS");
    if (msg->type == USBD_MSG_RESUME) atomic_inc(&epoch);
    if (rc != 0) printk("[USB] VBUS operation error=%d\n", rc);
}

static int usb_start(void)
{
    int rc;
    if (!device_is_ready(hid_dev)) return -ENODEV;
    rc = hid_device_register(hid_dev, nrf54lm20a_nkro_descriptor,
                             nrf54lm20a_nkro_descriptor_size, &hid_ops);
    if (rc) return rc;
    rc = usbd_add_descriptor(&lab_usbd, &lab_lang);
    if (rc) return rc;
    rc = usbd_add_descriptor(&lab_usbd, &lab_mfr);
    if (rc) return rc;
    rc = usbd_add_descriptor(&lab_usbd, &lab_product);
    if (rc) return rc;
    if (USBD_SUPPORTS_HIGH_SPEED && usbd_caps_speed(&lab_usbd) == USBD_SPEED_HS) {
        rc = usbd_add_configuration(&lab_usbd, USBD_SPEED_HS, &lab_hs);
        if (rc) return rc;
        rc = usbd_register_class(&lab_usbd, "hid_0", USBD_SPEED_HS, 1);
        if (rc) return rc;
    }
    rc = usbd_add_configuration(&lab_usbd, USBD_SPEED_FS, &lab_fs);
    if (rc) return rc;
    rc = usbd_register_class(&lab_usbd, "hid_0", USBD_SPEED_FS, 1);
    if (rc) return rc;
    usbd_self_powered(&lab_usbd, true);
    rc = usbd_msg_register_cb(&lab_usbd, usb_msg);
    if (rc) return rc;
    rc = usbd_init(&lab_usbd);
    if (rc) return rc;
    return usbd_can_detect_vbus(&lab_usbd) ? 0 : usbd_enable(&lab_usbd);
}

static int read_buttons(void)
{
    unsigned int mask = 0;
    for (unsigned int i = 0; i < ARRAY_SIZE(buttons); ++i) {
        int v = gpio_pin_get_dt(&buttons[i]);
        if (v < 0) return v;
        if (v) mask |= BIT(i);
    }
    return (int)mask;
}

int main(void)
{
    printk("nRF54LM20A USB DK lab v" NRF54LM20A_FW_VERSION "\n");
    int rc = nrf54lm20a_hid_selftest();
    if (rc) { printk("[HID_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[HID_SELFTEST] PASS (report encoding only)\n");
    if (!lab_vid || !lab_pid) {
        printk("[USB] BLOCKED: provide authorized lab VID/PID at build time\n");
        return 0;
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(buttons); ++i) {
        if (!gpio_is_ready_dt(&buttons[i])) return -ENODEV;
        rc = gpio_pin_configure_dt(&buttons[i], GPIO_INPUT);
        if (rc) return rc;
    }
    rc = usb_start();
    if (rc) { printk("[USB] init error=%d\n", rc); return rc; }
    printk("[USB] DK lab initialized; release all buttons to arm; F13-F16 only\n");

    atomic_val_t seen = -1;
    int previous = -1, stable = 0;
    unsigned int samples = 0;
    bool armed = false, initial = true;
    int64_t last_ms = 0;
    uint8_t sent[NRF54LM20A_NKRO_SIZE] = {0};
    for (;;) {
        atomic_val_t current = atomic_get(&epoch);
        if (current != seen) {
            seen = current;
            initial = true;
            armed = false;
            previous = -1;
            stable = 0;
            samples = 0;
        }
        int raw = read_buttons();
        if (raw < 0) {
            armed = false;
            stable = 0;
            previous = -1;
            samples = 0;
        } else {
            if (raw != previous) { previous = raw; samples = 1; }
            else if (samples < 3u) ++samples;
            if (samples == 3u) stable = raw;
            if (samples == 3u && raw == 0 && !initial) armed = true;
        }
        struct nrf54lm20a_key_state keys = {0};
        uint8_t desired[NRF54LM20A_NKRO_SIZE];
        if (armed && !initial) {
            for (unsigned int i = 0; i < ARRAY_SIZE(buttons); ++i) {
                unsigned int u = 0x68u + i; /* F13..F16 */
                if (stable & BIT(i)) keys.bits[u / 32u] |= UINT32_C(1) << (u % 32u);
            }
        }
        rc = nrf54lm20a_nkro_encode(&keys, desired);
        if (rc) return rc;
        int64_t now = k_uptime_get();
        atomic_val_t idle = atomic_get(&idle_ms);
        bool changed = memcmp(sent, desired, sizeof(sent)) != 0;
        if (atomic_get(&ready) && !usbd_is_suspended(&lab_usbd) &&
            (initial || changed || (idle > 0 && now - last_ms >= idle)) &&
            atomic_cas(&busy, 0, 1)) {
            memcpy(tx_report, desired, sizeof(desired));
            rc = hid_device_submit_report(hid_dev, sizeof(desired), tx_report);
            if (rc) {
                atomic_clear(&busy);
            } else {
                k_spinlock_key_t key = k_spin_lock(&report_lock);
                if (atomic_get(&epoch) == current) {
                    memcpy(last_report, desired, sizeof(desired));
                    memcpy(sent, desired, sizeof(desired));
                    initial = false;
                    last_ms = now;
                }
                k_spin_unlock(&report_lock, key);
            }
        }
        k_sleep(K_MSEC(5));
    }
}

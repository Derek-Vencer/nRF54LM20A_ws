/* Official DK only. Explicit throughput lab, never generates a key press.
 * USB completion callbacks can include cancelled/failed transfers in this
 * Zephyr API, so the counters are not a bus-level success measurement.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/usb_ch9.h>
#include <zephyr/usb/class/usbd_hid.h>
#include "hid_report.h"

#if !defined(CONFIG_BOARD_NRF54LM20DK)
#error "USB rate lab must use the official nRF54LM20 DK"
#endif
#define PERIOD_US DT_PROP(DT_NODELABEL(hid_dev_0), in_polling_period_us)
#define SLOT_COUNT 2u
BUILD_ASSERT(PERIOD_US == 125, "Wrong rate-lab overlay");
BUILD_ASSERT(DT_PROP(DT_NODELABEL(hid_dev_0), in_report_size) == NRF54LM20A_NKRO_SIZE,
             "Wrong report size");
BUILD_ASSERT(USBD_SUPPORTS_HIGH_SPEED, "High-speed USB stack required");
BUILD_ASSERT(CONFIG_USBD_HID_IN_BUF_COUNT >= 4, "Insufficient class buffer pool");

static volatile uint16_t lab_vid = NRF54LM20A_USB_VID;
static volatile uint16_t lab_pid = NRF54LM20A_USB_PID;
USBD_DEVICE_DEFINE(rate_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   NRF54LM20A_USB_VID, NRF54LM20A_USB_PID);
USBD_DESC_LANG_DEFINE(rate_lang);
USBD_DESC_MANUFACTURER_DEFINE(rate_mfr, "nRF54LM20A Lab");
USBD_DESC_PRODUCT_DEFINE(rate_product, "nRF54LM20A NKRO 8k Rate Lab");
USBD_CONFIGURATION_DEFINE(rate_fs, USB_SCD_SELF_POWERED, 50, NULL);
USBD_CONFIGURATION_DEFINE(rate_hs, USB_SCD_SELF_POWERED, 50, NULL);

static const struct device *const hid_dev = DEVICE_DT_GET_ONE(zephyr_hid_device);
UDC_STATIC_BUF_DEFINE(report0, NRF54LM20A_NKRO_SIZE);
UDC_STATIC_BUF_DEFINE(report1, NRF54LM20A_NKRO_SIZE);
static uint8_t *const reports[SLOT_COUNT] = { report0, report1 };
K_SEM_DEFINE(rate_wake, 0, 1);
static atomic_t busy, ready, epoch, fault, leds, idle_ms;
static atomic_t submitted, callbacks, rejected, unexpected;

static void iface_ready(const struct device *dev, bool active)
{
    ARG_UNUSED(dev);
    atomic_set(&ready, active);
    atomic_inc(&epoch);
    atomic_set(&leds, 0);
    atomic_set(&idle_ms, 0);
    /* Never release DMA buffer ownership on a configuration change. */
    k_sem_give(&rate_wake);
}

static void input_done(const struct device *dev, const uint8_t *const report)
{
    ARG_UNUSED(dev);
    for (unsigned int i = 0; i < SLOT_COUNT; ++i) {
        if (report == reports[i]) {
            if (atomic_test_and_clear_bit(&busy, i)) {
                atomic_inc(&callbacks);
            } else {
                atomic_inc(&unexpected);
                atomic_set(&fault, 1);
            }
            k_sem_give(&rate_wake);
            return;
        }
    }
    /* Do not guess which buffer may still be owned by the controller. */
    atomic_inc(&unexpected);
    atomic_set(&fault, 1);
    k_sem_give(&rate_wake);
}

static int get_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (id != 0 || !buf) return -ENOTSUP;
    if (type == HID_REPORT_TYPE_INPUT) {
        unsigned int n = MIN(len, NRF54LM20A_NKRO_SIZE);
        memset(buf, 0, n);
        return (int)n;
    }
    if (type == HID_REPORT_TYPE_OUTPUT && len >= 1u) {
        buf[0] = (uint8_t)atomic_get(&leds);
        return 1;
    }
    return -ENOTSUP;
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
    /* Intentional lab exception: continuously queue all-release reports.
     * Production event-driven HID must honor the host idle duration. */
}
static const struct hid_device_ops rate_ops = {
    .iface_ready = iface_ready,
    .get_report = get_report,
    .set_report = set_report,
    .set_idle = set_idle,
    .input_report_done = input_done,
};

static void usb_msg(struct usbd_context *const ctx, const struct usbd_msg *const msg)
{
    int rc = 0;
    switch (msg->type) {
    case USBD_MSG_VBUS_READY:
        atomic_inc(&epoch);
        if (usbd_can_detect_vbus(ctx)) rc = usbd_enable(ctx);
        break;
    case USBD_MSG_VBUS_REMOVED:
        atomic_set(&ready, 0);
        atomic_inc(&epoch);
        if (usbd_can_detect_vbus(ctx)) rc = usbd_disable(ctx);
        break;
    case USBD_MSG_CONFIGURATION:
        atomic_inc(&epoch);
        printk("[USB] configuration=%d bus=%s\n", msg->status,
               usbd_bus_speed(ctx) == USBD_SPEED_HS ? "HS" : "FS");
        break;
    case USBD_MSG_RESET:
    case USBD_MSG_SUSPEND:
    case USBD_MSG_RESUME:
        atomic_inc(&epoch);
        break;
    case USBD_MSG_UDC_ERROR:
    case USBD_MSG_STACK_ERROR:
        atomic_set(&fault, 1);
        atomic_inc(&epoch);
        break;
    default:
        break;
    }
    if (rc) {
        printk("[USB] VBUS operation failed rc=%d\n", rc);
        atomic_set(&fault, 1);
    }
    k_sem_give(&rate_wake);
}

static int usb_start(void)
{
    int rc;
    if (!device_is_ready(hid_dev)) return -ENODEV;
    if (usbd_caps_speed(&rate_usbd) != USBD_SPEED_HS) return -ENOTSUP;
    rc = hid_device_register(hid_dev, nrf54lm20a_nkro_descriptor,
                             nrf54lm20a_nkro_descriptor_size, &rate_ops);
    if (rc) return rc;
    rc = usbd_add_descriptor(&rate_usbd, &rate_lang);
    if (rc) return rc;
    rc = usbd_add_descriptor(&rate_usbd, &rate_mfr);
    if (rc) return rc;
    rc = usbd_add_descriptor(&rate_usbd, &rate_product);
    if (rc) return rc;
    rc = usbd_add_configuration(&rate_usbd, USBD_SPEED_HS, &rate_hs);
    if (rc) return rc;
    rc = usbd_register_class(&rate_usbd, "hid_0", USBD_SPEED_HS, 1);
    if (rc) return rc;
    rc = usbd_add_configuration(&rate_usbd, USBD_SPEED_FS, &rate_fs);
    if (rc) return rc;
    rc = usbd_register_class(&rate_usbd, "hid_0", USBD_SPEED_FS, 1);
    if (rc) return rc;
    usbd_self_powered(&rate_usbd, true);
    rc = usbd_msg_register_cb(&rate_usbd, usb_msg);
    if (rc) return rc;
    rc = usbd_init(&rate_usbd);
    if (rc) return rc;
    return usbd_can_detect_vbus(&rate_usbd) ? 0 : usbd_enable(&rate_usbd);
}

static bool active(void)
{
    return atomic_get(&ready) && !atomic_get(&fault) &&
           !usbd_is_suspended(&rate_usbd);
}

static uint32_t count(const atomic_t *counter)
{
    return (uint32_t)atomic_get(counter);
}

/* Single producer in main. Callback releases only its own slot. */
static bool refill(void)
{
    for (unsigned int i = 0; i < SLOT_COUNT; ++i) {
        if (!active()) break;
        if (atomic_test_and_set_bit(&busy, i)) continue;
        int rc = hid_device_submit_report(hid_dev, NRF54LM20A_NKRO_SIZE, reports[i]);
        if (rc) {
            atomic_clear_bit(&busy, i);
            atomic_inc(&rejected);
            return false;
        }
        atomic_inc(&submitted);
    }
    return true;
}

int main(void)
{
    printk("nRF54LM20A USB rate lab v" NRF54LM20A_FW_VERSION "\n");
    printk("[RATE] requested=%u us HS bInterval=%u FS bInterval=%u report=%u B\n",
           (unsigned int)PERIOD_US, (unsigned int)USB_HS_INT_EP_INTERVAL(PERIOD_US),
           (unsigned int)USB_FS_INT_EP_INTERVAL(PERIOD_US),
           (unsigned int)NRF54LM20A_NKRO_SIZE);
    int rc = nrf54lm20a_hid_selftest();
    if (rc) { printk("[HID_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[HID_SELFTEST] PASS (report encoding only)\n");
    if (!lab_vid || !lab_pid) {
        printk("[USB] BLOCKED: provide authorized lab VID/PID at build time\n");
        return 0;
    }

    /* Buffers are immutable zero reports for the duration of the test. */
    memset(report0, 0, NRF54LM20A_NKRO_SIZE);
    memset(report1, 0, NRF54LM20A_NKRO_SIZE);
    rc = usb_start();
    if (rc) { printk("[USB] rate lab init error=%d\n", rc); return rc; }
    printk("[RATE] all-release reports only; host idle ignored for benchmark\n");

    int64_t start = k_uptime_get();
    uint32_t s0 = count(&submitted), c0 = count(&callbacks);
    uint32_t r0 = count(&rejected), e0 = count(&epoch);
    bool was_active = active();
    enum usbd_speed speed0 = usbd_bus_speed(&rate_usbd);
    for (;;) {
        if (atomic_get(&fault)) {
            printk("[RATE] stopped on fault; busy=0x%x unexpected=%u; reboot lab to retry\n",
                   (unsigned int)atomic_get(&busy), (unsigned int)count(&unexpected));
            return -EIO;
        }

        if (!refill()) {
            /* Avoid tight retry loops on pool or controller errors. */
            k_sleep(K_MSEC(1));
        } else {
            /* Completion-driven refill, with a timeout for idle/recovery.
             * No 5 ms DK button-poll delay in this target. */
            (void)k_sem_take(&rate_wake, K_MSEC(1));
        }

        int64_t now = k_uptime_get();
        if (now - start < 1000) continue;
        uint32_t s1 = count(&submitted), c1 = count(&callbacks);
        uint32_t r1 = count(&rejected), e1 = count(&epoch);
        bool is_active = active();
        enum usbd_speed speed1 = usbd_bus_speed(&rate_usbd);
        uint32_t elapsed = (uint32_t)(now - start);
        uint32_t delta = c1 - c0;
        uint32_t rate = (uint32_t)(((uint64_t)delta * 1000u) / elapsed);
        bool steady = was_active && is_active && e0 == e1 && speed0 == speed1;
        printk("[RATE] bus=%s dt_ms=%u submitted=%u callbacks=%u cb_per_s=%u "
               "reject=%u busy=0x%x idle_ms=%u epoch_stable=%u window=%s\n",
               speed1 == USBD_SPEED_HS ? "HS" : "FS",
               (unsigned int)elapsed, (unsigned int)(s1 - s0),
               (unsigned int)delta, (unsigned int)rate,
               (unsigned int)(r1 - r0), (unsigned int)atomic_get(&busy),
               (unsigned int)count(&idle_ms), (unsigned int)(e0 == e1),
               steady ? "candidate" : "discard");
        /* Completion callbacks may include errors; never print a bus PASS. */
        start = now; s0 = s1; c0 = c1; r0 = r1; e0 = e1;
        was_active = is_active; speed0 = speed1;
    }
}

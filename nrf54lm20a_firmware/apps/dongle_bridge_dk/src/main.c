/* Official DK only. Bounded RF-to-USB all-release bridge lab.
 * Never copy unauthenticated RF bytes into a host keyboard report.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <esb.h>
#include "hid_report.h"
#include "rf_bridge.h"

#if !defined(CONFIG_BOARD_NRF54LM20DK)
#error "Dongle bridge lab requires official nRF54LM20 DK"
#endif
BUILD_ASSERT(NRF54LM20A_RF_REPORT_SIZE == NRF54LM20A_NKRO_SIZE);
BUILD_ASSERT(CONFIG_ESB_MAX_PAYLOAD_LENGTH == NRF54LM20A_RF_FRAME_SIZE);
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT));
BUILD_ASSERT(!IS_ENABLED(CONFIG_ESB_MPSL_TIMESLOT));
#define LAB_WINDOW_MS 30000
#define LAB_CHANNEL 40u

static volatile uint16_t lab_vid = NRF54LM20A_USB_VID;
static volatile uint16_t lab_pid = NRF54LM20A_USB_PID;
USBD_DEVICE_DEFINE(bridge_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   NRF54LM20A_USB_VID, NRF54LM20A_USB_PID);
USBD_DESC_LANG_DEFINE(bridge_lang);
USBD_DESC_MANUFACTURER_DEFINE(bridge_mfr, "nRF54LM20A Lab");
USBD_DESC_PRODUCT_DEFINE(bridge_product, "nRF54LM20A Dongle Bridge Lab");
USBD_CONFIGURATION_DEFINE(bridge_fs, USB_SCD_SELF_POWERED, 50, NULL);
USBD_CONFIGURATION_DEFINE(bridge_hs, USB_SCD_SELF_POWERED, 50, NULL);
static const struct device *const hid_dev = DEVICE_DT_GET_ONE(zephyr_hid_device);
static const struct gpio_dt_spec start_button = GPIO_DT_SPEC_GET(DT_ALIAS(sw3), gpios);
UDC_STATIC_BUF_DEFINE(release_report, NRF54LM20A_NKRO_SIZE);
static atomic_t ready, epoch, busy, fault, idle_ms, leds, callbacks;
static bool usb_enabled;

static void iface_ready(const struct device *dev, bool active)
{
    ARG_UNUSED(dev);
    atomic_set(&ready, active);
    atomic_clear(&leds);
    atomic_clear(&idle_ms);
    atomic_inc(&epoch);
    /* A queued transfer retains buffer ownership until its callback. */
}

static void input_done(const struct device *dev, const uint8_t *const report)
{
    ARG_UNUSED(dev);
    if (report != release_report || !atomic_cas(&busy, 1, 0)) {
        atomic_set(&fault, 1);
        atomic_inc(&epoch);
        return;
    }
    /* The API provides no success/error status in this callback. */
    atomic_inc(&callbacks);
}

static int get_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (id || !buf) return -ENOTSUP;
    if (type == HID_REPORT_TYPE_INPUT) {
        unsigned int n = MIN(len, NRF54LM20A_NKRO_SIZE);
        memset(buf, 0, n);
        return (int)n;
    }
    if (type == HID_REPORT_TYPE_OUTPUT && len >= 1) {
        buf[0] = (uint8_t)atomic_get(&leds);
        return 1;
    }
    return -ENOTSUP;
}

static int set_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, const uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (type != HID_REPORT_TYPE_OUTPUT || id || len != 1 || !buf) return -ENOTSUP;
    atomic_set(&leds, buf[0] & NRF54LM20A_LED_MASK);
    return 0;
}

static void set_idle(const struct device *dev, uint8_t id, uint32_t ms)
{
    ARG_UNUSED(dev);
    if (!id) atomic_set(&idle_ms, (atomic_val_t)ms);
}
static const struct hid_device_ops hid_ops = {
    .iface_ready = iface_ready, .get_report = get_report,
    .set_report = set_report, .set_idle = set_idle,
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
        atomic_clear(&ready);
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
        atomic_set(&fault, 1);
        atomic_inc(&epoch);
        printk("[USB] VBUS operation failed=%d\n", rc);
    }
}

static int usb_start(void)
{
    if (!device_is_ready(hid_dev)) return -ENODEV;
    int rc = hid_device_register(hid_dev, nrf54lm20a_nkro_descriptor,
                                   nrf54lm20a_nkro_descriptor_size, &hid_ops);
    if (!rc) rc = usbd_add_descriptor(&bridge_usbd, &bridge_lang);
    if (!rc) rc = usbd_add_descriptor(&bridge_usbd, &bridge_mfr);
    if (!rc) rc = usbd_add_descriptor(&bridge_usbd, &bridge_product);
    if (!rc && USBD_SUPPORTS_HIGH_SPEED && usbd_caps_speed(&bridge_usbd) == USBD_SPEED_HS) {
        rc = usbd_add_configuration(&bridge_usbd, USBD_SPEED_HS, &bridge_hs);
        if (!rc) rc = usbd_register_class(&bridge_usbd, "hid_0", USBD_SPEED_HS, 1);
    }
    if (!rc) rc = usbd_add_configuration(&bridge_usbd, USBD_SPEED_FS, &bridge_fs);
    if (!rc) rc = usbd_register_class(&bridge_usbd, "hid_0", USBD_SPEED_FS, 1);
    if (rc) return rc;
    usbd_self_powered(&bridge_usbd, true);
    rc = usbd_msg_register_cb(&bridge_usbd, usb_msg);
    if (!rc) rc = usbd_init(&bridge_usbd);
    if (rc) return rc;
    return usbd_can_detect_vbus(&bridge_usbd) ? 0 : usbd_enable(&bridge_usbd);
}

static bool usb_active(void)
{
    return usb_enabled && atomic_get(&ready) && !atomic_get(&fault) &&
           !usbd_is_suspended(&bridge_usbd);
}

static void radio_event(const struct esb_evt *evt)
{
    ARG_UNUSED(evt); /* FIFO drained in application thread. */
}

static int radio_init(void)
{
    /* Same dedicated lab pipe as rf-ptx-dk v0.1.8. */
    const uint8_t base[4] = {0xd3, 0x91, 0x5a, 0xb6};
    const uint8_t prefix[1] = {0xc7};
    struct esb_config cfg = ESB_DEFAULT_CONFIG;
    cfg.mode = ESB_MODE_PRX;
    cfg.bitrate = ESB_BITRATE_2MBPS;
    cfg.crc = ESB_CRC_16BIT;
    cfg.tx_output_power = 0;
    cfg.selective_auto_ack = false;
    cfg.event_handler = radio_event;
    int rc = esb_init(&cfg);
    if (rc) return rc;
    rc = esb_set_address_length(5);
    if (!rc) rc = esb_set_base_address_0(base);
    if (!rc) rc = esb_set_prefixes(prefix, ARRAY_SIZE(prefix));
    if (!rc) rc = esb_set_rf_channel(LAB_CHANNEL);
    if (rc) esb_disable();
    return rc;
}

static int wait_for_start(void)
{
    if (!gpio_is_ready_dt(&start_button)) return -ENODEV;
    int rc = gpio_pin_configure_dt(&start_button, GPIO_INPUT);
    if (rc) return rc;
    bool released = false;
    unsigned int samples = 0;
    printk("[BRIDGE] release SW3 then press SW3 to start 30s PRX test\n");
    for (;;) {
        int pressed = gpio_pin_get_dt(&start_button);
        if (pressed < 0) return pressed;
        if (!released) {
            samples = pressed ? 0u : samples + 1u;
            if (samples >= 3u) { released = true; samples = 0; }
        } else {
            samples = pressed ? samples + 1u : 0u;
            if (samples >= 3u) return 0;
        }
        k_sleep(K_MSEC(5));
    }
}

struct usb_stats {
    uint32_t initial, idle, rejects;
    uint32_t last_ms;
    atomic_val_t seen;
    bool initial_needed;
};

static void sync_usb(struct nrf54lm20a_bridge *b, struct usb_stats *u)
{
    atomic_val_t current = atomic_get(&epoch);
    bool active = usb_active();
    if (current != u->seen || active != b->online) {
        nrf54lm20a_bridge_usb_epoch(b, active);
        u->seen = current;
        u->initial_needed = active;
    }
}

static int drain_rx(struct nrf54lm20a_bridge *b)
{
    for (unsigned int i = 0; i < CONFIG_ESB_RX_FIFO_SIZE; ++i) {
        struct esb_payload payload;
        int rc = esb_read_rx_payload(&payload);
        if (rc == -ENODATA) return 0;
        if (rc) return rc;
        nrf54lm20a_bridge_ingest(b, payload.pipe, payload.data, payload.length,
                              k_uptime_get_32());
    }
    return 0;
}

static void service_usb(struct nrf54lm20a_bridge *b, struct usb_stats *u)
{
    sync_usb(b, u);
    uint32_t now = k_uptime_get_32();
    nrf54lm20a_bridge_expire(b, now);
    atomic_val_t idle = atomic_get(&idle_ms);
    bool idle_due = idle > 0 && now - u->last_ms >= (uint32_t)idle;
    if (!b->online || (!u->initial_needed && !b->pending && !idle_due)) return;
    if (!atomic_cas(&busy, 0, 1)) return;
    if (atomic_get(&epoch) != u->seen || !usb_active()) {
        atomic_clear(&busy);
        sync_usb(b, u);
        return;
    }
    /* Invariant: only this immutable zero report is ever submitted. */
    int rc = hid_device_submit_report(hid_dev, NRF54LM20A_NKRO_SIZE, release_report);
    if (rc) {
        atomic_clear(&busy);
        ++u->rejects;
        return;
    }
    if (u->initial_needed) {
        ++u->initial;
        u->initial_needed = false;
    } else if (b->pending) {
        nrf54lm20a_bridge_submitted(b, k_uptime_get_32());
    } else {
        ++u->idle;
    }
    u->last_ms = k_uptime_get_32();
    /* An epoch change during submission is observed on the next call.
     * Submitted counts stack acceptance, even if subsequently cancelled. */
}

static void report(const char *tag, const struct nrf54lm20a_bridge *b,
                   const struct usb_stats *u)
{
    printk("[%s] rf_accepted=%u invalid=%u blocked_nonzero=%u dup=%u old=%u missing_est=%u link_timeout=%u\n",
           tag, (unsigned int)b->accepted, (unsigned int)b->invalid,
           (unsigned int)b->nonzero, (unsigned int)b->duplicate, (unsigned int)b->old,
           (unsigned int)b->missing, (unsigned int)b->link_timeouts);
    printk("[%s] rf_usb_submit=%u offline_drop=%u replaced=%u expired=%u epoch_drop=%u pending=%u max_queue_ms=%u\n",
           tag, (unsigned int)b->submitted, (unsigned int)b->offline_drop,
           (unsigned int)b->replaced, (unsigned int)b->expired, (unsigned int)b->epoch_drop,
           (unsigned int)b->pending, (unsigned int)b->max_queue_ms);
    printk("[%s] usb_initial=%u usb_idle=%u usb_callbacks=%u usb_reject=%u usb_busy=%d usb_fault=%d leds=0x%02x\n",
           tag, (unsigned int)u->initial, (unsigned int)u->idle,
           (unsigned int)atomic_get(&callbacks), (unsigned int)u->rejects,
           (int)atomic_get(&busy), (int)atomic_get(&fault), (unsigned int)atomic_get(&leds));
}

int main(void)
{
    printk("nRF54LM20A RF-USB Dongle DK lab v" NRF54LM20A_FW_VERSION "\n");
    int rc = nrf54lm20a_rf_selftest();
    if (rc) { printk("[RF_FRAME_SELFTEST] FAIL line=%d\n", rc); return 1; }
    rc = nrf54lm20a_hid_selftest();
    if (rc) { printk("[HID_SELFTEST] FAIL line=%d\n", rc); return 1; }
    rc = nrf54lm20a_bridge_selftest();
    if (rc) { printk("[BRIDGE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[BRIDGE_SELFTEST] PASS (release-only queue)\n");
    memset(release_report, 0, NRF54LM20A_NKRO_SIZE);
    if (!lab_vid || !lab_pid) {
        printk("[USB] BLOCKED: authorized VID/PID required; RF receive-only test available\n");
    } else {
        rc = usb_start();
        if (rc) { printk("[USB] initialization failed=%d\n", rc); return rc; }
        usb_enabled = true;
    }
    rc = wait_for_start();
    if (rc) return rc;
    rc = radio_init();
    if (rc) { printk("[RF] initialization failed=%d\n", rc); return rc; }
    rc = esb_start_rx();
    if (rc) { esb_disable(); return rc; }

    struct nrf54lm20a_bridge b = {0};
    struct usb_stats u = {.seen = -1};
    int64_t start = k_uptime_get(), next_log = start + 1000;
    printk("[BRIDGE] RF listening; start v0.1.9 PTX now; all-release only\n");
    while (k_uptime_get() - start < LAB_WINDOW_MS) {
        sync_usb(&b, &u);
        rc = drain_rx(&b);
        if (rc) break;
        service_usb(&b, &u);
        int64_t now = k_uptime_get();
        if (now >= next_log) {
            report("BRIDGE", &b, &u);
            next_log = now + 1000;
        }
        k_sleep(K_MSEC(1));
    }
    int stop_rc = esb_stop_rx();
    if (stop_rc && stop_rc != -EALREADY && !rc) rc = stop_rc;
    if (stop_rc == 0 || stop_rc == -EALREADY) {
        sync_usb(&b, &u);
        int drain_rc = drain_rx(&b);
        if (!rc) rc = drain_rc;
        service_usb(&b, &u);
    }
    if (!esb_is_idle()) (void)esb_suspend();
    esb_disable();
    /* Do not replay pending RF state after the finite test. */
    nrf54lm20a_bridge_usb_epoch(&b, false);
    int64_t end = k_uptime_get() + 100;
    while (atomic_get(&busy) && k_uptime_get() < end) k_sleep(K_MSEC(1));
    report("BRIDGE_FINAL", &b, &u);
    printk("[BRIDGE_FINAL] rc=%d; RF stopped; reset both DKs for next trial\n", rc);
    return rc;
}

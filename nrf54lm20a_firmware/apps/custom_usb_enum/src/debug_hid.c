/* Deferred Zephyr logger -> read-only vendor HID.
 * USB API is called only by the main-loop pump, never by the logger.
 * Bounded record queue and aligned single-flight transfer buffer.
 * Panic output remains on RTT, not USB. */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_output.h>
#include "debug_hid.h"
#include "debug_wire.h"

LOG_MODULE_REGISTER(nrf54lm20a_debug, LOG_LEVEL_DBG);

#define DEBUG_QUEUE_DEPTH 64u
BUILD_ASSERT(IS_ENABLED(CONFIG_LOG_MODE_DEFERRED));
BUILD_ASSERT(IS_ENABLED(CONFIG_LOG_PRINTK));
BUILD_ASSERT(!IS_ENABLED(CONFIG_LOG_BLOCK_IN_THREAD));
/* Avoid kernel scheduler/mutex logging feedback before core allocation. */
BUILD_ASSERT(CONFIG_KERNEL_LOG_LEVEL == LOG_LEVEL_INF,
             "USB debug lab requires kernel INFO (no OS DBG flood)");
BUILD_ASSERT(CONFIG_LOG_OVERRIDE_LEVEL == 0,
             "Do not globally override module log levels in USB debug lab");
BUILD_ASSERT(DT_PROP(DT_NODELABEL(hid_debug), in_report_size) == NRF54LM20A_DEBUG_REPORT);
BUILD_ASSERT(DT_PROP(DT_NODELABEL(hid_debug), in_polling_period_us) == 4000);
static const struct device *const debug_dev = DEVICE_DT_GET(DT_NODELABEL(hid_debug));
static const uint8_t descriptor[] = {
    0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01,
    0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08,
    0x95, 0x40, 0x09, 0x02, 0x81, 0x02, 0xc0,
};
struct debug_record {
    uint16_t len;
    bool truncated;
    uint8_t data[NRF54LM20A_DEBUG_RECORD];
};
K_MSGQ_DEFINE(debug_queue, sizeof(struct debug_record), DEBUG_QUEUE_DEPTH, 4);
UDC_STATIC_BUF_DEFINE(debug_report, NRF54LM20A_DEBUG_REPORT);
static atomic_t debug_ready, debug_busy, debug_fault, debug_epoch, panic_mode;
static atomic_t debug_dropped, debug_submitted, debug_completed, debug_rejected;
static atomic_t core_dropped, debug_truncated;
static struct debug_record formatting;
static uint8_t format_buf[128];
static atomic_t formatter_busy;
static struct debug_record pending;
static size_t offset;
static uint16_t sequence;
static atomic_val_t seen_epoch = -1;

static int append_output(uint8_t *data, size_t len, void *ctx)
{
    ARG_UNUSED(ctx);
    size_t n = MIN(len, sizeof(formatting.data) - formatting.len);
    memcpy(formatting.data + formatting.len, data, n);
    formatting.len += (uint16_t)n;
    if (n != len) formatting.truncated = true;
    /* Consume the full chunk even when truncating; no retry/recursion. */
    return (int)len;
}
LOG_OUTPUT_DEFINE(debug_output, append_output, format_buf, sizeof(format_buf));

static void backend_process(const struct log_backend *const backend, union log_msg_generic *msg)
{
    ARG_UNUSED(backend);
    if (!NRF54LM20A_USB_DEBUG_LOG || atomic_get(&panic_mode)) return;
    if (!atomic_cas(&formatter_busy, 0, 1)) {
        atomic_inc(&debug_dropped);
        return;
    }
    formatting.len = 0;
    formatting.truncated = false;
    log_output_msg_process(&debug_output, &msg->log,
        LOG_OUTPUT_FLAG_TIMESTAMP | LOG_OUTPUT_FLAG_FORMAT_TIMESTAMP |
        LOG_OUTPUT_FLAG_LEVEL | LOG_OUTPUT_FLAG_CRLF_LFONLY);
    if (formatting.truncated) atomic_inc(&debug_truncated);
    if (formatting.len && !atomic_get(&panic_mode) &&
        k_msgq_put(&debug_queue, &formatting, K_NO_WAIT)) atomic_inc(&debug_dropped);
    atomic_clear(&formatter_busy);
}
static void backend_dropped(const struct log_backend *const backend, uint32_t count)
{
    ARG_UNUSED(backend);
    atomic_add(&core_dropped, (atomic_val_t)count);
}
static void backend_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    atomic_set(&panic_mode, 1);
}
static const struct log_backend_api backend_api = {
    .process = backend_process, .dropped = backend_dropped, .panic = backend_panic,
};
LOG_BACKEND_DEFINE(nrf54lm20a_usb_log_backend, backend_api, NRF54LM20A_USB_DEBUG_LOG);

void nrf54lm20a_usb_debug_printf(const char *fmt, ...)
{
    if(!NRF54LM20A_USB_DEBUG_LOG)return;
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintk(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (n < 0) {
        atomic_inc(&debug_dropped);
        return;
    }
    if ((size_t)n >= sizeof(text)) {
        static const char suffix[] = " [TRUNCATED]";
        memcpy(text + sizeof(text) - sizeof(suffix), suffix, sizeof(suffix));
        atomic_inc(&debug_truncated);
    }
    printk("%s\n", text);
}
static void debug_iface(const struct device *dev, bool ready)
{
    ARG_UNUSED(dev);
    atomic_set(&debug_ready, ready);
    atomic_inc(&debug_epoch);
    /* An accepted transfer buffer remains owned until its callback. */
}
static void debug_done(const struct device *dev, const uint8_t *const report)
{
    if (dev != debug_dev || report != debug_report ||
        !atomic_cas(&debug_busy, 1, 0)) {
        atomic_set(&debug_fault, 1);
        return;
    }
    /* Includes cancelled transfers; not delivery proof. */
    atomic_inc(&debug_completed);
}
static int debug_get_report(const struct device *dev, uint8_t type, uint8_t id,
                            uint16_t len, uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (!buf || id || type != HID_REPORT_TYPE_INPUT) return -ENOTSUP;
    unsigned int n = MIN(len, NRF54LM20A_DEBUG_REPORT);
    memset(buf, 0, n);
    return (int)n;
}
static void debug_set_idle(const struct device *dev, uint8_t id, uint32_t ms)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(id);
    ARG_UNUSED(ms);
}
static const struct hid_device_ops debug_ops = {
    .iface_ready = debug_iface, .get_report = debug_get_report,
    .set_idle = debug_set_idle, .input_report_done = debug_done,
};
int nrf54lm20a_usb_debug_register(void)
{
    if (!device_is_ready(debug_dev)) return -ENODEV;
    int rc = hid_device_register(debug_dev, descriptor, sizeof(descriptor), &debug_ops);
    if (!rc) LOG_INF("Vendor HID registered; kernel log level=%d", CONFIG_KERNEL_LOG_LEVEL);
    return rc;
}
static void discard_pending(void)
{
    if (pending.len) atomic_inc(&debug_dropped);
    pending.len = 0;
    offset = 0;
}
void nrf54lm20a_usb_debug_pump(void)
{
    if(!NRF54LM20A_USB_DEBUG_LOG)return;
    atomic_val_t epoch = atomic_get(&debug_epoch);
    if (epoch != seen_epoch) {
        discard_pending();
        seen_epoch = epoch;
    }
    if (!atomic_get(&debug_ready) || atomic_get(&debug_fault) ||
        atomic_get(&panic_mode) || !atomic_cas(&debug_busy, 0, 1)) return;
    if (!pending.len && k_msgq_get(&debug_queue, &pending, K_NO_WAIT)) {
        atomic_clear(&debug_busy);
        return;
    }
    if (atomic_get(&debug_epoch) != epoch || !atomic_get(&debug_ready)) {
        discard_pending();
        atomic_clear(&debug_busy);
        return;
    }
    size_t n = nrf54lm20a_debug_encode(debug_report, pending.data, pending.len,
                                      offset, sequence++, pending.truncated);
    if (!n) {
        atomic_set(&debug_fault, 1);
        discard_pending();
        atomic_clear(&debug_busy);
        return;
    }
    int rc = hid_device_submit_report(debug_dev, NRF54LM20A_DEBUG_REPORT, debug_report);
    if (rc) {
        atomic_clear(&debug_busy);
        atomic_inc(&debug_rejected);
        discard_pending();
    } else {
        atomic_inc(&debug_submitted);
        offset += n;
        if (offset == pending.len) {
            pending.len = 0;
            offset = 0;
        }
    }
}
void nrf54lm20a_usb_debug_stats(void)
{
    if(!NRF54LM20A_USB_DEBUG_LOG)return;
    printk("[DEBUG] q=%u drop=%u sub=%u cb=%u rej=%u\n",
        (unsigned int)k_msgq_num_used_get(&debug_queue),
        (unsigned int)atomic_get(&debug_dropped),
        (unsigned int)atomic_get(&debug_submitted),
        (unsigned int)atomic_get(&debug_completed),
        (unsigned int)atomic_get(&debug_rejected));
    LOG_DBG("core_drop=%u trunc=%u fault=%d",
        (unsigned int)atomic_get(&core_dropped),
        (unsigned int)atomic_get(&debug_truncated),
        (int)atomic_get(&debug_fault));
}

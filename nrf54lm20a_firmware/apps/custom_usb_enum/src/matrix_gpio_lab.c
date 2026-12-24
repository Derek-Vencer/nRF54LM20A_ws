#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include "matrix_probe.h"
#include "matrix_gpio_lab.h"
#include "debug_hid.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include "wireless_ble.h"
#endif
#if NRF54LM20A_KEYMAP_HID
#include "keymap_hid_lab.h"
#endif
#if NRF54LM20A_MATRIX_FULL_R
#include <hal/nrf_nfct.h>
#endif

#define R_PORT DT_NODELABEL(gpio1)
#define S_PORT DT_NODELABEL(gpio2)
#define SAMPLE_MS 10
#define EDGE_LOG_LIMIT 8u
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(R_PORT));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(S_PORT));
BUILD_ASSERT(IS_ENABLED(CONFIG_GPIO_NRFX));
/* Encoder-only IRQ option; matrix pins still use polling, no IRQ setup. */
BUILD_ASSERT(IS_ENABLED(CONFIG_GPIO_NRFX_INTERRUPT) == NRF54LM20A_ENCODER_GPIO);
BUILD_ASSERT(!IS_ENABLED(CONFIG_NFCT_PINS_AS_GPIOS));
#if NRF54LM20A_MATRIX_FULL_R
BUILD_ASSERT(NRF_NFCT_HAS_PAD_CONFIG_REG);
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(nfct)));
BUILD_ASSERT(!IS_ENABLED(CONFIG_NRFX_NFCT));
BUILD_ASSERT(!IS_ENABLED(CONFIG_ARM_NONSECURE_FIRMWARE));
#define LAB_R_MASK NRF54LM20A_PROBE_FULL_R_MASK
#else
#define LAB_R_MASK NRF54LM20A_PROBE_R_MASK
#endif
BUILD_ASSERT((LAB_R_MASK &
              ~GPIO_DT_PORT_PIN_MASK_NGPIOS_EXC(R_PORT, DT_PROP(R_PORT, ngpios))) == 0);
BUILD_ASSERT((NRF54LM20A_PROBE_S_MASK &
              ~GPIO_DT_PORT_PIN_MASK_NGPIOS_EXC(S_PORT, DT_PROP(S_PORT, ngpios))) == 0);
BUILD_ASSERT((NRF54LM20A_PROBE_R_MASK & 6u) == 0); /* Default partial mode excludes P1.01/P1.02. */
static const struct device *const rp = DEVICE_DT_GET(R_PORT);
static const struct device *const sp = DEVICE_DT_GET(S_PORT);
static bool running, blocked_reported, faulted, valid;
static int fault_code;
static int64_t next_scan_ms;
static uint32_t frames, edges, omitted;
static unsigned int edge_budget;
static struct nrf54lm20a_matrix_frame previous, seen_press, seen_release;

static int set_low(void *ctx, uint32_t mask)
{
    ARG_UNUSED(ctx);
    if ((mask & ~NRF54LM20A_PROBE_S_MASK) || (mask && (mask & (mask - 1u))))
        return -EINVAL;
    /* All S pins are open-drain. A one releases, a zero sinks.
     * Masked port operation must not touch unrelated P2 pins. */
    return gpio_port_set_masked_raw(sp, NRF54LM20A_PROBE_S_MASK,
                                    NRF54LM20A_PROBE_S_MASK & ~mask);
}
static int read_ports(void *ctx, uint32_t *r, uint32_t *s)
{
    ARG_UNUSED(ctx);
    gpio_port_value_t a, b;
    int rc = gpio_port_get_raw(rp, &a);
    if (rc) return rc;
    rc = gpio_port_get_raw(sp, &b);
    if (rc) return rc;
    *r = a; *s = b;
    return 0;
}
static void wait_us(void *ctx, uint32_t us)
{
    ARG_UNUSED(ctx);
    k_busy_wait(us);
}
static const struct nrf54lm20a_probe_io io = {set_low, read_ports, wait_us};
static struct nrf54lm20a_probe probe = {.io = &io};

/* Best effort even after partial configuration. No pin beyond the allowlist.
 * A cleanup failure is a latched fault, not proof of electrical safety. */
static int disconnect_pins(void)
{
    int first = 0;
    if (device_is_ready(sp)) {
        int rc = set_low(NULL, 0);
        if (rc) first = rc;
        for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
            rc = gpio_pin_configure(sp, nrf54lm20a_probe_s_pins[s], GPIO_DISCONNECTED);
            if (rc && !first) first = rc;
        }
    }
    if (device_is_ready(rp)) {
        for (unsigned int r = probe.full_r ? 0u : 2u; r < NRF54LM20A_MATRIX_R; ++r) {
            int rc = gpio_pin_configure(rp, nrf54lm20a_probe_r_pins[r], GPIO_DISCONNECTED);
            if (rc && !first) first = rc;
        }
    }
    running = false;
    valid = false;
    memset(&previous, 0, sizeof(previous));
    return first;
}
static void fail(int rc)
{
    /* Values may be from the last recovery idle sample, not the failing step. */
    uint32_t r = probe.last_r & nrf54lm20a_probe_r_mask(probe.full_r);
    uint32_t s = probe.last_s & NRF54LM20A_PROBE_S_MASK;
    faulted = true;
    fault_code = rc;
#if NRF54LM20A_KEYMAP_HID
    km_lab_fault(rc);
#endif
    int clean = disconnect_pins();
    printk("[MATRIX] FAULT rc=%d cleanup=%d R=%08x S=%03x\n",
           rc, clean, (unsigned int)r, (unsigned int)s);
}
static int start(void)
{
    if (!device_is_ready(rp) || !device_is_ready(sp)) return -ENODEV;
    int rc = disconnect_pins();
    if (rc) return rc;
#if NRF54LM20A_MATRIX_FULL_R
    /* nRF54L volatile NFCT PADCONFIG, not UICR/RRAM.
     * NFCT is disabled in DT and no NFCT driver may own these pads.
     * Only the explicitly enabled, reviewed bench image changes the pads. */
    nrf_nfct_pad_config_enable_set(NRF_NFCT_S, false);
    if (nrf_nfct_pad_config_enable_check(NRF_NFCT_S)) return -EIO;
    probe.full_r = true;
    nrf54lm20a_usb_debug_printf("[MATRIX] NFC PADCONFIG=GPIO (runtime), R0/R1 enabled");
#endif
    for (unsigned int r = probe.full_r ? 0u : 2u; r < NRF54LM20A_MATRIX_R; ++r) {
        rc = gpio_pin_configure(rp, nrf54lm20a_probe_r_pins[r], GPIO_INPUT | GPIO_PULL_UP);
        if (rc) return rc;
    }
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
        rc = gpio_pin_configure(sp, nrf54lm20a_probe_s_pins[s],
                 GPIO_INPUT | GPIO_OUTPUT_HIGH | GPIO_OPEN_DRAIN | GPIO_PULL_UP);
        if (rc) return rc;
    }
    rc = set_low(NULL, 0);
    if (rc) return rc;
    k_busy_wait(NRF54LM20A_PROBE_SETTLE_US);
    rc = read_ports(NULL, &probe.last_r, &probe.last_s);
    if (rc) return rc;
    if (!nrf54lm20a_probe_idle_ok(probe.last_r, probe.last_s, probe.full_r)) return -EIO;
    running = true;
    printk("[MATRIX] RUN R%u..16 S0..7 RAW period=10ms mask=%08x\n",
           probe.full_r ? 0u : 2u, (unsigned int)nrf54lm20a_probe_r_mask(probe.full_r));
#if NRF54LM20A_KEYMAP_HID
    nrf54lm20a_usb_debug_printf("[MATRIX] S open-drain; R pull-up; gated mapped HID");
#else
    nrf54lm20a_usb_debug_printf("[MATRIX] S open-drain; R pull-up; release-only HID");
#endif
    return 0;
}
static void edge(void *ctx, unsigned int r, unsigned int s, bool down)
{
    ARG_UNUSED(ctx);
    ++edges;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    wireless_ble_test_event(1,(uint8_t)r,(uint8_t)s,down);
#endif
    /* Count real observed raw transitions before any edge-log suppression. */
    if (down) seen_press.s[s] |= UINT32_C(1) << r;
    else seen_release.s[s] |= UINT32_C(1) << r;
    if (edge_budget == 0) { ++omitted; return; }
    --edge_budget;
    nrf54lm20a_usb_debug_printf("[MATRIX_RAW] %s R%u S%u",
                                 down ? "PRESS" : "RELEASE", r, s);
}
void nrf54lm20a_matrix_gpio_service(bool usb_active, int64_t now_ms)
{
    if (!NRF54LM20A_MATRIX_TEST_ENABLE) {
        if (usb_active && !blocked_reported) {
            blocked_reported = true;
            nrf54lm20a_usb_debug_printf("[MATRIX] BLOCKED: explicit test enable=0");
        }
        return;
    }
    if (faulted) {
#if NRF54LM20A_KEYMAP_HID
        if(usb_active)km_lab_fault(fault_code);
#endif
        return;
    }
    if (!usb_active) {
        if (running) {
            int rc = disconnect_pins();
            if (rc) { fail(rc); return; }
            printk("[MATRIX] PAUSE; pins disconnected\n");
        }
        return;
    }
    if (!running) {
        int rc = start();
        if (rc) { fail(rc); return; }
        next_scan_ms = now_ms;
    }
    if (now_ms < next_scan_ms) return;
    next_scan_ms = now_ms + SAMPLE_MS; /* No catch-up bursts. */
    struct nrf54lm20a_matrix_frame frame;
    int rc = nrf54lm20a_probe_scan(&probe, &frame);
    if (rc) { fail(rc); return; }
    edge_budget = EDGE_LOG_LIMIT;
    rc = nrf54lm20a_matrix_diff(&previous, &frame, edge, NULL);
    if (rc < 0) { fail(rc); return; }
    previous = frame;
#if NRF54LM20A_KEYMAP_HID
    km_lab_frame(&frame,(uint32_t)k_ticks_to_us_floor64(k_uptime_ticks()));
#endif
    valid = true;
    ++frames;
}
void nrf54lm20a_matrix_gpio_status(void)
{
    nrf54lm20a_usb_debug_printf("[MATRIX] run=%d rc=%d frames=%u edges=%u",
                                 (int)running, fault_code,
                                 (unsigned int)frames, (unsigned int)edges);
    if (omitted)
        nrf54lm20a_usb_debug_printf("[MATRIX] edge_log_omitted=%u", (unsigned int)omitted);
    if (!valid) return;
    /* Full raw snapshot (S0..7, five hex digits each); framed logger. */
    nrf54lm20a_usb_debug_printf("[MATRIX] S=%05x,%05x,%05x,%05x,%05x,%05x,%05x,%05x",
        (unsigned int)previous.s[0], (unsigned int)previous.s[1],
        (unsigned int)previous.s[2], (unsigned int)previous.s[3],
        (unsigned int)previous.s[4], (unsigned int)previous.s[5],
        (unsigned int)previous.s[6], (unsigned int)previous.s[7]);
    nrf54lm20a_usb_debug_printf("[MATRIX_COVERAGE] P=%05x,%05x,%05x,%05x,%05x,%05x,%05x,%05x",
        (unsigned int)seen_press.s[0], (unsigned int)seen_press.s[1],
        (unsigned int)seen_press.s[2], (unsigned int)seen_press.s[3],
        (unsigned int)seen_press.s[4], (unsigned int)seen_press.s[5],
        (unsigned int)seen_press.s[6], (unsigned int)seen_press.s[7]);
    nrf54lm20a_usb_debug_printf("[MATRIX_COVERAGE] R=%05x,%05x,%05x,%05x,%05x,%05x,%05x,%05x",
        (unsigned int)seen_release.s[0], (unsigned int)seen_release.s[1],
        (unsigned int)seen_release.s[2], (unsigned int)seen_release.s[3],
        (unsigned int)seen_release.s[4], (unsigned int)seen_release.s[5],
        (unsigned int)seen_release.s[6], (unsigned int)seen_release.s[7]);
}

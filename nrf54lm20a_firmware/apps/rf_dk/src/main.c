/* Dedicated official DK, fixed-address isolated ESB lab.
 * No product pinmux, real key capture, USB output or automatic pairing.
 * One manually started finite test per boot.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <esb.h>
#include "rf_frame.h"

#if !defined(CONFIG_BOARD_NRF54LM20DK)
#error "ESB lab requires official nRF54LM20 DK"
#endif

BUILD_ASSERT(CONFIG_ESB_MAX_PAYLOAD_LENGTH == NRF54LM20A_RF_FRAME_SIZE);
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT));
BUILD_ASSERT(!IS_ENABLED(CONFIG_ESB_MPSL_TIMESLOT));
#define LAB_CHANNEL 40u
#define LAB_COUNT 1000u
#define LAB_PERIOD_MS 10
#define RX_WINDOW_MS 30000
#define TX_TIMEOUT_MS 100
static const struct gpio_dt_spec start_button = GPIO_DT_SPEC_GET(DT_ALIAS(sw3), gpios);

#if NRF54LM20A_RF_PTX
K_SEM_DEFINE(tx_done, 0, 1);
static atomic_t tx_result, attempts;
#endif

static void radio_event(const struct esb_evt *event)
{
#if NRF54LM20A_RF_PTX
    if (event->evt_id == ESB_EVENT_TX_SUCCESS || event->evt_id == ESB_EVENT_TX_FAILED) {
        atomic_set(&attempts, (atomic_val_t)event->tx_attempts);
        atomic_set(&tx_result, event->evt_id == ESB_EVENT_TX_SUCCESS ? 1 : -1);
        k_sem_give(&tx_done);
    }
#else
    /* PRX FIFO is drained by main. No blocking or printing in the ISR. */
    ARG_UNUSED(event);
#endif
}

static int wait_for_start(void)
{
    if (!gpio_is_ready_dt(&start_button)) return -ENODEV;
    int rc = gpio_pin_configure_dt(&start_button, GPIO_INPUT);
    if (rc) return rc;
    bool released = false;
    unsigned int samples = 0;
    printk("[RF] release SW3 then press SW3 to start one test\n");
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

static int radio_init(void)
{
    const uint8_t base[4] = {0xd3, 0x91, 0x5a, 0xb6};
    const uint8_t prefix[1] = {0xc7};
    struct esb_config cfg = ESB_DEFAULT_CONFIG;
    cfg.mode = NRF54LM20A_RF_PTX ? ESB_MODE_PTX : ESB_MODE_PRX;
    cfg.protocol = ESB_PROTOCOL_ESB_DPL;
    cfg.bitrate = ESB_BITRATE_2MBPS;
    cfg.crc = ESB_CRC_16BIT;
    cfg.tx_output_power = 0;
    cfg.retransmit_delay = 600;
    cfg.retransmit_count = 3;
    cfg.selective_auto_ack = false;
    cfg.tx_mode = ESB_TXMODE_AUTO;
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

#if NRF54LM20A_RF_PTX
static int run_ptx(void)
{
    unsigned int submitted = 0, acked = 0, failed = 0, reject = 0, timeout = 0;
    uint32_t attempts_sum = 0;
    struct esb_payload payload = {.length = NRF54LM20A_RF_FRAME_SIZE, .pipe = 0, .noack = 0};
    struct nrf54lm20a_rf_frame frame = {0};
    int rc = 0;
    int64_t begin = k_uptime_get();
    int64_t next = begin;
    for (unsigned int i = 0; i < LAB_COUNT; ++i) {
        /* One outstanding frame; no reuse of a failed FIFO entry. */
        if (!esb_is_idle()) { rc = -EBUSY; break; }
        frame.seq = (uint16_t)i;
        rc = nrf54lm20a_rf_encode(&frame, payload.data);
        if (rc) break;
        k_sem_reset(&tx_done);
        atomic_clear(&tx_result);
        atomic_clear(&attempts);
        rc = esb_write_payload(&payload);
        if (rc) {
            ++reject;
            printk("[RF_TX] submit error=%d seq=%u; abort\n", rc, i);
            break;
        }
        ++submitted;
        rc = k_sem_take(&tx_done, K_MSEC(TX_TIMEOUT_MS));
        if (rc) { ++timeout; break; }
        attempts_sum += (uint32_t)atomic_get(&attempts);
        if (atomic_get(&tx_result) == 1) {
            ++acked;
        } else {
            ++failed;
            rc = esb_flush_tx();
            if (rc) break;
        }
        if ((i + 1u) % 100u == 0u)
            printk("[RF_TX] submitted=%u ack=%u fail=%u attempts_raw_sum=%u\n",
                   submitted, acked, failed, (unsigned int)attempts_sum);
        next += LAB_PERIOD_MS;
        int64_t now = k_uptime_get();
        if (next > now) k_sleep(K_MSEC(next - now));
        else next = now; /* No catch-up burst. */
    }
    printk("[RF_TX_FINAL] elapsed_ms=%u submitted=%u ack=%u fail=%u "
           "reject=%u timeout=%u attempts_raw_sum=%u rc=%d\n",
           (unsigned int)(k_uptime_get() - begin), submitted, acked, failed,
           reject, timeout, (unsigned int)attempts_sum, rc);
    return rc;
}
#else
struct rx_stats {
    struct nrf54lm20a_rf_tracker tracker;
    uint32_t valid, gaps, missing, duplicates, old, invalid;
    int last_rssi_raw;
};

static int drain_rx(struct rx_stats *st)
{
    /* Bounded drain avoids infinite loop if an unexpected sender is present. */
    for (unsigned int i = 0; i < CONFIG_ESB_RX_FIFO_SIZE; ++i) {
        struct esb_payload payload;
        int rc = esb_read_rx_payload(&payload);
        if (rc == -ENODATA) return 0;
        if (rc) return rc;
        struct nrf54lm20a_rf_frame frame;
        rc = nrf54lm20a_rf_decode(payload.data, payload.length, &frame);
        if (rc || payload.pipe != 0) { ++st->invalid; continue; }
        /* This lab accepts only all-release reports. Never forwards to HID. */
        const uint8_t empty[NRF54LM20A_RF_REPORT_SIZE] = {0};
        if (memcmp(frame.report, empty, sizeof(empty))) { ++st->invalid; continue; }
        uint16_t missing;
        enum nrf54lm20a_rf_order order = nrf54lm20a_rf_track(&st->tracker, frame.seq, &missing);
        if (order == NRF54LM20A_RF_DUP) ++st->duplicates;
        else if (order == NRF54LM20A_RF_OLD) ++st->old;
        else {
            ++st->valid;
            if (order == NRF54LM20A_RF_GAP) { ++st->gaps; st->missing += missing; }
            st->last_rssi_raw = payload.rssi;
        }
    }
    return 0;
}

static void report_rx(const char *label, const struct rx_stats *st)
{
    printk("[%s] accepted=%u gap_events=%u missing_est=%u dup=%u old=%u "
           "invalid=%u last_seq=%u rssi_raw=%d\n",
           label, (unsigned int)st->valid, (unsigned int)st->gaps,
           (unsigned int)st->missing, (unsigned int)st->duplicates,
           (unsigned int)st->old, (unsigned int)st->invalid,
           (unsigned int)st->tracker.last, st->last_rssi_raw);
}

static int run_prx(void)
{
    struct rx_stats stats = {0};
    int rc = esb_start_rx();
    if (rc) return rc;
    int64_t start = k_uptime_get(), next_log = start + 1000;
    printk("[RF_RX] listening for 30 seconds; start PTX now\n");
    while (k_uptime_get() - start < RX_WINDOW_MS) {
        rc = drain_rx(&stats);
        if (rc) break;
        int64_t now = k_uptime_get();
        if (now >= next_log) {
            report_rx("RF_RX", &stats);
            next_log = now + 1000;
        }
        k_sleep(K_MSEC(1));
    }
    int stop_rc = esb_stop_rx();
    if (stop_rc == 0 || stop_rc == -EALREADY) {
        int drain_rc = drain_rx(&stats);
        if (!rc) rc = drain_rc;
    } else if (!rc) rc = stop_rc;
    report_rx("RF_RX_FINAL", &stats);
    printk("[RF_RX_FINAL] rc=%d\n", rc);
    return rc;
}
#endif

int main(void)
{
    printk("nRF54LM20A ESB DK %s lab v" NRF54LM20A_FW_VERSION "\n",
           NRF54LM20A_RF_PTX ? "PTX" : "PRX");
    int rc = nrf54lm20a_rf_selftest();
    if (rc) { printk("[RF_FRAME_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[RF_FRAME_SELFTEST] PASS (codec and sequence only)\n");
    printk("[RF] 2 Mbps, channel=%u, power=0 dBm, CRC16, ACK, 32-byte frame\n", LAB_CHANNEL);
    rc = wait_for_start();
    if (rc) return rc;
    rc = radio_init();
    if (rc) { printk("[RF] init failed=%d\n", rc); return rc; }
#if NRF54LM20A_RF_PTX
    rc = run_ptx();
#else
    rc = run_prx();
#endif
    /* On timeout/error stop radio activity; never retry automatically. */
    if (!esb_is_idle()) (void)esb_suspend();
    esb_disable();
    printk("[RF] test ended rc=%d; reset both DKs before another session\n", rc);
    return rc;
}

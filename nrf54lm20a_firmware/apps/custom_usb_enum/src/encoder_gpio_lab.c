/* Explicitly gated, board-reviewed GPIO diagnostic only.
 * ISR captures and decodes; USB/printk are main-thread only.
 * Cross-port reads are best effort; missed edges cannot be reconstructed. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/util.h>
#include "controls.h"
#include "matrix_probe.h"
#include "debug_hid.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include "wireless_ble.h"
#endif
#include "encoder_gpio_lab.h"
#if NRF54LM20A_ENCODER_REMAP
#include "keymap_hid_lab.h"
#endif

#define NODE DT_NODELABEL(encoder_lab)
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(NODE), "Review private encoder overlay");
BUILD_ASSERT(IS_ENABLED(CONFIG_GPIO_NRFX_INTERRUPT));
#define CFG_CHECK(n) \
    BUILD_ASSERT(DT_PROP(NODE, enc##n##_detent_ab) <= 3 && DT_PROP(NODE, enc##n##_detent_ab) >= 0); \
    BUILD_ASSERT(DT_PROP(NODE, enc##n##_edges) == 2 || DT_PROP(NODE, enc##n##_edges) == 4); \
    BUILD_ASSERT(DT_PROP(NODE, enc##n##_reverse) == 0 || DT_PROP(NODE, enc##n##_reverse) == 1)
CFG_CHECK(1);
CFG_CHECK(2);
#define CFG(n) { DT_PROP(NODE, enc##n##_detent_ab), DT_PROP(NODE, enc##n##_edges), DT_PROP(NODE, enc##n##_reverse) }
static const struct nrf54lm20a_encoder_config cfg[2] = { CFG(1), CFG(2) };
static const struct gpio_dt_spec pins[4] = {
    GPIO_DT_SPEC_GET(NODE, enc1_a_gpios), GPIO_DT_SPEC_GET(NODE, enc1_b_gpios),
    GPIO_DT_SPEC_GET(NODE, enc2_a_gpios), GPIO_DT_SPEC_GET(NODE, enc2_b_gpios)
};
static const struct gpio_dt_spec en = GPIO_DT_SPEC_GET(NODE, enable_gpios);
#define EVENT_DEPTH 64u
#define LOG_WINDOW_MS 100
#define LOG_BUDGET 4u
struct event { uint8_t idx, old, ab; int8_t step; };
struct stats { uint32_t cw, ccw, irq_count, edges, invalid, read_err, queue_drop, log_omit; uint8_t ab; };
struct irq_slot { struct gpio_callback cb; uint8_t index; bool configured, added, irq_on; };
static struct irq_slot slots[4];
static struct nrf54lm20a_encoder dec[2];
static struct stats counts[2];
static struct event events[EVENT_DEPTH];
static unsigned int head, used;
static struct k_spinlock lock;
static bool running, en_configured, faulted;
static int fault_code;
static int64_t next_budget;
static unsigned int raw_budget, step_budget;

/* Do not touch a pin until all five assignments have been validated.
 * The full matrix R mask is reserved even in partial-R mode. */
static int validate(void)
{
#ifdef NRF54LM20A_WIRELESS_FULL
    const uint8_t expected[]={0,1,9,8};
    for(unsigned int i=0;i<4;++i)
        if(pins[i].port!=DEVICE_DT_GET(DT_NODELABEL(gpio0)) || pins[i].pin!=expected[i])return -EINVAL;
    if(en.port!=DEVICE_DT_GET(DT_NODELABEL(gpio2)) || en.pin!=0)return -EINVAL;
#endif
    const struct gpio_dt_spec *all[5] = { &pins[0], &pins[1], &pins[2], &pins[3], &en };
    for (unsigned int i = 0; i < ARRAY_SIZE(all); ++i) {
        const struct gpio_dt_spec *p = all[i];
        if (!gpio_is_ready_dt(p) || p->pin >= 32u) return -ENODEV;
        uint32_t mask = BIT(p->pin);
        if ((p->port == DEVICE_DT_GET(DT_NODELABEL(gpio1)) && (mask & NRF54LM20A_PROBE_FULL_R_MASK)) ||
            (p->port == DEVICE_DT_GET(DT_NODELABEL(gpio2)) && (mask & NRF54LM20A_PROBE_S_MASK)))
            return -EINVAL;
        for (unsigned int j = 0; j < i; ++j)
            if (p->port == all[j]->port && p->pin == all[j]->pin) return -EINVAL;
        /* Physical phase levels, external pulls; no inverted or driven A/B. */
        if (i < 4u && p->dt_flags != GPIO_ACTIVE_HIGH) return -EINVAL;
    }
    /* Output topology and polarity explicitly supplied by the board reviewer.
     * Only polarity and the standard single-ended/drive mode flags accepted. */
    if (en.dt_flags & ~(GPIO_ACTIVE_LOW | GPIO_OPEN_DRAIN | GPIO_OPEN_SOURCE)) return -EINVAL;
    if ((en.dt_flags & GPIO_LINE_OPEN_DRAIN) && !(en.dt_flags & GPIO_SINGLE_ENDED))
        return -EINVAL;
    return 0;
}
static int sample(unsigned int idx, uint8_t *ab)
{
    const struct gpio_dt_spec *a = &pins[idx * 2u], *b = a + 1;
    gpio_port_value_t av, bv;
    int rc;
    if (a->port == b->port) {
        rc = gpio_port_get_raw(a->port, &av);
        if (rc) return rc;
        *ab = (uint8_t)((!!(av & BIT(a->pin)) << 1) | !!(av & BIT(b->pin)));
        return 0;
    }
    /* Repeated cross-port observations are not an atomic hardware latch. */
    for (unsigned int retry = 0; retry < 3; ++retry) {
        gpio_port_value_t av2, bv2;
        if ((rc = gpio_port_get_raw(a->port, &av)) ||
            (rc = gpio_port_get_raw(b->port, &bv)) ||
            (rc = gpio_port_get_raw(a->port, &av2)) ||
            (rc = gpio_port_get_raw(b->port, &bv2))) return rc;
        if (!((av ^ av2) & BIT(a->pin)) && !((bv ^ bv2) & BIT(b->pin))) {
            *ab = (uint8_t)((!!(av2 & BIT(a->pin)) << 1) | !!(bv2 & BIT(b->pin)));
            return 0;
        }
    }
    return -EAGAIN;
}
static void capture(unsigned int idx)
{
    uint8_t ab;
    struct stats *s = &counts[idx];
    if (sample(idx, &ab)) {
        ++s->read_err;
        nrf54lm20a_encoder_resync(&dec[idx]);
        return;
    }
    uint8_t old = s->ab;
    bool was_synced = dec[idx].synced;
    uint32_t invalid_before = dec[idx].invalid;
    int8_t step = 0;
    if (nrf54lm20a_encoder_sample(&dec[idx], ab, &step)) {
        ++s->read_err;
        nrf54lm20a_encoder_resync(&dec[idx]);
        return;
    }
    s->ab = ab;
    s->invalid += dec[idx].invalid - invalid_before;
    if (ab == old) return;
    ++s->edges;
    /* A resync sample is logged as raw observation, not a synthetic step. */
    if (was_synced && step > 0) ++s->cw;
    else if (was_synced && step < 0) ++s->ccw;
    else step = 0;
    if (used == EVENT_DEPTH) { ++s->queue_drop; return; }
    events[(head + used) % EVENT_DEPTH] = (struct event){ (uint8_t)idx, old, ab, step };
    ++used;
}
static void irq(const struct device *port, struct gpio_callback *cb, gpio_port_pins_t mask)
{
    ARG_UNUSED(port);
    ARG_UNUSED(mask);
    struct irq_slot *slot = CONTAINER_OF(cb, struct irq_slot, cb);
    k_spinlock_key_t key = k_spin_lock(&lock);
    if (running) {
        ++counts[slot->index].irq_count;
        capture(slot->index);
    }
    k_spin_unlock(&lock, key);
}
static int stop(void)
{
    k_spinlock_key_t key = k_spin_lock(&lock);
    running = false;
    for (unsigned int j = 0; j < used; ++j)
        ++counts[events[(head + j) % EVENT_DEPTH].idx].queue_drop;
    head = used = 0;
    k_spin_unlock(&lock, key);
    int first = 0;
    for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
        const struct gpio_dt_spec *p = &pins[i];
        struct irq_slot *slot = &slots[i];
        int rc;
        if (slot->irq_on) {
            rc = gpio_pin_interrupt_configure(p->port, p->pin, GPIO_INT_DISABLE);
            if (rc && !first) first = rc;
            if (!rc) slot->irq_on = false;
        }
        if (slot->added) {
            rc = gpio_remove_callback(p->port, &slot->cb);
            if (rc && !first) first = rc;
            if (!rc) slot->added = false;
        }
    }
    /* Leave verified enable output inactive, not floating, across USB pause. */
    if (en_configured) {
        int rc = gpio_pin_set_dt(&en, 0);
        if (rc && !first) first = rc;
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
        if (!slots[i].configured) continue;
        int rc = gpio_pin_configure(pins[i].port, pins[i].pin, GPIO_DISCONNECTED);
        if (rc && !first) first = rc;
        if (!rc) slots[i].configured = false;
    }
    return first;
}
static int start(void)
{
    int rc = validate();
    if (rc) return rc;
    /* Mark attempted configurations so cleanup also covers a partial failure. */
    en_configured = true;
    rc = gpio_pin_configure_dt(&en, GPIO_OUTPUT_INACTIVE);
    if (rc) return rc;
    for (unsigned int i = 0; i < ARRAY_SIZE(dec); ++i) {
        rc = nrf54lm20a_encoder_init(&dec[i], cfg[i]);
        if (rc) return rc;
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
        const struct gpio_dt_spec *p = &pins[i];
        struct irq_slot *slot = &slots[i];
        slot->configured = true;
        rc = gpio_pin_configure_dt(p, GPIO_INPUT);
        if (rc) return rc;
        slot->index = (uint8_t)(i / 2u);
        gpio_init_callback(&slot->cb, irq, BIT(p->pin));
        rc = gpio_add_callback(p->port, &slot->cb);
        if (rc) return rc;
        slot->added = true;
    }
    rc = gpio_pin_set_dt(&en, 1);
    if (rc) return rc;
    k_sleep(K_MSEC(5)); /* Initial settling only; not the rotation sample interval. */
    for (unsigned int i = 0; i < ARRAY_SIZE(pins); ++i) {
        slots[i].irq_on = true;
        rc = gpio_pin_interrupt_configure(pins[i].port, pins[i].pin, GPIO_INT_EDGE_BOTH);
        if (rc) return rc;
    }
    uint8_t initial[2];
    k_spinlock_key_t key = k_spin_lock(&lock);
    for (unsigned int i = 0; i < ARRAY_SIZE(dec); ++i) {
        int8_t step;
        rc = sample(i, &initial[i]);
        if (!rc) rc = nrf54lm20a_encoder_sample(&dec[i], initial[i], &step);
        if (rc) break;
        counts[i].ab = initial[i];
    }
    if (!rc) running = true;
    k_spin_unlock(&lock, key);
    if (rc) return rc;
    nrf54lm20a_usb_debug_printf("[ENCODER_INIT] ENC_EN=ACTIVE IRQ=both");
    for (unsigned int i = 0; i < ARRAY_SIZE(dec); ++i)
        nrf54lm20a_usb_debug_printf("[ENCODER_INIT] ENC%u AB=%u%u edges=%u detent=%u reverse=%u",
            i + 1u, initial[i] >> 1, initial[i] & 1u, cfg[i].edges, cfg[i].detent_ab, cfg[i].reverse);
    return 0;
}
static void fail(int rc)
{
    faulted = true;
    fault_code = rc;
    int clean = stop();
    nrf54lm20a_usb_debug_printf("[ENCODER] FAULT rc=%d cleanup=%d", rc, clean);
}
void nrf54lm20a_encoder_gpio_service(bool usb_active, int64_t now_ms)
{
    if (faulted) return;
    if (!usb_active) {
        if (running) {
            int rc = stop();
            if (rc) fail(rc);
            else nrf54lm20a_usb_debug_printf("[ENCODER] PAUSE; ENC_EN=INACTIVE");
        }
        return;
    }
    if (!running) {
        int rc = start();
        if (rc) { fail(rc); return; }
        next_budget = now_ms;
    }
    if (now_ms >= next_budget) {
        raw_budget = step_budget = LOG_BUDGET;
        next_budget = now_ms + LOG_WINDOW_MS;
    }
    /* Keep debug traffic bounded. All decoded step counts precede log limits. */
    for (unsigned int n = 0; n < 16u; ++n) {
        struct event e;
        bool log_raw, log_step;
        k_spinlock_key_t key = k_spin_lock(&lock);
        if (!used) { k_spin_unlock(&lock, key); break; }
        e = events[head];
        head = (head + 1u) % EVENT_DEPTH;
        --used;
        log_step = e.step && step_budget;
        log_raw = !e.step && raw_budget;
        if (!log_step && !log_raw) ++counts[e.idx].log_omit;
        k_spin_unlock(&lock, key);
#if NRF54LM20A_ENCODER_REMAP
        /* Dispatch before diagnostic log limiting, never from ISR. */
        if(e.step)km_lab_encoder_step(e.idx,e.step);
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        if(e.step)wireless_ble_test_event(2,(uint8_t)e.idx,(uint8_t)(e.step>0),0);
#endif
        if (log_step) {
            --step_budget;
            nrf54lm20a_usb_debug_printf("[ENCODER] ENC%u DIR=%s STEP=%s AB=%u%u->%u%u",
                e.idx + 1u, e.step > 0 ? "CW" : "CCW", e.step > 0 ? "+1" : "-1",
                e.old >> 1, e.old & 1u, e.ab >> 1, e.ab & 1u);
        } else if (log_raw) {
            --raw_budget;
            nrf54lm20a_usb_debug_printf("[ENCODER_RAW] ENC%u AB=%u%u->%u%u",
                e.idx + 1u, e.old >> 1, e.old & 1u, e.ab >> 1, e.ab & 1u);
        }
    }
}
void nrf54lm20a_encoder_gpio_status(void)
{
    struct stats snapshot[2];
    unsigned int queued;
    k_spinlock_key_t key = k_spin_lock(&lock);
    snapshot[0] = counts[0]; snapshot[1] = counts[1]; queued = used;
    k_spin_unlock(&lock, key);
    nrf54lm20a_usb_debug_printf("[ENCODER_STATUS] run=%d rc=%d q=%u", (int)running, fault_code, queued);
    for (unsigned int i = 0; i < ARRAY_SIZE(snapshot); ++i) {
        const struct stats *s = &snapshot[i];
        nrf54lm20a_usb_debug_printf("[ENCODER_STATUS] ENC%u AB=%u%u CW=%u CCW=%u EDGE=%u INVALID=%u",
            i + 1u, s->ab >> 1, s->ab & 1u, s->cw, s->ccw, s->edges, s->invalid);
        nrf54lm20a_usb_debug_printf("[ENCODER_STATUS] ENC%u IRQ=%u READ_ERR=%u Q_DROP=%u LOG_OMIT=%u",
            i + 1u, s->irq_count, s->read_err, s->queue_drop, s->log_omit);
    }
}

#include "rf_bridge.h"
#include <string.h>

void nrf54lm20a_bridge_usb_epoch(struct nrf54lm20a_bridge *b, bool online)
{
    if (b->pending) ++b->epoch_drop;
    b->pending = false;
    b->online = online;
}

void nrf54lm20a_bridge_expire(struct nrf54lm20a_bridge *b, uint32_t now_ms)
{
    if (b->pending && now_ms - b->pending_ms >= NRF54LM20A_BRIDGE_TIMEOUT_MS) {
        b->pending = false;
        ++b->expired;
    }
    if (b->link_alive && now_ms - b->last_rx_ms >= NRF54LM20A_BRIDGE_TIMEOUT_MS) {
        b->link_alive = false;
        ++b->link_timeouts;
    }
}

void nrf54lm20a_bridge_ingest(struct nrf54lm20a_bridge *b, uint8_t pipe,
                           const uint8_t *data, size_t len, uint32_t now_ms)
{
    struct nrf54lm20a_rf_frame f;
    const uint8_t release[NRF54LM20A_RF_REPORT_SIZE] = {0};
    uint16_t missing;
    nrf54lm20a_bridge_expire(b, now_ms);
    if (pipe != 0 || nrf54lm20a_rf_decode(data, len, &f)) {
        ++b->invalid;
        return;
    }
    if (memcmp(f.report, release, sizeof(release))) {
        ++b->nonzero;
        return;
    }
    enum nrf54lm20a_rf_order order = nrf54lm20a_rf_track(&b->tracker, f.seq, &missing);
    if (order == NRF54LM20A_RF_DUP) { ++b->duplicate; return; }
    if (order == NRF54LM20A_RF_OLD) { ++b->old; return; }
    ++b->accepted;
    b->missing += missing;
    b->last_rx_ms = now_ms;
    b->link_alive = true;
    if (!b->online) { ++b->offline_drop; return; }
    if (b->pending) ++b->replaced;
    b->pending_seq = f.seq;
    b->pending_ms = now_ms;
    b->pending = true;
}

void nrf54lm20a_bridge_submitted(struct nrf54lm20a_bridge *b, uint32_t now_ms)
{
    if (!b->pending) return;
    uint32_t age = now_ms - b->pending_ms;
    if (age > b->max_queue_ms) b->max_queue_ms = age;
    b->pending = false;
    ++b->submitted;
}

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static void inject(struct nrf54lm20a_bridge *b, uint16_t seq, uint32_t now)
{
    struct nrf54lm20a_rf_frame f = {.seq = seq};
    uint8_t wire[NRF54LM20A_RF_FRAME_SIZE];
    if (!nrf54lm20a_rf_encode(&f, wire))
        nrf54lm20a_bridge_ingest(b, 0, wire, sizeof(wire), now);
}

int nrf54lm20a_bridge_selftest(void)
{
    struct nrf54lm20a_bridge b = {0};
    struct nrf54lm20a_rf_frame f = {.seq = 1};
    uint8_t wire[NRF54LM20A_RF_FRAME_SIZE];
    inject(&b, 65534u, 0);
    CHECK(b.accepted == 1 && b.offline_drop == 1 && !b.pending);
    nrf54lm20a_bridge_usb_epoch(&b, true);
    inject(&b, 65535u, 10);
    CHECK(b.pending && b.pending_seq == 65535u);
    inject(&b, 0, 20);
    CHECK(b.pending_seq == 0 && b.replaced == 1);
    inject(&b, 0, 21);
    inject(&b, 65535u, 22);
    CHECK(b.duplicate == 1 && b.old == 1 && b.pending_ms == 20);
    f.report[0] = 1;
    CHECK(nrf54lm20a_rf_encode(&f, wire) == 0);
    nrf54lm20a_bridge_ingest(&b, 0, wire, sizeof(wire), 23);
    CHECK(b.nonzero == 1 && b.tracker.last == 0 && b.pending_seq == 0);
    nrf54lm20a_bridge_ingest(&b, 1, wire, sizeof(wire), 24);
    nrf54lm20a_bridge_ingest(&b, 0, wire, 31, 24);
    CHECK(b.invalid == 2);
    nrf54lm20a_bridge_submitted(&b, 25);
    CHECK(!b.pending && b.submitted == 1 && b.max_queue_ms == 5);
    nrf54lm20a_bridge_submitted(&b, 26);
    CHECK(b.submitted == 1);
    inject(&b, 3, 30);
    CHECK(b.missing == 2 && b.pending);
    nrf54lm20a_bridge_usb_epoch(&b, false);
    CHECK(!b.pending && b.epoch_drop == 1);
    inject(&b, 4, 40);
    CHECK(b.offline_drop == 2 && !b.pending);
    nrf54lm20a_bridge_usb_epoch(&b, true);
    CHECK(!b.pending);
    inject(&b, 5, 50);
    nrf54lm20a_bridge_expire(&b, 149);
    CHECK(b.pending && b.link_alive);
    nrf54lm20a_bridge_expire(&b, 150);
    CHECK(!b.pending && !b.link_alive && b.expired == 1 && b.link_timeouts == 1);
    inject(&b, 5, 151);
    CHECK(!b.pending && !b.link_alive && b.duplicate == 2);
    inject(&b, 6, 152);
    CHECK(b.pending && b.link_alive);
    nrf54lm20a_bridge_usb_epoch(&b, true);
    CHECK(!b.pending && b.epoch_drop == 2);
    CHECK(b.accepted == b.offline_drop + b.replaced + b.expired + b.epoch_drop + b.submitted);
    memset(&b, 0, sizeof(b));
    nrf54lm20a_bridge_usb_epoch(&b, true);
    inject(&b, 0, UINT32_MAX - 49u);
    nrf54lm20a_bridge_expire(&b, 49u);
    CHECK(b.pending && b.link_alive);
    nrf54lm20a_bridge_expire(&b, 50u);
    CHECK(!b.pending && !b.link_alive && b.expired == 1);
    return 0;
}

#ifndef NRF54LM20A_RF_BRIDGE_H
#define NRF54LM20A_RF_BRIDGE_H
#include "rf_frame.h"

#define NRF54LM20A_BRIDGE_TIMEOUT_MS 100u
/* Single-thread lab state. Only all-release reports are eligible.
 * Times are monotonic milliseconds modulo 2^32; session < 2^31 ms. */
struct nrf54lm20a_bridge {
    struct nrf54lm20a_rf_tracker tracker;
    uint32_t accepted, invalid, nonzero, duplicate, old, missing;
    uint32_t offline_drop, replaced, expired, epoch_drop, submitted;
    uint32_t last_rx_ms, pending_ms, max_queue_ms, link_timeouts;
    uint16_t pending_seq;
    bool online, pending, link_alive;
};
void nrf54lm20a_bridge_usb_epoch(struct nrf54lm20a_bridge *b, bool online);
void nrf54lm20a_bridge_ingest(struct nrf54lm20a_bridge *b, uint8_t pipe,
                           const uint8_t *data, size_t len, uint32_t now_ms);
void nrf54lm20a_bridge_expire(struct nrf54lm20a_bridge *b, uint32_t now_ms);
/* Call only after USB stack accepts the pending release report. */
void nrf54lm20a_bridge_submitted(struct nrf54lm20a_bridge *b, uint32_t now_ms);
int nrf54lm20a_bridge_selftest(void);
#endif

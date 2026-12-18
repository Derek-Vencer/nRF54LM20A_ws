#ifndef NRF54LM20A_MODE_MANAGER_H
#define NRF54LM20A_MODE_MANAGER_H
#include "matrix_filter.h"

#define NRF54LM20A_MODE_ACTION_TIMEOUT_MS 1000u
#define NRF54LM20A_MODE_WIRE_MAX 32u

enum nrf54lm20a_mode { NRF54LM20A_MODE_OFF, NRF54LM20A_MODE_USB, NRF54LM20A_MODE_BLE, NRF54LM20A_MODE_RF };
enum nrf54lm20a_mode_phase { NRF54LM20A_PHASE_OFF, NRF54LM20A_PHASE_STARTING,
    NRF54LM20A_PHASE_WAIT_LINK, NRF54LM20A_PHASE_INITIAL_RELEASE, NRF54LM20A_PHASE_WAIT_CLEAR,
    NRF54LM20A_PHASE_ACTIVE, NRF54LM20A_PHASE_RELEASE_OLD, NRF54LM20A_PHASE_STOPPING,
    NRF54LM20A_PHASE_FAULT };
enum nrf54lm20a_mode_op { NRF54LM20A_OP_START, NRF54LM20A_OP_SEND, NRF54LM20A_OP_STOP };

struct nrf54lm20a_mode_link {
    enum nrf54lm20a_mode mode;
    uint32_t session, epoch;
    bool ready;
};
struct nrf54lm20a_mode_action {
    enum nrf54lm20a_mode_op op;
    enum nrf54lm20a_mode mode;
    uint32_t token, session, epoch;
    uint8_t len, data[NRF54LM20A_MODE_WIRE_MAX];
};
struct nrf54lm20a_mode_manager {
    enum nrf54lm20a_mode requested, active;
    enum nrf54lm20a_mode_phase phase;
    struct nrf54lm20a_mode_action action;
    uint32_t next_token, session, epoch, issued_ms, release_skipped;
    uint16_t rf_seq;
    uint8_t last_len, last[29];
    bool pending, link_known;
    int error;
};
/* Single caller, no driver activation. Init only after all adapters and old
 * callbacks are quiesced. Tokens are unique within a bounded init session. */
void nrf54lm20a_mode_init(struct nrf54lm20a_mode_manager *m);
int nrf54lm20a_mode_request(struct nrf54lm20a_mode_manager *m, enum nrf54lm20a_mode mode);
/* Returns 1 with a new action, 0 when waiting, negative on error. Dispatch
 * each action once and copy it before returning to caller. NULL keys means
 * no trustworthy current snapshot. Link status must match START session;
 * adapter increments epoch on every connection/USB protocol reset. */
int nrf54lm20a_mode_tick(struct nrf54lm20a_mode_manager *m, struct nrf54lm20a_mode_link link,
                      const struct nrf54lm20a_key_state *keys, uint32_t now_ms,
                      struct nrf54lm20a_mode_action *out);
/* Adapter completes START after initialization, STOP only after quiescing
 * hardware and transfers, SEND after transport-specific completion. A zero
 * result is not proof of host consumption. On failure/timeout supervisor
 * must quiesce all adapters; manager refuses further actions. Time units
 * modulo 2^32 ms, ordered calls less than half range apart. */
int nrf54lm20a_mode_complete(struct nrf54lm20a_mode_manager *m, uint32_t token,
                          int status, uint32_t now_ms);
int nrf54lm20a_mode_selftest(void);
#endif

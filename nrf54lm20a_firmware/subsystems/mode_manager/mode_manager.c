#include "mode_manager.h"
#include "hid_report.h"
#include "ble_report.h"
#include "rf_frame.h"
#include <errno.h>
#include <string.h>

_Static_assert(NRF54LM20A_RF_FRAME_SIZE == NRF54LM20A_MODE_WIRE_MAX, "wire size");
_Static_assert(NRF54LM20A_RF_REPORT_SIZE == NRF54LM20A_NKRO_SIZE, "report size");

static bool valid_mode(enum nrf54lm20a_mode mode)
{
    return mode == NRF54LM20A_MODE_OFF || mode == NRF54LM20A_MODE_USB ||
           mode == NRF54LM20A_MODE_BLE || mode == NRF54LM20A_MODE_RF;
}
static bool valid_keys(const struct nrf54lm20a_key_state *keys)
{
    return keys && !(keys->bits[0] & UINT32_C(0x0f)) &&
           !(keys->bits[7] & UINT32_C(0xffffff00));
}
static bool empty_keys(const struct nrf54lm20a_key_state *keys)
{
    if (!valid_keys(keys)) return false;
    for (unsigned int i = 0; i < 8; ++i) if (keys->bits[i]) return false;
    return true;
}

void nrf54lm20a_mode_init(struct nrf54lm20a_mode_manager *m)
{
    memset(m, 0, sizeof(*m));
}
int nrf54lm20a_mode_request(struct nrf54lm20a_mode_manager *m, enum nrf54lm20a_mode mode)
{
    if (!m || !valid_mode(mode)) return -EINVAL;
    if (m->phase == NRF54LM20A_PHASE_FAULT) return -EIO;
    m->requested = mode;
    return 0;
}
static int fail(struct nrf54lm20a_mode_manager *m, int error)
{
    m->pending = false;
    m->phase = NRF54LM20A_PHASE_FAULT;
    m->error = error < 0 ? error : -EIO;
    return m->error;
}
static int issue(struct nrf54lm20a_mode_manager *m, enum nrf54lm20a_mode_op op,
                 const uint8_t *data, uint8_t len, uint32_t now,
                 struct nrf54lm20a_mode_action *out)
{
    struct nrf54lm20a_mode_action a = {0};
    if (++m->next_token == 0) ++m->next_token;
    if (op == NRF54LM20A_OP_START) m->session = m->next_token;
    a.op = op; a.mode = m->active; a.token = m->next_token;
    a.session = m->session; a.epoch = m->epoch; a.len = len;
    if (len) memcpy(a.data, data, len);
    m->action = a; m->issued_ms = now; m->pending = true;
    *out = a;
    return 1;
}
static int send_keys(struct nrf54lm20a_mode_manager *m, const struct nrf54lm20a_key_state *keys,
                     bool force, uint32_t now, struct nrf54lm20a_mode_action *out)
{
    uint8_t data[NRF54LM20A_MODE_WIRE_MAX] = {0};
    uint8_t len = m->active == NRF54LM20A_MODE_BLE ? NRF54LM20A_BLE_KBD_SIZE : NRF54LM20A_NKRO_SIZE;
    int rc = m->active == NRF54LM20A_MODE_BLE ? nrf54lm20a_ble_encode(keys, data) :
                                            nrf54lm20a_nkro_encode(keys, data);
    if (rc) return fail(m, rc);
    if (!force && len == m->last_len && !memcmp(data, m->last, len)) return 0;
    if (m->active == NRF54LM20A_MODE_RF) {
        struct nrf54lm20a_rf_frame frame = {.seq = m->rf_seq};
        memcpy(frame.report, data, sizeof(frame.report));
        rc = nrf54lm20a_rf_encode(&frame, data);
        if (rc) return fail(m, rc);
        ++m->rf_seq;
        len = NRF54LM20A_RF_FRAME_SIZE;
    }
    return issue(m, NRF54LM20A_OP_SEND, data, len, now, out);
}

int nrf54lm20a_mode_tick(struct nrf54lm20a_mode_manager *m, struct nrf54lm20a_mode_link link,
                      const struct nrf54lm20a_key_state *keys, uint32_t now_ms,
                      struct nrf54lm20a_mode_action *out)
{
    const struct nrf54lm20a_key_state empty = {0};
    if (!m || !out) return -EINVAL;
    if (m->phase == NRF54LM20A_PHASE_FAULT) return -EIO;
    if (m->pending) {
        if (now_ms - m->issued_ms >= NRF54LM20A_MODE_ACTION_TIMEOUT_MS)
            return fail(m, -ETIMEDOUT);
        return 0;
    }
    if (m->phase == NRF54LM20A_PHASE_STOPPING)
        return issue(m, NRF54LM20A_OP_STOP, NULL, 0, now_ms, out);
    if (m->phase == NRF54LM20A_PHASE_OFF) {
        if (m->requested == NRF54LM20A_MODE_OFF) return 0;
        m->active = m->requested;
        m->phase = NRF54LM20A_PHASE_STARTING;
        return issue(m, NRF54LM20A_OP_START, NULL, 0, now_ms, out);
    }
    bool ready = link.ready && link.mode == m->active && link.session == m->session;
    if (m->requested != m->active) {
        if (ready) {
            m->epoch = link.epoch;
            m->phase = NRF54LM20A_PHASE_RELEASE_OLD;
            return send_keys(m, &empty, true, now_ms, out);
        }
        ++m->release_skipped;
        m->phase = NRF54LM20A_PHASE_STOPPING;
        return issue(m, NRF54LM20A_OP_STOP, NULL, 0, now_ms, out);
    }
    if (!ready) {
        m->phase = NRF54LM20A_PHASE_WAIT_LINK;
        m->link_known = false;
        return 0;
    }
    if (!m->link_known || link.epoch != m->epoch || m->phase == NRF54LM20A_PHASE_WAIT_LINK) {
        m->link_known = true;
        m->epoch = link.epoch;
        m->phase = NRF54LM20A_PHASE_INITIAL_RELEASE;
        return send_keys(m, &empty, true, now_ms, out);
    }
    if (m->phase == NRF54LM20A_PHASE_WAIT_CLEAR) {
        if (empty_keys(keys)) m->phase = NRF54LM20A_PHASE_ACTIVE;
        return 0;
    }
    if (m->phase != NRF54LM20A_PHASE_ACTIVE) return fail(m, -EIO);
    if (!valid_keys(keys)) {
        m->phase = NRF54LM20A_PHASE_INITIAL_RELEASE;
        return send_keys(m, &empty, true, now_ms, out);
    }
    return send_keys(m, keys, false, now_ms, out);
}

int nrf54lm20a_mode_complete(struct nrf54lm20a_mode_manager *m, uint32_t token,
                          int status, uint32_t now_ms)
{
    if (!m) return -EINVAL;
    if (!m->pending || m->action.token != token) return -ESTALE;
    if (now_ms - m->issued_ms >= NRF54LM20A_MODE_ACTION_TIMEOUT_MS)
        return fail(m, -ETIMEDOUT);
    if (status) return fail(m, status);
    m->pending = false;
    switch (m->action.op) {
    case NRF54LM20A_OP_START:
        m->phase = NRF54LM20A_PHASE_WAIT_LINK;
        m->link_known = false;
        m->last_len = 0;
        m->rf_seq = 0;
        break;
    case NRF54LM20A_OP_STOP:
        m->active = NRF54LM20A_MODE_OFF;
        m->phase = NRF54LM20A_PHASE_OFF;
        m->session = 0;
        m->link_known = false;
        m->last_len = 0;
        break;
    case NRF54LM20A_OP_SEND:
        if (m->active == NRF54LM20A_MODE_RF) {
            m->last_len = NRF54LM20A_RF_REPORT_SIZE;
            memcpy(m->last, &m->action.data[3], m->last_len);
        } else {
            m->last_len = m->action.len;
            memcpy(m->last, m->action.data, m->last_len);
        }
        if (m->phase == NRF54LM20A_PHASE_RELEASE_OLD) m->phase = NRF54LM20A_PHASE_STOPPING;
        else if (m->phase == NRF54LM20A_PHASE_INITIAL_RELEASE) m->phase = NRF54LM20A_PHASE_WAIT_CLEAR;
        break;
    default:
        return fail(m, -EIO);
    }
    return 0;
}

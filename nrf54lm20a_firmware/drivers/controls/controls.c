#include "controls.h"
#include <errno.h>
#include <string.h>

int nrf54lm20a_encoder_init(struct nrf54lm20a_encoder *e, struct nrf54lm20a_encoder_config cfg)
{
    if (!e || cfg.detent_ab > 3u || (cfg.edges != 2u && cfg.edges != 4u)) return -EINVAL;
    memset(e, 0, sizeof(*e));
    e->cfg = cfg;
    e->initialized = true;
    return 0;
}
void nrf54lm20a_encoder_resync(struct nrf54lm20a_encoder *e)
{
    if (e) { e->synced = false; e->partial = 0; }
}
static bool detent(const struct nrf54lm20a_encoder *e, uint8_t ab)
{
    return ab == e->cfg.detent_ab || (e->cfg.edges == 2u && ab == (e->cfg.detent_ab ^ 3u));
}
int nrf54lm20a_encoder_sample(struct nrf54lm20a_encoder *e, uint8_t ab, int8_t *step)
{
    /* Positive convention: 00 -> 01 -> 11 -> 10 -> 00. */
    static const int8_t delta[16] = {0,1,-1,0, -1,0,0,1, 1,0,0,-1, 0,-1,1,0};
    if (!e || !e->initialized || !step || ab > 3u) return -EINVAL;
    *step = 0;
    if (!e->synced) {
        e->previous = ab;
        e->synced = detent(e, ab);
        return 0;
    }
    uint8_t old = e->previous;
    if (old == ab) return 0;
    e->previous = ab;
    if ((old ^ ab) == 3u) {
        ++e->invalid;
        e->partial = 0;
        e->synced = detent(e, ab);
        return 0;
    }
    e->partial += delta[old * 4u + ab];
    if (detent(e, ab)) {
        if (e->partial == (int)e->cfg.edges) *step = 1;
        else if (e->partial == -(int)e->cfg.edges) *step = -1;
        e->partial = 0;
        if (e->cfg.reverse) *step = -*step;
    }
    return 0;
}

static bool valid_usage(uint16_t usage)
{
    switch (usage) {
    case NRF54LM20A_MEDIA_NEXT: case NRF54LM20A_MEDIA_PREV: case NRF54LM20A_MEDIA_PLAY_PAUSE:
    case NRF54LM20A_MEDIA_MUTE: case NRF54LM20A_MEDIA_VOL_UP: case NRF54LM20A_MEDIA_VOL_DOWN:
        return true;
    default: return false;
    }
}
void nrf54lm20a_media_init(struct nrf54lm20a_media *m)
{
    memset(m, 0, sizeof(*m));
}
static void discard(struct nrf54lm20a_media *m)
{
    m->dropped += m->count; /* Includes any incomplete pulse. */
    m->head = 0; m->count = 0; m->pending = false;
    m->synced = false; m->pressed = false;
}
int nrf54lm20a_media_link(struct nrf54lm20a_media *m, bool ready, uint32_t epoch)
{
    if (!m) return -EINVAL;
    if (m->fault) return m->fault;
    if (m->ready != ready || m->epoch != epoch) {
        discard(m);
        m->ready = ready; m->epoch = epoch;
    }
    return 0;
}
int nrf54lm20a_media_enqueue(struct nrf54lm20a_media *m, uint16_t usage)
{
    if (!m || !valid_usage(usage)) return -EINVAL;
    if (m->fault) return m->fault;
    if (!m->ready || !m->synced) return -ENOTCONN;
    if (m->count == NRF54LM20A_MEDIA_CAPACITY) { ++m->dropped; return -ENOSPC; }
    m->queue[(m->head + m->count) % NRF54LM20A_MEDIA_CAPACITY] = usage;
    ++m->count;
    return 0;
}
static int fail(struct nrf54lm20a_media *m, int rc)
{
    discard(m);
    m->ready = false;
    m->fault = rc < 0 ? rc : -EIO;
    return m->fault;
}
int nrf54lm20a_media_tick(struct nrf54lm20a_media *m, uint32_t now, struct nrf54lm20a_media_action *out)
{
    if (!m || !out) return -EINVAL;
    if (m->fault) return m->fault;
    if (m->pending) {
        if (now - m->issued_ms >= NRF54LM20A_MEDIA_TIMEOUT_MS) return fail(m, -ETIMEDOUT);
        return 0;
    }
    if (!m->ready || (m->synced && !m->count)) return 0;
    if (m->next_token == UINT32_MAX) return fail(m, -EOVERFLOW);
    uint16_t usage = (!m->synced || m->pressed) ? 0 : m->queue[m->head];
    m->in_flight = (struct nrf54lm20a_media_action){++m->next_token, m->epoch, usage};
    m->pending = true; m->issued_ms = now;
    *out = m->in_flight;
    return 1;
}
int nrf54lm20a_media_complete(struct nrf54lm20a_media *m, uint32_t token, uint32_t epoch,
                           int status, uint32_t now)
{
    if (!m) return -EINVAL;
    if (!m->pending || token != m->in_flight.token || epoch != m->in_flight.epoch) return -ESTALE;
    if (now - m->issued_ms >= NRF54LM20A_MEDIA_TIMEOUT_MS) return fail(m, -ETIMEDOUT);
    if (status) return fail(m, status);
    m->pending = false;
    if (!m->synced) m->synced = true;
    else if (!m->pressed) m->pressed = true;
    else {
        m->pressed = false;
        m->head = (uint8_t)((m->head + 1u) % NRF54LM20A_MEDIA_CAPACITY);
        --m->count;
    }
    return 0;
}

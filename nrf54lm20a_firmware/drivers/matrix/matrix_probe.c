#include "matrix_probe.h"
#include <errno.h>

const uint8_t nrf54lm20a_probe_r_pins[NRF54LM20A_MATRIX_R] = {
    1, 2, 6, 4, 3, 30, 29, 5, 7, 8, 9, 28, 18, 17, 16, 15, 10
};
const uint8_t nrf54lm20a_probe_s_pins[NRF54LM20A_MATRIX_S] = {1, 2, 3, 4, 5, 6, 7, 8};
#define NO_SELECTION NRF54LM20A_MATRIX_S

bool nrf54lm20a_probe_idle_ok(uint32_t r, uint32_t s, bool full_r)
{
    uint32_t mask = nrf54lm20a_probe_r_mask(full_r);
    return (r & mask) == mask &&
           (s & NRF54LM20A_PROBE_S_MASK) == NRF54LM20A_PROBE_S_MASK;
}
static int sample(struct nrf54lm20a_probe *p)
{
    return p->io->read_ports(p->ctx, &p->last_r, &p->last_s);
}
static int idle(void *ctx)
{
    struct nrf54lm20a_probe *p = ctx;
    p->selected = NO_SELECTION;
    int rc = p->io->set_low(p->ctx, 0);
    if (rc) return rc;
    p->io->wait_us(p->ctx, NRF54LM20A_PROBE_SETTLE_US);
    rc = sample(p);
    if (rc) return rc;
    return nrf54lm20a_probe_idle_ok(p->last_r, p->last_s, p->full_r) ? 0 : -EIO;
}
static int select_s(void *ctx, enum nrf54lm20a_matrix_axis axis, unsigned int s)
{
    struct nrf54lm20a_probe *p = ctx;
    if (axis != NRF54LM20A_STROBE_S || s >= NRF54LM20A_MATRIX_S || p->selected != NO_SELECTION)
        return -EINVAL;
    int rc = p->io->set_low(p->ctx, UINT32_C(1) << nrf54lm20a_probe_s_pins[s]);
    if (!rc) p->selected = s;
    return rc;
}
static int settle(void *ctx)
{
    struct nrf54lm20a_probe *p = ctx;
    p->io->wait_us(p->ctx, NRF54LM20A_PROBE_SETTLE_US);
    return 0;
}
static int read_r(void *ctx, uint32_t *pressed)
{
    struct nrf54lm20a_probe *p = ctx;
    if (p->selected >= NRF54LM20A_MATRIX_S) return -EINVAL;
    int rc = sample(p);
    if (rc) return rc;
    uint32_t expected = NRF54LM20A_PROBE_S_MASK & ~(UINT32_C(1) << nrf54lm20a_probe_s_pins[p->selected]);
    if ((p->last_s & NRF54LM20A_PROBE_S_MASK) != expected) return -EIO;
    uint32_t bits = 0;
    for (unsigned int r = p->full_r ? 0u : 2u; r < NRF54LM20A_MATRIX_R; ++r)
        if (!(p->last_r & (UINT32_C(1) << nrf54lm20a_probe_r_pins[r]))) bits |= UINT32_C(1) << r;
    *pressed = bits;
    return 0;
}
int nrf54lm20a_probe_scan(struct nrf54lm20a_probe *p, struct nrf54lm20a_matrix_frame *out)
{
    static const struct nrf54lm20a_matrix_io ops = {idle, select_s, settle, read_r};
    if (!p || !p->io || !p->io->set_low || !p->io->read_ports || !p->io->wait_us || !out) return -EINVAL;
    return nrf54lm20a_matrix_scan(&ops, p, NRF54LM20A_STROBE_S, out);
}

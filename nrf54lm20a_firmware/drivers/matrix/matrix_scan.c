#include "matrix_scan.h"
#include <errno.h>
#include <stddef.h>

int nrf54lm20a_matrix_scan(const struct nrf54lm20a_matrix_io *io, void *ctx,
                        enum nrf54lm20a_matrix_axis axis,
                        struct nrf54lm20a_matrix_frame *out)
{
    struct nrf54lm20a_matrix_frame next = {0};
    unsigned int count;
    uint32_t mask;
    int rc;

    if (!io || !io->idle || !io->select || !io->settle || !io->read || !out ||
        (axis != NRF54LM20A_STROBE_S && axis != NRF54LM20A_STROBE_R)) {
        return -EINVAL;
    }
    count = (axis == NRF54LM20A_STROBE_S) ? NRF54LM20A_MATRIX_S : NRF54LM20A_MATRIX_R;
    mask = (axis == NRF54LM20A_STROBE_S) ? NRF54LM20A_MATRIX_R_MASK : NRF54LM20A_MATRIX_S_MASK;
    rc = io->idle(ctx);
    if (rc != 0) goto fail;

    for (unsigned int i = 0; i < count; ++i) {
        uint32_t sample = 0;
        rc = io->select(ctx, axis, i);
        if (rc != 0) goto fail;
        rc = io->settle(ctx);
        if (rc != 0) goto fail;
        rc = io->read(ctx, &sample);
        if (rc != 0) goto fail;
        if ((sample & ~mask) != 0u) { rc = -ERANGE; goto fail; }
        rc = io->idle(ctx);
        if (rc != 0) goto fail;
        if (axis == NRF54LM20A_STROBE_S) {
            next.s[i] = sample;
        } else {
            for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
                if (sample & (UINT32_C(1) << s)) next.s[s] |= UINT32_C(1) << i;
            }
        }
    }
    *out = next;
    return 0;

fail:
    /* Keep the original failure. An unsuccessful idle is not proof of
     * physical safety; a hardware backend must handle that separately. */
    (void)io->idle(ctx);
    return rc;
}

int nrf54lm20a_matrix_diff(const struct nrf54lm20a_matrix_frame *old_frame,
                        const struct nrf54lm20a_matrix_frame *new_frame,
                        nrf54lm20a_matrix_edge_fn emit, void *ctx)
{
    int count = 0;
    if (!old_frame || !new_frame) return -EINVAL;
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
        if (((old_frame->s[s] | new_frame->s[s]) & ~NRF54LM20A_MATRIX_R_MASK) != 0u)
            return -ERANGE;
    }
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
        uint32_t changed = old_frame->s[s] ^ new_frame->s[s];
        for (unsigned int r = 0; r < NRF54LM20A_MATRIX_R; ++r) {
            uint32_t bit = UINT32_C(1) << r;
            if (changed & bit) {
                if (emit) emit(ctx, r, s, (new_frame->s[s] & bit) != 0u);
                ++count;
            }
        }
    }
    return count;
}

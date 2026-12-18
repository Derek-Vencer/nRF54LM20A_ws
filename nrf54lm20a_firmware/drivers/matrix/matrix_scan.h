#ifndef NRF54LM20A_MATRIX_SCAN_H
#define NRF54LM20A_MATRIX_SCAN_H

#include <stdbool.h>
#include <stdint.h>

#define NRF54LM20A_MATRIX_R 17u
#define NRF54LM20A_MATRIX_S 8u
#define NRF54LM20A_MATRIX_R_MASK ((UINT32_C(1) << NRF54LM20A_MATRIX_R) - UINT32_C(1))
#define NRF54LM20A_MATRIX_S_MASK ((UINT32_C(1) << NRF54LM20A_MATRIX_S) - UINT32_C(1))

/* Canonical frame: bit r in s[s] is the logical state of Rr/Ss. */
struct nrf54lm20a_matrix_frame { uint32_t s[NRF54LM20A_MATRIX_S]; };
enum nrf54lm20a_matrix_axis { NRF54LM20A_STROBE_S = 0, NRF54LM20A_STROBE_R = 1 };

/* Synchronous backend. idle() must release all strobes; select() selects
 * exactly one. read() returns normalized pressed bits, not raw voltages.
 * Each callback returns zero on success or a negative errno on failure.
 * Backend owns electrical polarity, GPIO mode, and settling time. */
struct nrf54lm20a_matrix_io {
    int (*idle)(void *ctx);
    int (*select)(void *ctx, enum nrf54lm20a_matrix_axis axis, unsigned int index);
    int (*settle)(void *ctx);
    int (*read)(void *ctx, uint32_t *pressed);
};

/* Publish a frame only after a complete successful scan and final idle.
 * Attempt to return to idle on callback or sample failure. */
int nrf54lm20a_matrix_scan(const struct nrf54lm20a_matrix_io *io, void *ctx,
                        enum nrf54lm20a_matrix_axis axis,
                        struct nrf54lm20a_matrix_frame *out);

typedef void (*nrf54lm20a_matrix_edge_fn)(void *ctx, unsigned int r,
                                       unsigned int s, bool pressed);
/* Raw edges in S-major, R-minor order, without debounce or HID mapping. */
int nrf54lm20a_matrix_diff(const struct nrf54lm20a_matrix_frame *old_frame,
                        const struct nrf54lm20a_matrix_frame *new_frame,
                        nrf54lm20a_matrix_edge_fn emit, void *ctx);

#endif

#ifndef NRF54LM20A_MATRIX_PROBE_H
#define NRF54LM20A_MATRIX_PROBE_H
#include "matrix_scan.h"

/* Bench mapping, not a production keymap. Full R scan is opt-in only. */
#define NRF54LM20A_PROBE_R_MASK UINT32_C(0x700787f8)
#define NRF54LM20A_PROBE_S_MASK UINT32_C(0x000001fe)
#define NRF54LM20A_PROBE_LOGICAL_R_MASK UINT32_C(0x0001fffc)
#define NRF54LM20A_PROBE_FULL_R_MASK UINT32_C(0x700787fe)
#define NRF54LM20A_PROBE_FULL_LOGICAL_R_MASK UINT32_C(0x0001ffff)
#define NRF54LM20A_PROBE_SETTLE_US 50u
extern const uint8_t nrf54lm20a_probe_r_pins[NRF54LM20A_MATRIX_R];
extern const uint8_t nrf54lm20a_probe_s_pins[NRF54LM20A_MATRIX_S];

/* All callbacks synchronous. set_low(0) releases all S outputs; a nonzero
 * mask sinks exactly one S pin, never drives high. Other pins untouched.
 * read_ports returns raw P1/P2 input registers. No callbacks from ISRs. */
struct nrf54lm20a_probe_io {
    int (*set_low)(void *ctx, uint32_t mask);
    int (*read_ports)(void *ctx, uint32_t *r, uint32_t *s);
    void (*wait_us)(void *ctx, uint32_t us);
};
struct nrf54lm20a_probe {
    const struct nrf54lm20a_probe_io *io;
    void *ctx;
    uint32_t last_r, last_s;
    unsigned int selected;
    bool full_r; /* Set only after NFC pad ownership is verified. */
};
static inline uint32_t nrf54lm20a_probe_r_mask(bool full_r)
{
    return full_r ? NRF54LM20A_PROBE_FULL_R_MASK : NRF54LM20A_PROBE_R_MASK;
}
bool nrf54lm20a_probe_idle_ok(uint32_t r, uint32_t s, bool full_r);
/* No valid frame on error. Always attempts to release S outputs on I/O
 * failure. Caller must stop/disconnect GPIO on fault or test completion. */
int nrf54lm20a_probe_scan(struct nrf54lm20a_probe *p, struct nrf54lm20a_matrix_frame *out);
int nrf54lm20a_probe_selftest(void);
#endif

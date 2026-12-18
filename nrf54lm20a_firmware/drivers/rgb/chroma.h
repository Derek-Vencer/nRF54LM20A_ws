#ifndef NRF54LM20A_CHROMA_H
#define NRF54LM20A_CHROMA_H
#include "rgb_core.h"
#include <stdbool.h>

#define NRF54LM20A_CHROMA_LAB_GCC_MAX 8u
#define NRF54LM20A_CHROMA_ROW_BYTES 18u
#define NRF54LM20A_CHROMA_RESET_WAIT_MS 5u

enum nrf54lm20a_chroma_model { NRF54LM20A_CHROMA_216, NRF54LM20A_CHROMA_108 };
struct nrf54lm20a_chroma_bank { enum nrf54lm20a_chroma_model model; uint8_t addr7; };
extern const struct nrf54lm20a_chroma_bank nrf54lm20a_chroma_banks[NRF54LM20A_RGB_BANKS];
struct nrf54lm20a_chroma_bus {
    void *ctx;
    /* Synchronous, one I2C transaction: register address followed by data.
     * Return 0 only on successful transfer; addr is unshifted 7-bit. */
    int (*write)(void *ctx, uint8_t addr, const uint8_t *bytes, size_t len);
    int (*read)(void *ctx, uint8_t addr, uint8_t reg, uint8_t *value);
    void (*delay_ms)(void *ctx, uint32_t ms);
};
struct nrf54lm20a_chroma_row {
    uint8_t page, reg, len, data[NRF54LM20A_CHROMA_ROW_BYTES];
};
struct nrf54lm20a_chroma_device {
    struct nrf54lm20a_chroma_bus bus;
    struct nrf54lm20a_chroma_bank bank;
    uint8_t committed[216];
    bool started, fault;
};
/* Input levels are SW-major, CS-minor, as returned by nrf54lm20a_rgb_bank.
 * CS is 1..18. The output is a single contiguous register span. */
int nrf54lm20a_chroma_pack_row(enum nrf54lm20a_chroma_model model, const uint8_t *levels,
                            size_t len, unsigned int cs, struct nrf54lm20a_chroma_row *out);
/* Single owner; serialize entire calls across the shared bus. Initially zero
 * the device struct. External supervisor must verify supplies and SDB high,
 * reset/settling and a current-limited lab setup before using a real bus.
 * Only 8-bit PWM mode and low lab GCC are supported. */
int nrf54lm20a_chroma_start(struct nrf54lm20a_chroma_device *d, const struct nrf54lm20a_chroma_bus *bus,
                         struct nrf54lm20a_chroma_bank bank, uint8_t gcc);
int nrf54lm20a_chroma_apply(struct nrf54lm20a_chroma_device *d, const uint8_t *levels, size_t len);
/* Best-effort blank; a bus error requires external SDB shutdown. Do not
 * reinitialize a faulted device until supervisor has made hardware safe. */
int nrf54lm20a_chroma_stop(struct nrf54lm20a_chroma_device *d);
int nrf54lm20a_chroma_selftest(void);
#endif

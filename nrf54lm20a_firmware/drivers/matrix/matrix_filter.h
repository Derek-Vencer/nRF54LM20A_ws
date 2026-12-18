#ifndef NRF54LM20A_MATRIX_FILTER_H
#define NRF54LM20A_MATRIX_FILTER_H
#include "matrix_scan.h"

/* Timestamp units: microseconds, modulo 2^32. Single caller only. */
struct nrf54lm20a_debounce_config {
    uint32_t press_us, release_us, max_gap_us;
};
struct nrf54lm20a_debounce {
    struct nrf54lm20a_debounce_config cfg;
    struct nrf54lm20a_matrix_frame stable, candidate;
    uint32_t since[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R];
    uint32_t last_us;
    bool started, initialized;
};
/* All keys initially released. Reinitialize after an ambiguous time gap. */
int nrf54lm20a_debounce_init(struct nrf54lm20a_debounce *d, struct nrf54lm20a_debounce_config cfg);
/* Only submit successful complete scans. Returns committed edge count or
 * negative errno. Invalid input leaves state unchanged. A gap exceeding
 * max_gap_us restarts pending candidates, not the committed state. */
int nrf54lm20a_debounce_update(struct nrf54lm20a_debounce *d,
                            const struct nrf54lm20a_matrix_frame *raw, uint32_t now_us);

/* Logical Keyboard/Keypad usage IDs (page 0x07); 0 means unassigned.
 * Numeric range check is not a full USB usage-table validity check. */
struct nrf54lm20a_keymap { uint8_t usage[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R]; };
struct nrf54lm20a_key_state { uint32_t bits[8]; };
int nrf54lm20a_keymap_apply(const struct nrf54lm20a_keymap *map,
                         const struct nrf54lm20a_matrix_frame *stable,
                         struct nrf54lm20a_key_state *out);
bool nrf54lm20a_key_pressed(const struct nrf54lm20a_key_state *state, uint8_t usage);
int nrf54lm20a_filter_selftest(void);
#endif

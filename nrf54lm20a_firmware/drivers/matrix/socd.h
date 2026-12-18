#ifndef NRF54LM20A_SOCD_H
#define NRF54LM20A_SOCD_H
#include "matrix_scan.h"
#define KM_SOCD_GROUPS 120u
#define KM_SOCD_BYTES 9u
#define KM_SOCD_TABLE_SIZE (KM_SOCD_GROUPS*KM_SOCD_BYTES)
#define KM_SOCD_LAST 0u
#define KM_SOCD_PRIMARY 1u
#define KM_SOCD_SECONDARY 2u
#define KM_SOCD_NEUTRAL 3u
#define KM_SOCD_DISABLE 4u
#define KM_SOCD_ALL 255u
/* Wire group: A(profile 1..3, effective layer, R, S), B(same), mode.
 * Clear is eight zero bytes followed by mode 4. Runtime is never stored. */
struct km_socd {
    uint8_t groups[KM_SOCD_GROUPS][KM_SOCD_BYTES];
    uint8_t context[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R];
    uint64_t order[NRF54LM20A_MATRIX_S][NRF54LM20A_MATRIX_R], epoch;
    uint32_t revision;
};
struct km_state;
void km_socd_init(struct km_socd *s);
void km_socd_reset(struct km_socd *s);
bool km_socd_table_valid(const uint8_t *data);
bool km_socd_present(const struct km_socd *s);
int km_socd_set(struct km_state *k,unsigned int group,const uint8_t data[KM_SOCD_BYTES]);
int km_socd_clear(struct km_state *k,unsigned int group);
void km_socd_latch(struct km_state *k,unsigned int r,unsigned int s);
/* Bits 0/1: eligible held A/B; 2/3: permitted A/B after arbitration. */
uint8_t km_socd_state(const struct km_state *k,unsigned int group);
void km_socd_filter(const struct km_state *k,struct nrf54lm20a_matrix_frame *suppressed);
#endif

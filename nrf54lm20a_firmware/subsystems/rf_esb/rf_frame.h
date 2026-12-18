#ifndef NRF54LM20A_RF_FRAME_H
#define NRF54LM20A_RF_FRAME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NRF54LM20A_RF_FRAME_SIZE 32u
#define NRF54LM20A_RF_REPORT_SIZE 29u
#define NRF54LM20A_RF_TAG 0xc1u

/* v1 lab wire format: tag, LE16 sequence, 29-byte NKRO report.
 * No authentication or replay protection; not a production protocol. */
struct nrf54lm20a_rf_frame {
    uint16_t seq;
    uint8_t report[NRF54LM20A_RF_REPORT_SIZE];
};
int nrf54lm20a_rf_encode(const struct nrf54lm20a_rf_frame *frame,
                      uint8_t out[NRF54LM20A_RF_FRAME_SIZE]);
int nrf54lm20a_rf_decode(const uint8_t *data, size_t len,
                      struct nrf54lm20a_rf_frame *out);

enum nrf54lm20a_rf_order { NRF54LM20A_RF_FIRST, NRF54LM20A_RF_NEXT,
                        NRF54LM20A_RF_GAP, NRF54LM20A_RF_DUP, NRF54LM20A_RF_OLD };
struct nrf54lm20a_rf_tracker {
    bool valid;
    uint16_t last;
};
/* Single sender/session only; initialize to zero at session start.
 * Half-range ordering is ambiguous for jumps >= 32768. Missing is an
 * estimate of skipped application sequences, not a measured air PER. */
enum nrf54lm20a_rf_order nrf54lm20a_rf_track(struct nrf54lm20a_rf_tracker *tracker,
                                       uint16_t seq, uint16_t *missing);
int nrf54lm20a_rf_selftest(void);
#endif

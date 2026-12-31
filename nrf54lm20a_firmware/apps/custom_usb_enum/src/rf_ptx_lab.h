#ifndef NRF54LM20A_RF_PTX_LAB_H
#define NRF54LM20A_RF_PTX_LAB_H
#include <stdbool.h>
#include <stdint.h>
void rf_ptx_link(bool allowed);
int rf_ptx_api(const uint8_t q[32], uint8_t out[32]);
#endif

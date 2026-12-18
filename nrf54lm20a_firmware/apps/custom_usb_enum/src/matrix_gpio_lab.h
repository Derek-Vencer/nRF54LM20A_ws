#ifndef NRF54LM20A_MATRIX_GPIO_LAB_H
#define NRF54LM20A_MATRIX_GPIO_LAB_H
#include <stdbool.h>
#include <stdint.h>
/* Main-loop owner only. Explicitly enabled lab, not keyboard HID input.
 * Stop/disconnect all owned pins when USB is not active. */
void nrf54lm20a_matrix_gpio_service(bool usb_active, int64_t now_ms);
void nrf54lm20a_matrix_gpio_status(void);
#endif

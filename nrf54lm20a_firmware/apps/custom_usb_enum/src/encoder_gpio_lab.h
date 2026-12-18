#ifndef NRF54LM20A_ENCODER_GPIO_LAB_H
#define NRF54LM20A_ENCODER_GPIO_LAB_H
#include <stdbool.h>
#include <stdint.h>
void nrf54lm20a_encoder_gpio_service(bool usb_active, int64_t now_ms);
void nrf54lm20a_encoder_gpio_status(void);
#endif

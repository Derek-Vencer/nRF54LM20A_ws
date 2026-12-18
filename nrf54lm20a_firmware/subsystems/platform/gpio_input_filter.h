#ifndef NRF54LM20A_GPIO_INPUT_FILTER_H
#define NRF54LM20A_GPIO_INPUT_FILTER_H
#include <stdint.h>
#include <stdbool.h>
#define GPIO_INPUT_COUNT 8u
#define GPIO_INPUT_MASK 0xffu
#define GPIO_INPUT_TICKS 3u
struct gpio_input_filter {
    uint8_t valid, stable, candidate;
    uint8_t count[GPIO_INPUT_COUNT];
};
/* Each invocation is one equally spaced sample, validity per bit. Returns
 * true if stable validity or level changed; errors invalidate immediately. */
bool gpio_input_filter_step(struct gpio_input_filter *f, uint8_t raw, uint8_t valid);
int gpio_input_filter_selftest(void);
#endif

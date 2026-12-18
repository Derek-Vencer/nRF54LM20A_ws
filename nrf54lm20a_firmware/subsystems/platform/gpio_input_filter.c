#include "gpio_input_filter.h"
bool gpio_input_filter_step(struct gpio_input_filter *f, uint8_t raw, uint8_t valid)
{
    uint8_t old_valid = f->valid, old_stable = f->stable;
    for (unsigned int i = 0; i < GPIO_INPUT_COUNT; ++i) {
        uint8_t bit = (uint8_t)(1u << i);
        if (!(valid & bit)) {
            f->valid &= (uint8_t)~bit;
            f->stable &= (uint8_t)~bit;
            f->count[i] = 0;
            continue;
        }
        if (!f->count[i] || ((f->candidate ^ raw) & bit)) {
            f->candidate = (uint8_t)((f->candidate & ~bit) | (raw & bit));
            f->count[i] = 1;
        } else if (f->count[i] < GPIO_INPUT_TICKS) {
            ++f->count[i];
        }
        if (f->count[i] == GPIO_INPUT_TICKS) {
            f->stable = (uint8_t)((f->stable & ~bit) | (raw & bit));
            f->valid |= bit;
        }
    }
    return old_valid != f->valid || old_stable != f->stable;
}
#define CHECK(c) do { if (!(c)) return __LINE__; } while (0)
int gpio_input_filter_selftest(void)
{
    struct gpio_input_filter f = {0};
    CHECK(!gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(!gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(f.valid == 0xff && f.stable == 0xa5);
    CHECK(!gpio_input_filter_step(&f, 0xa4, 0xff));
    CHECK(!gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(!gpio_input_filter_step(&f, 0xa4, 0xff));
    CHECK(!gpio_input_filter_step(&f, 0xa4, 0xff));
    CHECK(gpio_input_filter_step(&f, 0xa4, 0xff));
    CHECK(f.stable == 0xa4);
    CHECK(gpio_input_filter_step(&f, 0xa5, 0xfe));
    CHECK(f.valid == 0xfe);
    CHECK(!gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(!gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(gpio_input_filter_step(&f, 0xa5, 0xff));
    CHECK(f.valid == 0xff && f.stable == 0xa5);
    CHECK(gpio_input_filter_step(&f, 0, 0));
    CHECK(!f.valid && !f.stable);
    return 0;
}

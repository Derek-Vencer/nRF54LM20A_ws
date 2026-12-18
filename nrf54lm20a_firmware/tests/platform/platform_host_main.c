#include <stdio.h>
#include "platform_policy.h"
#include "gpio_input_filter.h"
int main(void)
{
    int rc = nrf54lm20a_platform_selftest();
    if (rc) { printf("PLATFORM_SELFTEST FAIL line=%d\n", rc); return 1; }
    puts("PLATFORM_SELFTEST PASS");
    rc = gpio_input_filter_selftest();
    if (rc) { printf("GPIO_INPUT_SELFTEST FAIL line=%d\n", rc); return 1; }
    puts("GPIO_INPUT_SELFTEST PASS");
    return 0;
}

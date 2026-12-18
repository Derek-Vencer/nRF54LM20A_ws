#include <stdio.h>
#include "platform_policy.h"
int main(void)
{
    int rc = nrf54lm20a_platform_selftest();
    if (rc) { printf("PLATFORM_SELFTEST FAIL line=%d\n", rc); return 1; }
    puts("PLATFORM_SELFTEST PASS");
    return 0;
}
/* Compile-only bring-up diagnostics. No product GPIO activation. */
#include <zephyr/kernel.h>
#include "bringup.h"
#include <zephyr/sys/printk.h>
#include "rf_bridge.h"

int main(void)
{
    nrf54lm20a_bringup_report("dongle");
    int rc = nrf54lm20a_bridge_selftest();
    if (rc) { printk("[BRIDGE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[BRIDGE_SELFTEST] PASS (release-only queue)\n");
    while (1) {
        k_sleep(K_SECONDS(5));
        nrf54lm20a_bringup_heartbeat("dongle");
    }
    return 0;
}

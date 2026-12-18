/* Compile-only bring-up and simulated matrix diagnostics. */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "bringup.h"
#include "matrix_selftest.h"
#include "matrix_filter.h"
#include "hid_report.h"
#include "ble_report.h"
#include "rf_frame.h"
#include "mode_manager.h"
#include "rgb_core.h"
#include "chroma.h"
#include "lcd_sync.h"
#include "controls.h"
#include "power_policy.h"
#include "dfu_policy.h"

int main(void)
{
    nrf54lm20a_bringup_report("keyboard");
    printk("[MATRIX_SELFTEST] start: simulated I/O only\n");
    int rc = nrf54lm20a_matrix_selftest();
    if (rc != 0) {
        printk("[MATRIX_SELFTEST] FAIL line=%d; stop application\n", rc);
        return 1;
    }
    printk("[MATRIX_SELFTEST] PASS (simulated I/O only)\n");
    rc = nrf54lm20a_filter_selftest();
    if (rc != 0) {
        printk("[FILTER_SELFTEST] FAIL line=%d; stop application\n", rc);
        return 1;
    }
    printk("[FILTER_SELFTEST] PASS (synthetic input only)\n");
    rc = nrf54lm20a_hid_selftest();
    if (rc != 0) {
        printk("[HID_SELFTEST] FAIL line=%d; stop application\n", rc);
        return 1;
    }
    printk("[HID_SELFTEST] PASS (report encoding only)\n");
    rc = nrf54lm20a_ble_selftest();
    if (rc) { printk("[BLE_REPORT_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[BLE_REPORT_SELFTEST] PASS (encoding only)\n");
    rc = nrf54lm20a_rf_selftest();
    if (rc) { printk("[RF_FRAME_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[RF_FRAME_SELFTEST] PASS (codec and sequence only)\n");
    rc = nrf54lm20a_mode_selftest();
    if (rc) { printk("[MODE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[MODE_SELFTEST] PASS (simulated transport actions only)\n");
    rc = nrf54lm20a_rgb_selftest();
    if (rc) { printk("[RGB_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[RGB_SELFTEST] PASS (logical channel mapping only)\n");
    rc = nrf54lm20a_chroma_selftest();
    if (rc) { printk("[CHROMA_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[CHROMA_SELFTEST] PASS (mock register bus only)\n");
    rc = nrf54lm20a_lcd_selftest();
    if (rc) { printk("[LCD_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[LCD_SELFTEST] PASS (semantic status sync only)\n");
    rc = nrf54lm20a_controls_selftest();
    if (rc) { printk("[CONTROLS_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[CONTROLS_SELFTEST] PASS (synthetic encoder and media actions only)\n");
    rc = nrf54lm20a_power_selftest();
    if (rc) { printk("[POWER_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[POWER_SELFTEST] PASS (synthetic policy only)\n");
    rc = nrf54lm20a_dfu_selftest();
    if (rc) { printk("[DFU_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[DFU_SELFTEST] PASS (simulated policy only)\n");
    while (1) {
        k_sleep(K_SECONDS(5));
        nrf54lm20a_bringup_heartbeat("keyboard");
    }
    return 0;
}

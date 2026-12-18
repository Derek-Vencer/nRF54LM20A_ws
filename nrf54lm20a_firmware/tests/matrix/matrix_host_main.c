#include "matrix_selftest.h"
#include "matrix_filter.h"
#include "hid_report.h"
#include "ble_report.h"
#include "rf_frame.h"
#include "rf_bridge.h"
#include "mode_manager.h"
#include "rgb_core.h"
#include "chroma.h"
#include "lcd_sync.h"
#include "controls.h"
#include "power_policy.h"
#include "dfu_policy.h"
#include "matrix_probe.h"
#include <stdio.h>
int main(void)
{
    int rc = nrf54lm20a_matrix_selftest();
    if (rc) { fprintf(stderr, "[MATRIX_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[MATRIX_SELFTEST] PASS (simulated I/O only)");
    rc = nrf54lm20a_filter_selftest();
    if (rc) { fprintf(stderr, "[FILTER_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[FILTER_SELFTEST] PASS (synthetic input only)");
    rc = nrf54lm20a_hid_selftest();
    if (rc) { fprintf(stderr, "[HID_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[HID_SELFTEST] PASS (report encoding only)");
    rc = nrf54lm20a_ble_selftest();
    if (rc) { fprintf(stderr, "[BLE_REPORT_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[BLE_REPORT_SELFTEST] PASS (encoding only)");
    rc = nrf54lm20a_rf_selftest();
    if (rc) { fprintf(stderr, "[RF_FRAME_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[RF_FRAME_SELFTEST] PASS (codec and sequence only)");
    rc = nrf54lm20a_bridge_selftest();
    if (rc) { fprintf(stderr, "[BRIDGE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[BRIDGE_SELFTEST] PASS (release-only queue)");
    rc = nrf54lm20a_mode_selftest();
    if (rc) { fprintf(stderr, "[MODE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[MODE_SELFTEST] PASS (simulated transport actions only)");
    rc = nrf54lm20a_rgb_selftest();
    if (rc) { fprintf(stderr, "[RGB_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[RGB_SELFTEST] PASS (logical channel mapping only)");
    rc = nrf54lm20a_chroma_selftest();
    if (rc) { fprintf(stderr, "[CHROMA_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[CHROMA_SELFTEST] PASS (mock register bus only)");
    rc = nrf54lm20a_lcd_selftest();
    if (rc) { fprintf(stderr, "[LCD_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[LCD_SELFTEST] PASS (semantic status sync only)");
    rc = nrf54lm20a_controls_selftest();
    if (rc) { fprintf(stderr, "[CONTROLS_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[CONTROLS_SELFTEST] PASS (synthetic encoder and media actions only)");
    rc = nrf54lm20a_power_selftest();
    if (rc) { fprintf(stderr, "[POWER_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[POWER_SELFTEST] PASS (synthetic policy only)");
    rc = nrf54lm20a_dfu_selftest();
    if (rc) { fprintf(stderr, "[DFU_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[DFU_SELFTEST] PASS (simulated policy only)");
    rc = nrf54lm20a_probe_selftest();
    if (rc) { fprintf(stderr, "[MATRIX_PROBE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    puts("[MATRIX_PROBE_SELFTEST] PASS (mock GPIO ports only)");
    return 0;
}

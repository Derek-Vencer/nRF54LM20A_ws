/* Read-only diagnostics; not a production hardware driver. */
#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <hal/nrf_ficr.h>
#include "bringup.h"

#if defined(CONFIG_BOARD_NRF54LM20A_KBD)
BUILD_ASSERT(IS_ENABLED(CONFIG_RTT_CONSOLE), "Custom board requires RTT");
BUILD_ASSERT(!IS_ENABLED(CONFIG_UART_CONSOLE), "Custom UART is unreviewed");
BUILD_ASSERT(!IS_ENABLED(CONFIG_GPIO), "Product GPIO must remain disabled");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(usbhs)), "USB not qualified");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(radio)), "RF not qualified");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio0)), "GPIO0 not qualified");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio1)), "GPIO1 not qualified");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio2)), "GPIO2 not qualified");
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio3)), "GPIO3 not qualified");

struct review_pin {
    uint8_t port;
    uint8_t pin;
};

/* From GPIO_REVIEW.md only. Not a pinmux or scan configuration. */
static const struct review_pin r_pins[] = {
    {1, 1}, {1, 2}, {1, 6}, {1, 4}, {1, 3}, {1, 30}, {1, 29},
    {1, 5}, {1, 7}, {1, 8}, {1, 9}, {1, 28}, {1, 18}, {1, 17},
    {1, 16}, {1, 15}, {1, 10}
};
static const struct review_pin s_pins[] = {
    {2, 1}, {2, 2}, {2, 3}, {2, 4}, {2, 5}, {2, 6}, {2, 7}, {2, 8}
};
BUILD_ASSERT(ARRAY_SIZE(r_pins) == 17, "R net count");
BUILD_ASSERT(ARRAY_SIZE(s_pins) == 8, "S net count");
#endif

static void report_chip(void)
{
#if defined(NRF_FICR) && defined(FICR_INFO_PART_PART_Msk) && defined(FICR_INFO_VARIANT_VARIANT_Msk)
    const uint32_t part = NRF_FICR->INFO.PART;
    const uint32_t variant = NRF_FICR->INFO.VARIANT;
    char ascii[5] = {0};

    for (unsigned int i = 0; i < 4; ++i) {
        unsigned int ch = (variant >> (24u - 8u * i)) & 0xffu;
        ascii[i] = (ch >= 32u && ch <= 126u) ? (char)ch : '?';
    }
    printk("[CHIP] FICR PART=0x%08x VARIANT=0x%08x ASCII=%s\n",
           (unsigned int)part, (unsigned int)variant, ascii);
#if defined(FICR_INFO_PACKAGE_PACKAGE_Msk)
    printk("[CHIP] FICR PACKAGE=0x%08x\n", (unsigned int)NRF_FICR->INFO.PACKAGE);
#endif
    printk("[CHIP] expected nRF54LM20A part match=%s; silicon qualification pending\n",
           part == 0x054BC20Au ? "yes" : "no");
#else
    printk("[CHIP] FICR part/variant access unavailable in this build\n");
#endif
}

static void report_reset(void)
{
#if defined(CONFIG_HWINFO_NRF)
    uint32_t cause = 0;
    uint32_t supported = 0;
    int rc = hwinfo_get_reset_cause(&cause);
    int supported_rc = hwinfo_get_supported_reset_cause(&supported);

    if (supported_rc == 0) {
        printk("[RESET] supported=0x%08x\n", (unsigned int)supported);
    } else {
        printk("[RESET] supported mask unavailable rc=%d\n", supported_rc);
    }
    if (rc != 0) {
        printk("[RESET] read failed rc=%d\n", rc);
        return;
    }
    printk("[RESET] flags=0x%08x (Zephyr mask; may be cumulative)\n",
           (unsigned int)cause);
    if (cause == 0) {
        printk("[RESET] no mapped flags; not proof of POR\n");
    }
    if (cause & RESET_PIN) printk("[RESET] PIN\n");
    if (cause & RESET_SOFTWARE) printk("[RESET] SOFTWARE\n");
    if (cause & RESET_WATCHDOG) printk("[RESET] WATCHDOG\n");
    if (cause & RESET_CPU_LOCKUP) printk("[RESET] CPU_LOCKUP\n");
    if (cause & RESET_LOW_POWER_WAKE) printk("[RESET] LOW_POWER_WAKE\n");
    if (cause & RESET_DEBUG) printk("[RESET] DEBUG\n");
    if (cause & RESET_SECURITY) printk("[RESET] SECURITY\n");
    if (cause & RESET_CLOCK) printk("[RESET] CLOCK\n");
    if (cause & RESET_POR) printk("[RESET] POR\n");
    printk("[RESET] flags preserved; no clear requested\n");
#else
    printk("[RESET] Nordic HWINFO driver unavailable\n");
#endif
}

static void report_matrix(void)
{
#if defined(CONFIG_BOARD_NRF54LM20A_KBD)
    printk("[MATRIX] R=%u S=%u schematic candidate only; GPIO DISABLED\n",
           (unsigned int)ARRAY_SIZE(r_pins), (unsigned int)ARRAY_SIZE(s_pins));
    for (unsigned int i = 0; i < ARRAY_SIZE(r_pins); ++i) {
        printk("[MATRIX] R%u=P%u.%02u\n", i,
               (unsigned int)r_pins[i].port, (unsigned int)r_pins[i].pin);
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(s_pins); ++i) {
        printk("[MATRIX] S%u=P%u.%02u\n", i,
               (unsigned int)s_pins[i].port, (unsigned int)s_pins[i].pin);
    }
    printk("[MATRIX] no pin read/write, no NFC/UICR change, no scan\n");
#else
    printk("[MATRIX] DK build; product mapping not active\n");
#endif
}

void nrf54lm20a_bringup_report(const char *role)
{
    printk("\nnRF54LM20A %s v" NRF54LM20A_FW_VERSION " - bring-up diagnostics\n", role);
    printk("[BOOT] board=%s soc=%s NCS baseline=v3.4.3\n",
           CONFIG_BOARD_TARGET, CONFIG_SOC);
    printk("[BOOT] console=%s; compile-test firmware, not qualified\n",
           IS_ENABLED(CONFIG_RTT_CONSOLE) ? "RTT" : "DK console");
    report_chip();
    report_reset();
    printk("[CLOCK] DTS configured HFPLL=%u HFXO=%u LFXO=%u Hz; not measured\n",
           (unsigned int)DT_PROP_OR(DT_NODELABEL(hfpll), clock_frequency, 0),
           (unsigned int)DT_PROP_OR(DT_NODELABEL(hfxo), clock_frequency, 0),
           (unsigned int)DT_PROP_OR(DT_NODELABEL(lfxo), clock_frequency, 0));
    printk("[CLOCK] kernel ticks/sec=%u\n", (unsigned int)CONFIG_SYS_CLOCK_TICKS_PER_SEC);
    report_matrix();
    printk("[BSP] application does not start USB HID, BLE, ESB, RGB or LCD\n");
}

void nrf54lm20a_bringup_heartbeat(const char *role)
{
    printk("[SYSTEM] %s heartbeat uptime_s=%u\n", role,
           (unsigned int)(k_uptime_get() / 1000));
}

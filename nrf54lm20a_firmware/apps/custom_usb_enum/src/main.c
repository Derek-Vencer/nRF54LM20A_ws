/* Nonzero keyboard reports only in explicitly enabled keymap lab. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>
#include "hid_report.h"
#include "debug_hid.h"
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
#include "wireless_input.h"
#endif
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
#include "wireless_power.h"
#endif
#ifdef NRF54LM20A_PLATFORM_POLICY
#include "platform_policy.h"
#endif
#if NRF54LM20A_RAW_API
#include "raw_api_hid.h"
#ifdef NRF54LM20A_RF_PTX_LAB
#include "rf_ptx_lab.h"
#endif
#ifndef NRF54LM20A_WIRELESS_DFU
#include "raw_api.h"
#endif
#if NRF54LM20A_USB_DFU
#include "dfu_usb.h"
#ifdef NRF54LM20A_WIRELESS_DFU
#include "wireless_dfu_nv.h"
#endif
#if NRF54LM20A_RGB_LAB
#include "rgb_lab.h"
#include "lamp_usb.h"
#endif
#endif
#endif
#if NRF54LM20A_KEYMAP_HID
#include "keymap_hid_lab.h"
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
#include "wireless_ble.h"
static atomic_t rgb_wireless_supply;
bool wireless_rgb_permission(bool vbus)
{return atomic_get(&rgb_wireless_supply)==(vbus?2:1);}
#endif
#define LAB_REPORT_SIZE KM_KBD_REPORT_SIZE
#else
#define LAB_REPORT_SIZE NRF54LM20A_NKRO_SIZE
#endif
#if NRF54LM20A_MATRIX_GPIO
#include "matrix_probe.h"
#include "matrix_gpio_lab.h"
#endif
#if NRF54LM20A_ENCODER_GPIO
#include "encoder_gpio_lab.h"
#include "controls.h"
#endif

#if !defined(CONFIG_BOARD_NRF54LM20A_KBD)
#error "custom USB enumeration lab is for the nRF54LM20A provisional board"
#endif
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(usbhs)));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(vregusb)));
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(usbhs_bc12)));
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(radio)));
#else
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(radio)));
#endif
#if !NRF54LM20A_ENCODER_GPIO && !defined(NRF54LM20A_WIRELESS_INPUT_LAB)
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio0)));
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio3)));
#endif
#if defined(NRF54LM20A_WIRELESS_INPUT_LAB)
BUILD_ASSERT(IS_ENABLED(CONFIG_GPIO));
BUILD_ASSERT(NRF54LM20A_USB_DEBUG && NRF54LM20A_USB_TEST_ENABLE);
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio0)));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio1)));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio2)));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio3)));
#elif NRF54LM20A_MATRIX_GPIO
BUILD_ASSERT(NRF54LM20A_USB_DEBUG);
BUILD_ASSERT(NRF54LM20A_USB_ENUM_HS);
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio1)));
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio2)));
BUILD_ASSERT(IS_ENABLED(CONFIG_GPIO));
#else
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio1)));
BUILD_ASSERT(!DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(gpio2)));
BUILD_ASSERT(!IS_ENABLED(CONFIG_GPIO));
#endif
BUILD_ASSERT(IS_ENABLED(CONFIG_RTT_CONSOLE));
#if NRF54LM20A_USB_ENUM_HS
BUILD_ASSERT(IS_ENABLED(CONFIG_UDC_DRIVER_HIGH_SPEED_SUPPORT_ENABLED));
BUILD_ASSERT(IS_ENABLED(CONFIG_USBD_MAX_SPEED_HIGH));
BUILD_ASSERT(USBD_SUPPORTS_HIGH_SPEED);
#else
BUILD_ASSERT(!IS_ENABLED(CONFIG_UDC_DRIVER_HIGH_SPEED_SUPPORT_ENABLED));
BUILD_ASSERT(IS_ENABLED(CONFIG_USBD_MAX_SPEED_FULL));
#endif
BUILD_ASSERT(DT_PROP(DT_NODELABEL(hid_dev_0), in_polling_period_us) == 1000u);
BUILD_ASSERT(DT_PROP(DT_NODELABEL(hid_dev_0), in_report_size) == LAB_REPORT_SIZE);

static volatile unsigned int lab_enable = NRF54LM20A_USB_TEST_ENABLE;
USBD_DEVICE_DEFINE(enum_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   NRF54LM20A_USB_VID, NRF54LM20A_USB_PID);
USBD_DESC_LANG_DEFINE(enum_lang);
USBD_DESC_MANUFACTURER_DEFINE(enum_mfr, "nRF54LM20A Lab");
#if defined(NRF54LM20A_WIRELESS_FULL)
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A Wireless Keyboard");
#elif defined(NRF54LM20A_WIRELESS_INPUT_LAB)
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A Wireless GPIO Debug");
#elif NRF54LM20A_KEYMAP_HID
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A USB Keymap Lab");
#elif NRF54LM20A_MATRIX_GPIO
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A USB Matrix Lab");
#elif NRF54LM20A_USB_DEBUG
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A USB Debug Lab");
#else
USBD_DESC_PRODUCT_DEFINE(enum_product, "nRF54LM20A USB Enum Lab");
#endif
/* Wired bus-powered internal function only. Power is 2 mA units. */
USBD_CONFIGURATION_DEFINE(enum_fs, 0, NRF54LM20A_USB_POWER_MA / 2, NULL);
#if NRF54LM20A_USB_ENUM_HS
USBD_CONFIGURATION_DEFINE(enum_hs, 0, NRF54LM20A_USB_POWER_MA / 2, NULL);
#endif
static const struct device *const udc_dev = DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0));
static const struct device *const hid_dev = DEVICE_DT_GET(DT_NODELABEL(hid_dev_0));
#if NRF54LM20A_RAW_API
#if NRF54LM20A_RGB_LAB
BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(zephyr_hid_device) == 4);
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_1"
#elif DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_2"
#elif DT_SAME_NODE(DT_INST(3, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_3"
#else
#error "Missing HID node"
#endif
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_1"
#elif DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_2"
#elif DT_SAME_NODE(DT_INST(3, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_3"
#else
#error "Missing HID node"
#endif
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_1"
#elif DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_2"
#elif DT_SAME_NODE(DT_INST(3, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_3"
#else
#error "Missing HID node"
#endif
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_lamp))
#define LAMP_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_lamp))
#define LAMP_CLASS "hid_1"
#elif DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_lamp))
#define LAMP_CLASS "hid_2"
#elif DT_SAME_NODE(DT_INST(3, zephyr_hid_device), DT_NODELABEL(hid_lamp))
#define LAMP_CLASS "hid_3"
#else
#error "Missing HID node"
#endif
#else
BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(zephyr_hid_device) == 3);
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_1"
#else
#define KBD_CLASS "hid_2"
BUILD_ASSERT(DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_dev_0)));
#endif
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_debug))
#define DEBUG_CLASS "hid_1"
#else
#define DEBUG_CLASS "hid_2"
BUILD_ASSERT(DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_debug)));
#endif
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_0"
#elif DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_raw_api))
#define RAW_API_CLASS "hid_1"
#else
#define RAW_API_CLASS "hid_2"
BUILD_ASSERT(DT_SAME_NODE(DT_INST(2, zephyr_hid_device), DT_NODELABEL(hid_raw_api)));
#endif
#endif
#elif NRF54LM20A_USB_DEBUG
BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(zephyr_hid_device) == 2);
#if DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_dev_0))
#define KBD_CLASS "hid_0"
#define DEBUG_CLASS "hid_1"
BUILD_ASSERT(DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_debug)));
#else
#define KBD_CLASS "hid_1"
#define DEBUG_CLASS "hid_0"
BUILD_ASSERT(DT_SAME_NODE(DT_INST(0, zephyr_hid_device), DT_NODELABEL(hid_debug)));
BUILD_ASSERT(DT_SAME_NODE(DT_INST(1, zephyr_hid_device), DT_NODELABEL(hid_dev_0)));
#endif
#else
BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(zephyr_hid_device) == 1);
#define KBD_CLASS "hid_0"
#endif
UDC_STATIC_BUF_DEFINE(release_report, LAB_REPORT_SIZE);

static atomic_t vbus_events, reset_events, configuration, enabled, ready;
#if NRF54LM20A_RGB_LAB
/* Distinguish actual VBUS removal (even if reattached between passes) from
 * suspend/resume and configuration epochs within a powered USB session. */
static atomic_t rgb_vbus_removed;
#endif
static atomic_t epoch, busy, fault, leds, idle_ms, submitted, completed, rejected;
#if NRF54LM20A_KEYMAP_HID
static atomic_t media_idle_ms;
#endif

static void iface_ready(const struct device *dev, bool active)
{
    ARG_UNUSED(dev);
    atomic_set(&ready, active);
    atomic_clear(&leds);
    atomic_clear(&idle_ms);
#if NRF54LM20A_KEYMAP_HID
    atomic_clear(&media_idle_ms);
    /* Zephyr selects Report Protocol on a new HID class enable. Suspend
     * and resume do not change the negotiated protocol. */
    (void)km_lab_set_boot_protocol(false);
#endif
    atomic_inc(&epoch);
    printk("[USB] HID interface ready=%d\n", (int)active);
    /* Leave any outstanding buffer owned until its callback. */
}
static void input_done(const struct device *dev, const uint8_t *const report)
{
    ARG_UNUSED(dev);
    if (report != release_report || !atomic_cas(&busy, 1, 0)) {
        atomic_set(&fault, 1);
        return;
    }
    atomic_inc(&completed); /* Completion callback, not proof of bus delivery. */
}
static int get_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, uint8_t *const buf)
{
    ARG_UNUSED(dev);
#if NRF54LM20A_KEYMAP_HID
    if (!buf) return -ENOTSUP;
    if(type==HID_REPORT_TYPE_INPUT)return km_lab_get(id,len,buf);
    if(type==HID_REPORT_TYPE_OUTPUT){
        if(km_lab_boot_protocol()){
            if(id==0u&&len>=1u){buf[0]=(uint8_t)atomic_get(&leds);return 1;}
        }else if(id==1u&&len>=2u){buf[0]=1;buf[1]=(uint8_t)atomic_get(&leds);return 2;}
    }
    return -ENOTSUP;
#else
    if (id || !buf) return -ENOTSUP;
    if (type == HID_REPORT_TYPE_INPUT) {
        unsigned int n = MIN(len, NRF54LM20A_NKRO_SIZE);
        memset(buf, 0, n);
        return (int)n;
    }
    if (type == HID_REPORT_TYPE_OUTPUT && len >= 1) {
        buf[0] = (uint8_t)atomic_get(&leds);
        return 1;
    }
    return -ENOTSUP;
#endif
}
static int set_report(const struct device *dev, uint8_t type, uint8_t id,
                      uint16_t len, const uint8_t *const buf)
{
    ARG_UNUSED(dev);
    if (type != HID_REPORT_TYPE_OUTPUT || !buf) return -ENOTSUP;
    uint8_t led_value;
#if NRF54LM20A_KEYMAP_HID
    if(km_lab_boot_protocol()){
        if(id!=0u||len!=1u)return -ENOTSUP;
        led_value=buf[0];
    }else{
        if (id != 1) return -ENOTSUP;
        /* Accept payload-only or ID-prefixed Report Protocol LED byte. */
        if (len == 1) led_value=buf[0];
        else if (len == 2 && buf[0] == 1) led_value=buf[1];
        else return -ENOTSUP;
    }
#else
    if (id || len != 1) return -ENOTSUP;
    led_value = buf[0];
#endif
    led_value &= NRF54LM20A_LED_MASK;
    atomic_set(&leds, led_value);
    nrf54lm20a_usb_debug_printf("[HID] LED mask=0x%02x", (unsigned int)led_value);
    return 0;
}
static void set_idle(const struct device *dev, uint8_t id, uint32_t ms)
{
    ARG_UNUSED(dev);
#if NRF54LM20A_KEYMAP_HID
    if(km_lab_boot_protocol()){
        if(!id)atomic_set(&idle_ms,(atomic_val_t)ms);
    }else{
        if(!id || id==1)atomic_set(&idle_ms,(atomic_val_t)ms);
        if(!id || id==2)atomic_set(&media_idle_ms,(atomic_val_t)ms);
    }
#else
    if (!id) atomic_set(&idle_ms, (atomic_val_t)ms);
#endif
}
#if NRF54LM20A_KEYMAP_HID
static uint32_t get_idle(const struct device *dev,uint8_t id)
{
    ARG_UNUSED(dev);
    if(km_lab_boot_protocol())return id==0u?(uint32_t)atomic_get(&idle_ms):0u;
    return id==2u?(uint32_t)atomic_get(&media_idle_ms):
        (id==0u||id==1u)?(uint32_t)atomic_get(&idle_ms):0u;
}
static void set_protocol(const struct device *dev,uint8_t proto)
{
    ARG_UNUSED(dev);
    if(proto>1u)return;
    if(km_lab_set_boot_protocol(proto==0u)){
        /* No I2C, queue or RRAM access in the USB callback. Existing epoch
         * reset drains the prior reports and rearms after key release. */
        atomic_inc(&epoch);
        printk("[HID] protocol=%s\n",proto?"REPORT":"BOOT");
    }
}
#endif
static const struct hid_device_ops ops = {
    .iface_ready = iface_ready, .get_report = get_report,
    .set_report = set_report, .set_idle = set_idle, .input_report_done = input_done,
#if NRF54LM20A_KEYMAP_HID
    .get_idle = get_idle, .set_protocol = set_protocol,
#endif
};

static void usb_msg(struct usbd_context *const ctx, const struct usbd_msg *const msg)
{
    int rc = 0;
    switch (msg->type) {
    case USBD_MSG_VBUS_READY:
        atomic_inc(&vbus_events);
        printk("[USB] VBUS_READY\n");
        if (!atomic_get(&fault) && !atomic_get(&enabled)) {
            rc = usbd_enable(ctx);
            if (!rc || rc == -EALREADY) {
                atomic_set(&enabled, 1);
                printk("[USB] enabled (awaiting host reset)\n");
                rc = 0;
            }
        }
        break;
    case USBD_MSG_VBUS_REMOVED:
#if NRF54LM20A_RGB_LAB
        lamp_usb_link(false);
#endif
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        wireless_power_usb_removed_notify();
#endif
#if NRF54LM20A_RGB_LAB
        atomic_inc(&rgb_vbus_removed);
#endif
#if NRF54LM20A_RAW_API
        raw_api_hid_invalidate();
#endif
        atomic_clear(&ready);
        atomic_clear(&configuration);
        atomic_inc(&epoch);
        printk("[USB] VBUS_REMOVED\n");
        if (atomic_cas(&enabled, 1, 0)) {
            rc = usbd_disable(ctx);
            if (rc == -EALREADY) rc = 0;
        }
        break;
    case USBD_MSG_RESET:
#if NRF54LM20A_RGB_LAB
        lamp_usb_link(false);
#endif
#if NRF54LM20A_RAW_API
        raw_api_hid_invalidate();
#endif
        atomic_inc(&reset_events);
        atomic_clear(&configuration);
        atomic_inc(&epoch);
        printk("[USB] RESET speed=%s\n", usbd_bus_speed(ctx) == USBD_SPEED_HS ? "HS" : "FS");
        break;
    case USBD_MSG_CONFIGURATION:
        atomic_set(&configuration, msg->status);
        atomic_inc(&epoch);
        printk("[USB] CONFIGURATION=%d speed=%s\n", msg->status,
               usbd_bus_speed(ctx) == USBD_SPEED_HS ? "HS" : "FS");
        break;
    case USBD_MSG_SUSPEND:
#if NRF54LM20A_RAW_API
        raw_api_hid_invalidate();
#endif
#if NRF54LM20A_KEYMAP_HID
        atomic_inc(&epoch);
#endif
        printk("[USB] SUSPEND\n");
        break;
    case USBD_MSG_RESUME:
#if NRF54LM20A_RAW_API
        raw_api_hid_invalidate();
#endif
        atomic_inc(&epoch);
        printk("[USB] RESUME\n");
        break;
    case USBD_MSG_UDC_ERROR:
    case USBD_MSG_STACK_ERROR:
#if NRF54LM20A_RGB_LAB
        lamp_usb_link(false);
#endif
        atomic_set(&fault, 1);
        printk("[USB] ERROR type=%d status=%d\n", (int)msg->type, msg->status);
        break;
    default:
        break;
    }
    if (rc) {
        atomic_set(&fault, 1);
        printk("[USB] VBUS operation failed=%d; reset for another attempt\n", rc);
    }
}

#define CHECK_STEP(expr) do { int result = (expr); \
    printk("[USB] " #expr " => %d\n", result); if (result) return result; \
} while (0)
static int usb_start(void)
{
    printk("[USB] UDC ready=%d HID ready=%d\n",
           (int)device_is_ready(udc_dev), (int)device_is_ready(hid_dev));
    if (!device_is_ready(udc_dev) || !device_is_ready(hid_dev)) return -ENODEV;
#if NRF54LM20A_KEYMAP_HID
    CHECK_STEP(hid_device_register(hid_dev, km_hid_descriptor, km_hid_descriptor_size, &ops));
#else
    CHECK_STEP(hid_device_register(hid_dev, nrf54lm20a_nkro_descriptor,
                                  nrf54lm20a_nkro_descriptor_size, &ops));
#endif
#if NRF54LM20A_USB_DEBUG
    CHECK_STEP(nrf54lm20a_usb_debug_register());
    nrf54lm20a_usb_debug_printf("[INIT] keyboard + debug HID registered");
#endif
#if NRF54LM20A_RAW_API
    CHECK_STEP(raw_api_hid_register());
    nrf54lm20a_usb_debug_printf("[API] FF60:0061 32-byte IN/OUT registered");
#endif
    CHECK_STEP(usbd_add_descriptor(&enum_usbd, &enum_lang));
    CHECK_STEP(usbd_add_descriptor(&enum_usbd, &enum_mfr));
    CHECK_STEP(usbd_add_descriptor(&enum_usbd, &enum_product));
    /* USBD_DEVICE_DEFINE defaults to EF/02/01 (IAD composite convention).
     * This lab exposes independent HID interface(s), with no IAD.
     * Class is defined by the interface descriptor, not the device. */
    CHECK_STEP(usbd_device_set_code_triple(&enum_usbd, USBD_SPEED_FS, 0, 0, 0));
#if NRF54LM20A_RGB_LAB
    CHECK_STEP(lamp_usb_register());
    CHECK_STEP(usbd_device_set_bcd_device(&enum_usbd, 0x0264));
#else
    CHECK_STEP(usbd_device_set_bcd_device(&enum_usbd, 0x0261));
#endif
#if NRF54LM20A_USB_ENUM_HS
    if (usbd_caps_speed(&enum_usbd) != USBD_SPEED_HS) {
        printk("[USB] HS requested but controller lacks HS capability\n");
        return -ENOTSUP;
    }
    CHECK_STEP(usbd_device_set_code_triple(&enum_usbd, USBD_SPEED_HS, 0, 0, 0));
    CHECK_STEP(usbd_add_configuration(&enum_usbd, USBD_SPEED_HS, &enum_hs));
    CHECK_STEP(usbd_register_class(&enum_usbd, KBD_CLASS, USBD_SPEED_HS, 1));
#if NRF54LM20A_USB_DEBUG
    CHECK_STEP(usbd_register_class(&enum_usbd, DEBUG_CLASS, USBD_SPEED_HS, 1));
#endif
#if NRF54LM20A_RAW_API
    CHECK_STEP(usbd_register_class(&enum_usbd, RAW_API_CLASS, USBD_SPEED_HS, 1));
#endif
#if NRF54LM20A_RGB_LAB
    CHECK_STEP(usbd_register_class(&enum_usbd, LAMP_CLASS, USBD_SPEED_HS, 1));
#endif
#endif
    CHECK_STEP(usbd_add_configuration(&enum_usbd, USBD_SPEED_FS, &enum_fs));
    CHECK_STEP(usbd_register_class(&enum_usbd, KBD_CLASS, USBD_SPEED_FS, 1));
#if NRF54LM20A_USB_DEBUG
    CHECK_STEP(usbd_register_class(&enum_usbd, DEBUG_CLASS, USBD_SPEED_FS, 1));
#endif
#if NRF54LM20A_RAW_API
    CHECK_STEP(usbd_register_class(&enum_usbd, RAW_API_CLASS, USBD_SPEED_FS, 1));
#endif
#if NRF54LM20A_RGB_LAB
    CHECK_STEP(usbd_register_class(&enum_usbd, LAMP_CLASS, USBD_SPEED_FS, 1));
#endif
    printk("[USB] class=00/00/00 kbd_poll_us=1000 debug=%d lamp=%d\n", NRF54LM20A_USB_DEBUG,NRF54LM20A_RGB_LAB);
    usbd_self_powered(&enum_usbd, false);
    CHECK_STEP(usbd_msg_register_cb(&enum_usbd, usb_msg));
    CHECK_STEP(usbd_init(&enum_usbd));
    /* Nordic VBUS regulator event must drive attach. Do not force enable. */
    if (!usbd_can_detect_vbus(&enum_usbd)) return -ENOTSUP;
    printk("[USB] init complete; waiting for VBUS_READY (may already be queued)\n");
    return 0;
}
#if NRF54LM20A_USB_DFU
void dfu_lab_power_service(void)
{
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
    /* Exactly the same supply sampling path as main(), not a synthetic
     * timestamp refresh. This function does not re-enter BLE/DFU dispatch. */
    wireless_input_service(k_uptime_get(),atomic_get(&configuration)&&
        !atomic_get(&fault)&&!usbd_is_suspended(&enum_usbd));
#endif
}
bool dfu_lab_keyboard_idle(void)
{
#if NRF54LM20A_RGB_LAB
    if(!rgb_lab_quiet())return false;
#endif
    return !atomic_get(&busy);
}
bool dfu_lab_link_ok(uint32_t e)
{
    return (uint32_t)atomic_get(&epoch)==e&&atomic_get(&enabled)&&atomic_get(&ready)&&
        atomic_get(&configuration)&&!atomic_get(&fault)&&!usbd_is_suspended(&enum_usbd)
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
        && wireless_input_vbus_present()
#endif
        ;
}
#endif
int main(void)
{
    printk("\nnRF54LM20A custom USB enumeration lab v" NRF54LM20A_FW_VERSION "\n");
    printk("[BOOT] board=%s soc=%s; RTT; %s\n",
           CONFIG_BOARD_TARGET, CONFIG_SOC,
           NRF54LM20A_USB_ENUM_HS ? "HS-enabled, FS fallback" : "FS-only");
    nrf54lm20a_usb_debug_printf("[BOOT] nRF54LM20A v" NRF54LM20A_FW_VERSION);
    int rc = nrf54lm20a_hid_selftest();
    if (rc) { printk("[HID_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[HID_SELFTEST] PASS (report encoding only)\n");
#ifdef NRF54LM20A_PLATFORM_POLICY
    printk("[BOOT] sku=%s; USB debug output=1\n", NRF54LM20A_BUILD_SKU);
    rc = nrf54lm20a_platform_selftest();
    if (rc) { printk("[PLATFORM_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[PLATFORM_SELFTEST] PASS (synthetic mode/layout/shared rail intent only)\n");
#endif
#if NRF54LM20A_MATRIX_GPIO
    rc = nrf54lm20a_probe_selftest();
    if (rc) { printk("[MATRIX_PROBE_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[MATRIX_PROBE_SELFTEST] PASS (mock GPIO ports only)\n");
#endif
#if NRF54LM20A_ENCODER_GPIO
    rc = nrf54lm20a_controls_selftest();
    if (rc) { printk("[CONTROLS_SELFTEST] FAIL line=%d\n", rc); return 1; }
    printk("[CONTROLS_SELFTEST] PASS (synthetic encoder and media only)\n");
#endif
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
    /* Zephyr devices and basic selftests are ready. Assert power hold before
     * application, storage, RGB and USB setup, then take real filter samples. */
    wireless_input_init();
    for (unsigned i=0;i<3;i++) {
        if (i) k_sleep(K_MSEC(10));
        wireless_input_service(k_uptime_get(),false);
    }
#endif
#if NRF54LM20A_KEYMAP_HID
    rc=km_lab_init();
    if(rc){
        printk("[KEYMAP] init failed=%d\n",rc);
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        wireless_power_abort_init();
#endif
        return rc;
    }
    printk("[PROFILE_KEYMAP_SELFTEST] PASS; 3 profiles x 3 layers\n");
#endif
#if NRF54LM20A_RAW_API && !defined(NRF54LM20A_WIRELESS_DFU)
    rc=raw_api_selftest();
    if(rc){
        printk("[RAW_API_SELFTEST] FAIL line=%d\n",rc);
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        wireless_power_abort_init();
#endif
        return 1;
    }
    printk("[RAW_API_SELFTEST] PASS\n");
#endif
#if NRF54LM20A_USB_DFU
#ifdef NRF54LM20A_WIRELESS_DFU
    wireless_dfu_nv_init();
#endif
    dfu_usb_init();
#if NRF54LM20A_RGB_LAB
    rgb_lab_init();
#endif
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    /* Wireless input is already gated during a trial. Avoid settings writes
     * during the DFU lock; initialize once after confirmation. */
    bool ble_init_pending=true;
#if NRF54LM20A_USB_DFU
    if(dfu_usb_locked()&&!dfu_ble_trial_slot())printk("[BT] INIT_DEFERRED DFU_LOCK\n");
    else
#endif
    {ble_init_pending=false;(void)wireless_ble_init();}
#endif
    memset(release_report, 0, LAB_REPORT_SIZE);
    if (!lab_enable || !NRF54LM20A_USB_VID || !NRF54LM20A_USB_PID || !NRF54LM20A_USB_POWER_MA) {
        printk("[USB] BLOCKED: enable, authorized VID/PID and reviewed power required\n");
#ifdef NRF54LM20A_WIRELESS_POWER_LAB
        wireless_power_abort_init();
#endif
        return 0;
    }
    printk("[USB] VID=0x%04x PID=0x%04x bus_power_ma=%u\n",
           (unsigned int)NRF54LM20A_USB_VID, (unsigned int)NRF54LM20A_USB_PID,
           (unsigned int)NRF54LM20A_USB_POWER_MA);
#if defined(NRF54LM20A_WIRELESS_INPUT_LAB) && !defined(NRF54LM20A_WIRELESS_POWER_LAB)
    wireless_input_init();
#endif
    rc = usb_start();
    if (rc) {
        printk("[USB] init failed=%d\n", rc);
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
        /* Keep RTT diagnostics even if hub or physical USB is unavailable. */
        for (;;) {
            wireless_input_service(k_uptime_get(), false);
            k_sleep(K_MSEC(5));
        }
#else
        return rc;
#endif
    }
    nrf54lm20a_usb_debug_printf("[INIT] USB stack initialized");
    atomic_val_t seen = -1;
#if NRF54LM20A_RGB_LAB
    atomic_val_t rgb_seen_removal=0;
#endif
#if NRF54LM20A_KEYMAP_HID
    int64_t last_k=0,last_m=0;
#else
    bool initial = true;
    int64_t last_ms = 0;
#endif
    int64_t next_log = k_uptime_get() + 2000;
#if NRF54LM20A_USB_DFU && NRF54LM20A_KEYMAP_HID
    bool previous_dfu_input=false;
#endif
#ifdef NRF54LM20A_WIRELESS_FULL
    bool previous_usb_mode=false;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
    bool previous_wireless_mode=false,previous_wireless_hid_ready=false;
    uint32_t ble_seen=UINT32_MAX,previous_wireless_gates=UINT32_MAX;
    unsigned int usb_release_remaining=0;
#endif
#endif
    for (;;) {
        atomic_val_t current = atomic_get(&epoch);
        int64_t now = k_uptime_get();
#ifdef NRF54LM20A_WIRELESS_INPUT_LAB
        wireless_input_service(now, atomic_get(&configuration) &&
            !atomic_get(&fault) && !usbd_is_suspended(&enum_usbd));
#endif
        bool keyboard_mode=true;
        bool wireless_mode=false,wireless_ready=false;
        (void)wireless_ready;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        bool power_ok=wireless_power_transport_allowed(now);
        bool dfu_locked=dfu_usb_locked(),dfu_owned=dfu_usb_input_owned();
        if(ble_init_pending&&(!dfu_locked||dfu_ble_trial_slot())){
            ble_init_pending=false;
            (void)wireless_ble_init();
        }
        bool ble_ok=wireless_ble_available();
        bool vbus=wireless_input_vbus_present(),sw=wireless_input_wireless_switch();
        wireless_mode=wl_local_allowed(power_ok,dfu_locked,dfu_owned)||(power_ok&&dfu_ble_keep_radio());
        bool ble_mode=wl_ble_allowed(wireless_mode,ble_ok);
        atomic_val_t supply=wireless_mode?(vbus?2:1):0;
        if(atomic_set(&rgb_wireless_supply,supply)!=supply&&supply)
            rgb_lab_request_saved_restore();
        km_lab_wireless_enable(ble_mode);
        wireless_ble_service();
        wireless_ble_config_service();
        wireless_ready=ble_mode&&wireless_ble_ready();
        bool wireless_hid_ready=wireless_ble_hid_ready()&&ble_mode;
        uint32_t gates=(uint32_t)sw|((uint32_t)vbus<<1)|((uint32_t)power_ok<<2)|
            ((uint32_t)ble_ok<<3)|((uint32_t)dfu_locked<<4)|((uint32_t)dfu_owned<<5)|
            ((uint32_t)wireless_mode<<6)|((uint32_t)wireless_ready<<7);
        if(gates!=previous_wireless_gates){
            previous_wireless_gates=gates;
            printk("[WIRELESS_GATE] sw=%u vbus=%u power=%u ble=%u dfu_locked=%u dfu_owned=%u local=%u ready=%u\n",
                (unsigned)sw,(unsigned)vbus,(unsigned)power_ok,(unsigned)ble_ok,
                (unsigned)dfu_locked,(unsigned)dfu_owned,(unsigned)wireless_mode,(unsigned)wireless_ready);
        }
        if(wireless_mode!=previous_wireless_mode){
            nrf54lm20a_encoder_gpio_service(false,now);
            nrf54lm20a_matrix_gpio_service(false,now);
            km_lab_reset();
            if(wireless_mode)rgb_lab_request_saved_restore();
            previous_wireless_mode=wireless_mode;
        }
        if(wireless_mode&&(ble_seen!=wireless_ble_epoch()||wireless_hid_ready!=previous_wireless_hid_ready)){
            ble_seen=wireless_ble_epoch();
            km_lab_transport_reset();
        }
        previous_wireless_hid_ready=wireless_hid_ready;
#endif
        (void)keyboard_mode;
#ifdef NRF54LM20A_WIRELESS_FULL
        keyboard_mode=wireless_input_usb_mode();
        if(keyboard_mode!=previous_usb_mode){
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
            usb_release_remaining=previous_usb_mode&&!keyboard_mode?2u:0u;
#endif
            nrf54lm20a_encoder_gpio_service(false,now);
            nrf54lm20a_matrix_gpio_service(false,now);
            km_lab_reset(); /* queue release reports before disabling scanning */
            previous_usb_mode=keyboard_mode;
#if NRF54LM20A_RGB_LAB
            if(keyboard_mode&&!atomic_get(&fault))rgb_lab_request_saved_restore();
            if(wireless_mode)rgb_lab_request_saved_restore();
#endif
            nrf54lm20a_usb_debug_printf("[WIRELESS_MODE] USB_KEYBOARD=%u LOCAL=%u",(unsigned)keyboard_mode,(unsigned)wireless_mode);
        }
#endif
        if(current!=seen&&wireless_mode){
            seen=current;
#if NRF54LM20A_RGB_LAB
            rgb_seen_removal=atomic_get(&rgb_vbus_removed);
#endif
        }
        if (current != seen) {
#if NRF54LM20A_RGB_LAB
            /* Capture running intent BEFORE km_lab_reset() stops RGB. Both
             * suspend and resume invalidate HID; only VBUS loss/fault clears
             * the pending continuous-effect restart. No storage read/write. */
            atomic_val_t removal=atomic_get(&rgb_vbus_removed);
            if(seen!=-1||removal!=rgb_seen_removal)
                rgb_lab_usb_epoch(removal==rgb_seen_removal&&!atomic_get(&fault),dfu_usb_locked());
            if(removal!=rgb_seen_removal&&!atomic_get(&fault))rgb_lab_request_saved_restore();
            rgb_seen_removal=removal;
#endif
#if NRF54LM20A_ENCODER_GPIO
            nrf54lm20a_encoder_gpio_service(false, now);
#endif
#if NRF54LM20A_MATRIX_GPIO
            nrf54lm20a_matrix_gpio_service(false, now);
#endif
            seen = current;
#if NRF54LM20A_KEYMAP_HID
            km_lab_reset();last_k=last_m=now;
#else
            initial = true;
#endif
        }
        bool input_active=keyboard_mode||wireless_mode;
#if NRF54LM20A_USB_DFU && NRF54LM20A_KEYMAP_HID
        /* D2 requires all physical input and HID reports quiet before taking
         * staging ownership. RawHID runs in this main loop after scanning,
         * so no further input is dispatched once D2 has succeeded.
         * Preserve the validated idle snapshot during transfer; do not bypass
         * the existing DFU io_quiet, power, storage or authenticated gates. */
        bool dfu_input=dfu_usb_input_owned();
        input_active=(keyboard_mode||wireless_mode)&&!dfu_input;
        if(dfu_input!=previous_dfu_input){
            if(!dfu_input){
                /* Discard pre-lock state and re-arm only on an all-up frame.
                 * Held keys / rotary steps must never replay after abort. */
                km_lab_reset();
                last_k=last_m=now;
            }
            previous_dfu_input=dfu_input;
            nrf54lm20a_usb_debug_printf("[DFU_INPUT] %s",dfu_input?"LOCKED":"UNLOCKED; wait all keys released");
        }
#endif
        (void)input_active;
#if NRF54LM20A_KEYMAP_HID
        bool transition_release=false;
        bool usb_send_allowed=true;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        if(!atomic_get(&configuration))usb_release_remaining=0;
        transition_release=!keyboard_mode&&usb_release_remaining!=0;
        usb_send_allowed=keyboard_mode||transition_release;
#endif
        if(usb_send_allowed&&
#if NRF54LM20A_USB_DFU
           !dfu_input&&
#endif
           atomic_get(&enabled)&&atomic_get(&ready)&&atomic_get(&configuration)&&
           !atomic_get(&fault)&&!usbd_is_suspended(&enum_usbd)&&atomic_cas(&busy,0,1)){
            atomic_val_t ki=atomic_get(&idle_ms),mi=atomic_get(&media_idle_ms);
            bool boot=km_lab_boot_protocol();
            unsigned int n=0;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
            if(transition_release){
                memset(release_report,0,sizeof(release_report));
                release_report[0]=usb_release_remaining==2u?1u:2u;
                n=usb_release_remaining==2u?KM_KBD_REPORT_SIZE:KM_MEDIA_REPORT_SIZE;
            }else
#endif
            n=km_lab_peek(release_report);
            if(!n && ki>0 && now-last_k>=ki){km_lab_idle(1);n=km_lab_peek(release_report);}
            if(!n && !boot && mi>0 && now-last_m>=mi){km_lab_idle(2);n=km_lab_peek(release_report);}
            if(!n||atomic_get(&epoch)!=current||!atomic_get(&ready)){
                atomic_clear(&busy);
            }else{
                unsigned int id=release_report[0]; /* canonical report ID */
                unsigned int wire_n=km_lab_format_report(release_report,n,boot);
                /* Recheck after formatting; never reuse an in-flight buffer
                 * until its completion callback. */
                if(atomic_get(&epoch)!=current||km_lab_boot_protocol()!=boot||
                   !atomic_get(&ready)||usbd_is_suspended(&enum_usbd)){
                    atomic_clear(&busy);
                }else if(!wire_n){
                    /* Consumer reports are not part of Boot Protocol. */
                    if(!transition_release)km_lab_sent();
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
                    else --usb_release_remaining;
#endif
                    atomic_clear(&busy);
                }else{
                    rc=hid_device_submit_report(hid_dev,wire_n,release_report);
                    if(rc){atomic_clear(&busy);atomic_inc(&rejected);}
                    else{
                        atomic_inc(&submitted);
                        if(!transition_release)km_lab_sent();
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
                        else --usb_release_remaining;
#endif
                        if(id==1)last_k=now;else last_m=now;
                    }
                }
            }
        }
#else
        atomic_val_t idle = atomic_get(&idle_ms);
        if (atomic_get(&ready) && atomic_get(&configuration) &&
            !atomic_get(&fault) && !usbd_is_suspended(&enum_usbd) &&
            (initial || (idle > 0 && now - last_ms >= idle)) &&
            atomic_cas(&busy, 0, 1)) {
            if (atomic_get(&epoch) != current || !atomic_get(&ready)) {
                atomic_clear(&busy);
            } else {
                rc = hid_device_submit_report(hid_dev, NRF54LM20A_NKRO_SIZE, release_report);
                if (rc) {
                    atomic_clear(&busy);
                    atomic_inc(&rejected);
                } else {
                    atomic_inc(&submitted);
                    initial = false;
                    last_ms = now;
                }
            }
        }
#endif
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        if(wireless_mode){
            uint8_t canonical[KM_KBD_REPORT_SIZE];
            unsigned int n=km_lab_peek(canonical);
            if(n){
                if(!wireless_hid_ready)km_lab_sent(); /* no offline replay */
                else if(!wireless_ble_send(canonical,n))km_lab_sent();
            }
            if(ble_mode)km_lab_wireless_service();
        }
#endif
#if NRF54LM20A_USB_DEBUG
        if (atomic_get(&configuration) && !usbd_is_suspended(&enum_usbd))
            nrf54lm20a_usb_debug_pump();
#endif
#if NRF54LM20A_MATRIX_GPIO
        nrf54lm20a_matrix_gpio_service(input_active && (wireless_mode||
            (keyboard_mode&&atomic_get(&enabled)&&atomic_get(&ready)&&atomic_get(&configuration)&&
            !atomic_get(&fault)&&!usbd_is_suspended(&enum_usbd))),now);
#endif
#if NRF54LM20A_ENCODER_GPIO
        nrf54lm20a_encoder_gpio_service(input_active && (wireless_ready||
            (keyboard_mode&&atomic_get(&enabled)&&atomic_get(&ready)&&atomic_get(&configuration)&&
            !atomic_get(&fault)&&!usbd_is_suspended(&enum_usbd))),now);
#endif
#if NRF54LM20A_KEYMAP_STORAGE
        km_lab_macro_service(input_active && (wireless_ready||
            (keyboard_mode&&atomic_get(&enabled)&&atomic_get(&ready)&&atomic_get(&configuration)&&
            !atomic_get(&fault)&&!atomic_get(&busy)&&!usbd_is_suspended(&enum_usbd)&&atomic_get(&epoch)==current)));
#endif
#if NRF54LM20A_USB_DFU
        dfu_usb_service(dfu_lab_link_ok((uint32_t)current),raw_api_hid_tx_idle()&&!atomic_get(&busy),(uint32_t)current);
#if NRF54LM20A_RGB_LAB
        lamp_usb_link(keyboard_mode&&dfu_lab_link_ok((uint32_t)current)&&!dfu_usb_locked());
        uint8_t lock_mask=keyboard_mode&&dfu_lab_link_ok((uint32_t)current)?(uint8_t)(atomic_get(&leds)&7u):0u;
#if defined(NRF54LM20A_WIRELESS_CHANNELS) && NRF54LM20A_WIRELESS_CHANNELS
        if(wireless_ready)lock_mask=wireless_ble_leds();
#endif
        km_lab_lock_sync(lock_mask);
        rgb_lab_service(wireless_mode||(keyboard_mode&&dfu_lab_link_ok((uint32_t)current)),
            km_lab_dfu_idle()&&!atomic_get(&busy),dfu_usb_locked(),wireless_mode||
            (keyboard_mode&&atomic_get(&rgb_vbus_removed)==rgb_seen_removal&&!atomic_get(&fault)));
#endif
#endif
#if NRF54LM20A_RAW_API
#ifdef NRF54LM20A_RF_PTX_LAB
        rf_ptx_link(keyboard_mode && !wireless_mode && !sw && vbus &&
            dfu_lab_link_ok((uint32_t)current) &&
            !dfu_usb_locked() && !dfu_usb_input_owned());
#endif
        raw_api_hid_service(atomic_get(&enabled) && atomic_get(&ready) &&
            atomic_get(&configuration) && !atomic_get(&fault) && !usbd_is_suspended(&enum_usbd));
#endif
#if NRF54LM20A_KEYMAP_STORAGE
        km_lab_storage_service(input_active && (wireless_mode||
            (keyboard_mode&&atomic_get(&enabled)&&atomic_get(&ready)&&atomic_get(&configuration)&&
            !atomic_get(&fault)&&!atomic_get(&busy)&&!usbd_is_suspended(&enum_usbd)&&atomic_get(&epoch)==current)));
#endif
        if (now >= next_log) {
            printk("[USB_STATUS] vbus_ready_count=%d enabled=%d reset_count=%d config=%d hid_ready=%d fault=%d submit=%d callback=%d reject=%d busy=%d leds=0x%02x\n",
                   (int)atomic_get(&vbus_events), (int)atomic_get(&enabled),
                   (int)atomic_get(&reset_events), (int)atomic_get(&configuration),
                   (int)atomic_get(&ready), (int)atomic_get(&fault),
                   (int)atomic_get(&submitted), (int)atomic_get(&completed),
                   (int)atomic_get(&rejected), (int)atomic_get(&busy),
                   (unsigned int)atomic_get(&leds));
#if NRF54LM20A_USB_DEBUG
            nrf54lm20a_usb_debug_printf("[ALIVE] v%s t=%ums cfg=%d speed=%s", NRF54LM20A_FW_VERSION,
                (unsigned int)now, (int)atomic_get(&configuration),
                usbd_bus_speed(&enum_usbd) == USBD_SPEED_HS ? "HS" : "FS");
            nrf54lm20a_usb_debug_printf("[HID] ready=%d sub=%u cb=%u rej=%u led=%02x",
                (int)atomic_get(&ready), (unsigned int)atomic_get(&submitted),
                (unsigned int)atomic_get(&completed), (unsigned int)atomic_get(&rejected),
                (unsigned int)atomic_get(&leds));
            nrf54lm20a_usb_debug_stats();
#if NRF54LM20A_MATRIX_GPIO
            nrf54lm20a_matrix_gpio_status();
#endif
#if NRF54LM20A_ENCODER_GPIO
            nrf54lm20a_encoder_gpio_status();
#endif
#if NRF54LM20A_KEYMAP_HID
            km_lab_status();
#endif
#endif
#if NRF54LM20A_RAW_API
            raw_api_hid_status();
#endif
#if NRF54LM20A_USB_DFU
            /* Keep power telemetry cadence unchanged; reduce repetitive diagnostic bursts while staging. */
            next_log = now + (dfu_usb_input_owned() ? 10000 : 2000);
#else
            next_log = now + 2000;
#endif
        }
        k_sleep(K_MSEC(5));
    }
}

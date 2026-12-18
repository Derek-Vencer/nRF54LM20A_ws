#ifndef NRF54LM20A_USB_DEBUG_HID_H
#define NRF54LM20A_USB_DEBUG_HID_H
#if NRF54LM20A_USB_DEBUG
/* Compatibility helper for tagged application diagnostics.
 * Uses printk -> deferred logger, not a second independent transport.
 * Formatting limit: 255 chars; transport records support up to 1024 bytes. */
void nrf54lm20a_usb_debug_printf(const char *fmt, ...);
int nrf54lm20a_usb_debug_register(void);
void nrf54lm20a_usb_debug_pump(void);
void nrf54lm20a_usb_debug_stats(void);
#else
#define nrf54lm20a_usb_debug_printf(...) ((void)0)
#endif
#endif

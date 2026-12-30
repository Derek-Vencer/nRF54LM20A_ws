#ifndef NRF54LM20A_WIRELESS_INPUT_H
#define NRF54LM20A_WIRELESS_INPUT_H
#include <stdbool.h>
#include <stdint.h>
void wireless_input_init(void);
void wireless_input_service(int64_t now, bool usb_configured);
bool wireless_input_vbus_present(void);
/* Positive evidence of absent USB, not an unknown input. */
bool wireless_input_vbus_absent(void);
bool wireless_input_usb_mode(void);
/* Validated slide-switch position, independent of VBUS. */
bool wireless_input_wireless_switch(void);
/* Raw PG level (active low); negative if unavailable. */
int wireless_input_pg_raw(void);
int wireless_input_chg_sense_raw(void);
int wireless_input_vbat_int_raw(void);
/* Raw GPOUT/ALARM input, never driven. */
int wireless_input_alarm_raw(void);
#endif

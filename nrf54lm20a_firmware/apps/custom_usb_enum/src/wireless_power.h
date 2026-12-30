#ifndef NRF54LM20A_WIRELESS_POWER_H
#define NRF54LM20A_WIRELESS_POWER_H
#include <stdint.h>
#include <stdbool.h>
#include "wireless_power_policy.h"
#include "power_telemetry_wire.h"
int wireless_power_soc(void);
bool wireless_power_dfu_allowed(void);
void wireless_power_dfu_diagnose(void);
void wireless_power_telemetry_read(uint8_t out[POWER_TELEMETRY_SIZE]);
void wireless_power_init(void);
bool wireless_power_transport_allowed(int64_t now);
void wireless_power_usb_removed_notify(void);
void wireless_power_abort_init(void);
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured);
#endif

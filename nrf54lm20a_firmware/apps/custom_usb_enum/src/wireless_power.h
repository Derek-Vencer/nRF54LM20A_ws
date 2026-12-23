#ifndef NRF54LM20A_WIRELESS_POWER_H
#define NRF54LM20A_WIRELESS_POWER_H
#include <stdint.h>
#include "wireless_power_policy.h"
#include "power_telemetry_wire.h"
void wireless_power_telemetry_read(uint8_t out[POWER_TELEMETRY_SIZE]);
void wireless_power_init(void);
void wireless_power_usb_removed_notify(void);
void wireless_power_abort_init(void);
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured);
#endif

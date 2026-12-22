#ifndef NRF54LM20A_WIRELESS_POWER_H
#define NRF54LM20A_WIRELESS_POWER_H
#include <stdint.h>
#include "wireless_power_policy.h"
void wireless_power_init(void);
void wireless_power_usb_removed_notify(void);
void wireless_power_abort_init(void);
void wireless_power_service(int64_t now, enum wl_supply_mode mode, bool usb_configured);
#endif

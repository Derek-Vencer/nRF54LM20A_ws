#ifndef NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#define NRF54LM20A_WIRELESS_U6_PACK_PROFILE_H
#include "wireless_u6_charge_control.h"
/* FT5936E2P: charge-current, minimum safe voltage, thermal/NTC
 * and timer compatibility not documented for this board. Keep off.
 * Do not change approved without manufacturer data and bench validation
 * with an independently verified healthy pack. The 0.888 V pack is
 * not a charge recovery candidate. */
static const struct u6_charge_profile u6_pack_profile = { .approved=false };
#endif

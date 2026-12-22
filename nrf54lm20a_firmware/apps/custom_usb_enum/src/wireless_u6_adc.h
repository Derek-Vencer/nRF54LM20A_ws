#ifndef NRF54LM20A_WIRELESS_U6_ADC_H
#define NRF54LM20A_WIRELESS_U6_ADC_H
#include <stdbool.h>
#include <stdint.h>

/* BQ25620 SLUSEG2D: continuous, 12-bit, no averaging.
 * Disable only unused ADC channels, not charger thermal protection. */
#define U6_ADC_CTRL 0x26u
#define U6_ADC_MASK 0x27u
#define U6_ADC_CONFIG 0x80u
#define U6_ADC_CHANNELS 0x06u
#define U6_ADC_SETTLE_MS 350
enum u6_adc_channel { U6_VBAT, U6_IBAT, U6_VSYS, U6_VBUS, U6_IBUS, U6_VPMID, U6_ADC_COUNT };
static const uint8_t u6_adc_regs[U6_ADC_COUNT] = {0x30,0x2a,0x32,0x2c,0x28,0x2e};
static inline bool u6_adc_decode(enum u6_adc_channel ch, uint16_t raw, int *value)
{
    int v;
    switch (ch) {
    case U6_IBUS:
        if (raw & 1u) return false;
        v=((int)(raw >> 1)-((raw & 0x8000u)?32768:0))*2;
        if (v < -4000 || v > 4000) return false;
        break;
    case U6_IBAT:
        if ((raw & 3u) || raw == 0x8000u) return false;
        v=((int)(raw >> 2)-((raw & 0x8000u)?16384:0))*4;
        if (v < -7500 || v > 4000) return false;
        break;
    case U6_VBUS:
    case U6_VPMID:
        if (raw & 0x8003u) return false;
        v=((int)(raw >> 2)*397+50)/100;
        if (v > 18000) return false;
        break;
    case U6_VBAT:
    case U6_VSYS:
        if (raw & 0xe001u) return false;
        v=((int)(raw >> 1)*199+50)/100;
        if (v > 5572) return false;
        break;
    default: return false;
    }
    *value=v;
    return true;
}
#endif

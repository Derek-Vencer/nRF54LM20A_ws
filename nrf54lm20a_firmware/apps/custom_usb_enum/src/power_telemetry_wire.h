#ifndef NRF54LM20A_POWER_TELEMETRY_WIRE_H
#define NRF54LM20A_POWER_TELEMETRY_WIRE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#define POWER_TELEMETRY_SIZE 32u
#define POWER_TELEMETRY_CMD 0x03u
/* FA 03 is shared with guarded Factory Reset. Only the zero-padded
 * read-only request belongs to power telemetry; NV 00/01 must reach keymap. */
static inline bool power_telemetry_request(const uint8_t *q,size_t len)
{
    if(!q||len<2u||len>POWER_TELEMETRY_SIZE||q[0]!=0xfau||q[1]!=POWER_TELEMETRY_CMD)
        return false;
    for(size_t i=2;i<len;++i)if(q[i]!=0u)return false;
    return true;
}
struct power_telemetry_sample {
    uint8_t mode, external, charging, valid;
    uint32_t t, adc_t;
    uint16_t u8v, u6v, vbus;
    int16_t u8i, u6i, ibus;
};
static inline void power_put16(uint8_t *p, uint16_t n)
{ p[0]=(uint8_t)n; p[1]=(uint8_t)(n>>8); }
static inline void power_put32(uint8_t *p, uint32_t n)
{ power_put16(p,(uint16_t)n); power_put16(p+2,(uint16_t)(n>>16)); }
static inline void power_telemetry_encode(uint8_t out[POWER_TELEMETRY_SIZE],
                                           const struct power_telemetry_sample *s)
{
    memset(out,0,POWER_TELEMETRY_SIZE);
    memcpy(out,"PWR\x01",4);
    if(!s)return;
    out[4]=s->mode; out[5]=s->external; out[6]=s->charging; out[7]=s->valid;
    power_put32(out+8,s->t); power_put32(out+12,s->adc_t);
    power_put16(out+16,s->u8v); power_put16(out+18,(uint16_t)s->u8i);
    power_put16(out+20,s->u6v); power_put16(out+22,(uint16_t)s->u6i);
    power_put16(out+24,s->vbus); power_put16(out+26,(uint16_t)s->ibus);
}
#endif

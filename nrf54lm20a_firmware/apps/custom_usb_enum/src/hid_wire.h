#ifndef NRF54LM20A_HID_WIRE_H
#define NRF54LM20A_HID_WIRE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define KM_WIRE_REPORT_BYTES 30u
#define KM_WIRE_BOOT_BYTES 8u
#define KM_WIRE_MEDIA_BYTES 3u
#define KM_WIRE_KEYS 220u
#define KM_WIRE_LIMIT 6u
/* Canonical keyboard: ID 1, modifier byte, usages 04..DF as 220 bits.
 * Canonical Consumer: ID 2, 16-bit usage. In-place conversion is safe.
 * Return 0 for a report not permitted by the current protocol. */
static inline unsigned int km_wire_format(const uint8_t *src,unsigned int n,
                                           uint8_t *out,bool boot,bool nkro)
{
    if(n==KM_WIRE_MEDIA_BYTES&&src[0]==2u){
        if(boot)return 0;
        memmove(out,src,n);return n;
    }
    if(n!=KM_WIRE_REPORT_BYTES||src[0]!=1u)return 0;
    if(!boot&&nkro){memmove(out,src,n);return n;}
    uint8_t keys[KM_WIRE_LIMIT]={0},mods=src[1];
    unsigned int count=0;
    for(unsigned int bit=0;bit<KM_WIRE_KEYS;++bit){
        if(src[2u+bit/8u]&(uint8_t)(1u<<(bit%8u))){
            if(count<KM_WIRE_LIMIT)keys[count]=(uint8_t)(bit+4u);
            ++count;
        }
    }
    if(boot){
        memset(out,0,KM_WIRE_BOOT_BYTES);out[0]=mods;
        if(count>KM_WIRE_LIMIT)memset(out+2,1,KM_WIRE_LIMIT); /* ErrorRollOver */
        else memcpy(out+2,keys,KM_WIRE_LIMIT);
        return KM_WIRE_BOOT_BYTES;
    }
    memset(out,0,KM_WIRE_REPORT_BYTES);out[0]=1;out[1]=mods;
    /* Deterministic six lowest distinct held usages. Modifiers do not count. */
    for(unsigned int i=0;i<KM_WIRE_LIMIT&&i<count;++i){
        unsigned int bit=(unsigned int)keys[i]-4u;
        out[2u+bit/8u]|=(uint8_t)(1u<<(bit%8u));
    }
    return KM_WIRE_REPORT_BYTES;
}
#endif

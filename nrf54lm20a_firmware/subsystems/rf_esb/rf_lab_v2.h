/* Portable engineering command settings and exact 0..999 sequence bitmap.
 * No actual key reports, pairing, authentication or production RF protocol. */
#ifndef NRF54LM20A_RF_LAB_V2_H
#define NRF54LM20A_RF_LAB_V2_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define RF_LAB_COUNT 1000u
#define RF_LAB_BITMAP_BYTES 125u
#define RF_LAB_PAGE_BYTES 25u
#define RF_LAB_PAGES 5u
struct rf_lab_cfg {uint8_t channel,phy,noack;int8_t power;};
static inline struct rf_lab_cfg rf_lab_cfg_read(const uint8_t q[32])
{ return (struct rf_lab_cfg){q[5],q[6],q[7],(int8_t)q[8]}; }
static inline bool rf_lab_request_valid(const uint8_t q[32],bool ptx)
{
    unsigned op=q[4],first=5;
    if(op>(ptx?4u:3u))return false;
    if(op==1){
        struct rf_lab_cfg c=rf_lab_cfg_read(q);
        if(c.channel<2||c.channel>80||(c.phy!=1&&c.phy!=2)||c.noack>1||
           (c.power!=0&&c.power!=-4&&c.power!=-8))return false;
        first=9;
    } else if(op==3){if(q[5]>=RF_LAB_PAGES)return false;first=6;}
    for(unsigned i=first;i<32;i++)if(q[i])return false;
    return true;
}
static inline bool rf_lab_mark(uint8_t *b,unsigned seq)
{
    if(seq>=RF_LAB_COUNT)return false;
    uint8_t mask=(uint8_t)(1u<<(seq%8u));
    bool new_bit=(b[seq/8u]&mask)==0;
    b[seq/8u]|=mask;
    return new_bit;
}
static inline void rf_lab_bitmap_reply(uint8_t out[32],const char tag[4],
                                      unsigned page,const uint8_t *b)
{
    memset(out,0,32);memcpy(out,tag,4);out[4]=(uint8_t)page;out[5]=RF_LAB_PAGES;
    if(page<RF_LAB_PAGES)memcpy(out+7,b+page*RF_LAB_PAGE_BYTES,RF_LAB_PAGE_BYTES);
}
#endif

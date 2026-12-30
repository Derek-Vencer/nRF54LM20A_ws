/* RFS1 diagnostic response shared by RF keyboard and dongle.
 * Transport integration must only set CHANNEL_VALID after esb_set_rf_channel
 * succeeds. No actual radio claims are made by this portable codec. */
#ifndef NRF54LM20A_RF_STATUS_H
#define NRF54LM20A_RF_STATUS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define RF_STATUS_SIZE 32u
#define RF_STATUS_CHANNEL_VALID 0x01u
#define RF_STATUS_ACTIVE 0x02u
#define RF_STATUS_AUTHENTICATED 0x04u
#define RF_STATUS_RSSI_VALID 0x08u
#define RF_STATUS_COUNTERS_VALID 0x10u
#define RF_STATUS_FLAGS 0x1fu
/* Conservative engineering range; not regional certification. */
#define RF_STATUS_CH_MIN 2u
#define RF_STATUS_CH_MAX 80u
#define RF_STATUS_CH_UNKNOWN 255u
#define RF_STATUS_AGE_UNKNOWN UINT32_MAX

struct rf_status {
    uint8_t flags,channel,phy_mbps;
    int8_t rssi_dbm;
    uint32_t tx,rx,ack,retry,rx_age_ms;
};

static inline void rf_status_put16(uint8_t *p,uint16_t v)
{ p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static inline void rf_status_put32(uint8_t *p,uint32_t v)
{ for(unsigned int i=0;i<4u;i++)p[i]=(uint8_t)(v>>(8u*i)); }

static inline bool rf_status_valid(const struct rf_status *s)
{
    if(!s||(s->flags&~RF_STATUS_FLAGS))return false;
    bool configured=(s->flags&RF_STATUS_CHANNEL_VALID)!=0;
    bool active=(s->flags&RF_STATUS_ACTIVE)!=0;
    bool rssi=(s->flags&RF_STATUS_RSSI_VALID)!=0;
    if(configured){
        if(s->channel<RF_STATUS_CH_MIN||s->channel>RF_STATUS_CH_MAX||
           s->phy_mbps!=2u)return false;
    }else if(s->channel!=RF_STATUS_CH_UNKNOWN||s->phy_mbps)return false;
    if(active&&!configured)return false;
    if((s->flags&RF_STATUS_AUTHENTICATED)&&!active)return false;
    if(rssi){
        if(!active||s->rssi_dbm>0||s->rssi_dbm<-127||
           s->rx_age_ms==RF_STATUS_AGE_UNKNOWN)return false;
    }else if(s->rssi_dbm||s->rx_age_ms!=RF_STATUS_AGE_UNKNOWN)return false;
    if(!(s->flags&RF_STATUS_COUNTERS_VALID)&&(s->tx||s->rx||s->ack||s->retry))
        return false;
    return true;
}

static inline bool rf_status_encode(const struct rf_status *s,uint8_t out[RF_STATUS_SIZE])
{
    if(!out||!rf_status_valid(s))return false;
    memset(out,0,RF_STATUS_SIZE);
    memcpy(out,"RFS1",4);
    out[4]=s->flags;out[5]=s->channel;
    if(s->flags&RF_STATUS_CHANNEL_VALID)
        rf_status_put16(out+6,(uint16_t)(2400u+s->channel));
    out[8]=(uint8_t)s->rssi_dbm;out[9]=s->phy_mbps;
    rf_status_put32(out+12,s->tx);rf_status_put32(out+16,s->rx);
    rf_status_put32(out+20,s->ack);rf_status_put32(out+24,s->retry);
    rf_status_put32(out+28,s->rx_age_ms);
    return true;
}
#endif

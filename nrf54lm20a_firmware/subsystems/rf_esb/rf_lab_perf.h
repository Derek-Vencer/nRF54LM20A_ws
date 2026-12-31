/* RF performance V3 extensions; legacy V2 status and bitmap unchanged. */
#ifndef NRF54LM20A_RF_LAB_PERF_H
#define NRF54LM20A_RF_LAB_PERF_H
#include "rf_lab_v2.h"
/* Raw event->tx_attempts values: 1,2,3,4, other (including 0).
 * Keep success/failure separate. Bounded by RF_LAB_COUNT.
 */
struct rf_perf_hist { uint16_t ok[5], fail[5]; };
static inline void rf_perf_hist_add(struct rf_perf_hist *h,bool ok,uint32_t attempts)
{
    unsigned bin=attempts>=1 && attempts<=4 ? attempts-1 : 4;
    (ok?h->ok:h->fail)[bin]++;
}
struct rf_perf_rssi {
    uint32_t n;
    int32_t min,max,sum;
    uint32_t squares;
};
/* ESB payload.rssi raw; no calibration, sign conversion or dBm claim. */
static inline void rf_perf_rssi_add(struct rf_perf_rssi *s,int8_t raw)
{
    int32_t v=raw;
    if(!s->n || v<s->min)s->min=v;
    if(!s->n || v>s->max)s->max=v;
    s->n++;s->sum+=v;s->squares+=(uint32_t)(v*v);
}
static inline bool rf_perf_request_valid(const uint8_t q[32],bool ptx)
{
    if(q[4]!=(ptx?5u:4u))return rf_lab_request_valid(q,ptx);
    for(unsigned i=5;i<32;i++)if(q[i])return false;
    return true;
}
#endif

#ifndef NRF54LM20A_RF_PTX_BUSY_H
#define NRF54LM20A_RF_PTX_BUSY_H
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#define RF_BUSY_MAX_RETRIES 25u
enum rf_ptx_site {
    RF_SITE_NONE, RF_SITE_INIT, RF_SITE_IDLE, RF_SITE_ENCODE, RF_SITE_WRITE,
    RF_SITE_WAIT_EVENT, RF_SITE_EVENT, RF_SITE_FLUSH, RF_SITE_DEADLINE, RF_SITE_CANCEL
};
struct rf_busy_stats {
    uint32_t busy, recovered, failed, idle, flush, write, failure_site;
};
/* A busy episode is one operation, NOT each poll. Write is never retried. */
static inline void rf_busy_record(struct rf_busy_stats *s,enum rf_ptx_site site,int rc)
{
    s->busy++;
    if(rc)s->failed++;else s->recovered++;
    if(site==RF_SITE_IDLE)s->idle++;
    else if(site==RF_SITE_FLUSH)s->flush++;
    else if(site==RF_SITE_WRITE)s->write++;
}
/* 'step' must be safe to retry on EBUSY; 'pause' enforces cancellation/deadline. */
static inline int rf_busy_retry(int (*step)(void),int (*pause)(void *),void *ctx,bool *saw_busy)
{
    *saw_busy=false;
    for(unsigned retries=0;;retries++){
        int rc=step();
        if(rc!=-EBUSY)return rc;
        *saw_busy=true;
        if(retries==RF_BUSY_MAX_RETRIES)return rc;
        rc=pause(ctx);
        if(rc)return rc;
    }
}
#endif

#ifndef NRF54LM20A_FACTORY_REQUEST_H
#define NRF54LM20A_FACTORY_REQUEST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>

/* Require exact guard and zero padding; reject malformed reports without mutation. */
static inline bool factory_guard(const uint8_t *q,size_t len)
{
    if(!q||len<5u||len>32u||q[0]!=0xfau||q[1]!=3u||q[2]!='N'||q[3]!='V')
        return false;
    for(size_t i=5;i<len;++i)if(q[i]!=0u)return false;
    return true;
}
/* NV 00 is read-only; never pass it to the destructive operation. */
static inline bool factory_probe_request(const uint8_t *q,size_t len)
{
    return factory_guard(q,len)&&q[4]==0u;
}

/* Explicit extension guard: legacy FA 03 cannot reset settings.
 * Caller sends an NV reply even on refusal; zero permits one reset. */
static inline int factory_request_status(const uint8_t *q,size_t len,bool allowed,bool idle)
{
    if(!factory_guard(q,len)||q[4]!=1u)
        return -EINVAL;
    return allowed&&idle?0:-EBUSY;
}
#endif

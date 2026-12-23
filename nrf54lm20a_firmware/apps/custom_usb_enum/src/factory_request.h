#ifndef NRF54LM20A_FACTORY_REQUEST_H
#define NRF54LM20A_FACTORY_REQUEST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>

/* NV 00 is read-only; never pass it to the destructive operation. */
static inline bool factory_probe_request(const uint8_t *q,size_t len)
{
    return q&&len>=5u&&q[0]==0xfau&&q[1]==3u&&q[2]=='N'&&q[3]=='V'&&q[4]==0u;
}

/* Explicit extension guard: legacy FA 03 cannot reset settings.
 * Caller sends an NV reply even on refusal; zero permits one reset. */
static inline int factory_request_status(const uint8_t *q,size_t len,bool allowed,bool idle)
{
    if(!q||len<5u||q[0]!=0xfau||q[1]!=3u||q[2]!='N'||q[3]!='V'||q[4]!=1u)
        return -EINVAL;
    return allowed&&idle?0:-EBUSY;
}
#endif

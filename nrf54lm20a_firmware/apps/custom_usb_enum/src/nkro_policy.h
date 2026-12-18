#ifndef NRF54LM20A_NKRO_POLICY_H
#define NRF54LM20A_NKRO_POLICY_H
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#define NKRO_NV_BYTES 6u
/* One device-wide preference. Only a successful verified durable write
 * changes effective mode; request from key scan is just a RAM intent. */
struct nkro_policy {bool enabled,target,pending,saved;int rc;};
static inline void nkro_policy_init(struct nkro_policy *p,bool enabled,int rc)
{
    *p=(struct nkro_policy){enabled,enabled,false,rc==0,rc};
}
static inline void nkro_policy_request(struct nkro_policy *p,bool enabled)
{
    p->target=enabled;p->pending=enabled!=p->enabled||!p->saved;p->rc=0;
}
static inline void nkro_policy_toggle(struct nkro_policy *p)
{
    nkro_policy_request(p,!(p->pending?p->target:p->enabled));
}
static inline void nkro_policy_complete(struct nkro_policy *p,int rc)
{
    if(!p->pending||rc==-EBUSY)return;
    p->pending=false;p->rc=rc;
    if(!rc){p->enabled=p->target;p->saved=true;}
}
static inline void nkro_nv_encode(uint8_t out[NKRO_NV_BYTES],uint32_t epoch,bool enabled)
{
    out[0]=1;for(unsigned int i=0;i<4;++i)out[i+1]=(uint8_t)(epoch>>(8u*i));
    out[5]=(uint8_t)enabled;
}
static inline int nkro_nv_decode(const uint8_t in[NKRO_NV_BYTES],uint32_t *epoch,bool *enabled)
{
    if(in[0]!=1u||in[5]>1u)return -EINVAL;
    uint32_t e=0;for(unsigned int i=0;i<4;++i)e|=(uint32_t)in[1+i]<<(8u*i);
    if(!e)return -EINVAL;
    *epoch=e;*enabled=in[5]!=0u;return 0;
}
#endif

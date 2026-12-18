#include "profile_keymap.h"
#include <errno.h>
#include <string.h>

static const uint8_t empty[KM_SOCD_BYTES]={0,0,0,0,0,0,0,0,KM_SOCD_DISABLE};
static bool endpoint_valid(const uint8_t *e)
{
    /* R16/S0..3 are reserved rotary slots, not physical switches. */
    return e[0]>=1&&e[0]<=KM_PROFILES&&e[1]<KM_LAYERS&&
           e[2]<NRF54LM20A_MATRIX_R&&e[3]<NRF54LM20A_MATRIX_S&&
           !(e[2]==16u&&e[3]<4u);
}
static bool group_valid(const uint8_t *g)
{
    if(g[8]>KM_SOCD_DISABLE)return false;
    if(!memcmp(g,empty,KM_SOCD_BYTES))return true;
    return endpoint_valid(g)&&endpoint_valid(g+4)&&
           (g[2]!=g[6]||g[3]!=g[7]);
}
static bool overlap(const uint8_t *a,const uint8_t *b)
{
    if(a[8]==KM_SOCD_DISABLE||b[8]==KM_SOCD_DISABLE)return false;
    return !memcmp(a,b,4)||!memcmp(a,b+4,4)||
           !memcmp(a+4,b,4)||!memcmp(a+4,b+4,4);
}
void km_socd_reset(struct km_socd *s)
{
    memset(s->context,0xff,sizeof(s->context));
    memset(s->order,0,sizeof(s->order));s->epoch=0;
}
void km_socd_init(struct km_socd *s)
{
    memset(s,0,sizeof(*s));
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i)memcpy(s->groups[i],empty,KM_SOCD_BYTES);
    km_socd_reset(s);
}
bool km_socd_table_valid(const uint8_t *data)
{
    if(!data)return false;
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i){
        const uint8_t *g=data+i*KM_SOCD_BYTES;
        if(!group_valid(g))return false;
        if(g[8]==KM_SOCD_DISABLE)continue;
        for(unsigned int j=0;j<i;++j)
            if(overlap(g,data+j*KM_SOCD_BYTES))return false;
    }
    return true;
}
bool km_socd_present(const struct km_socd *s)
{
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i)
        if(memcmp(s->groups[i],empty,KM_SOCD_BYTES))return true;
    return false;
}
static bool held(const struct km_state *k)
{
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        if(k->previous.s[s])return true;
    return false;
}
int km_socd_set(struct km_state *k,unsigned int group,const uint8_t data[KM_SOCD_BYTES])
{
    if(!k||!data||group>=KM_SOCD_GROUPS||!group_valid(data))return -EINVAL;
    if(held(k))return -EBUSY;
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i)
        if(i!=group&&overlap(data,k->socd.groups[i]))return -EEXIST;
    if(memcmp(k->socd.groups[group],data,KM_SOCD_BYTES)){
        memcpy(k->socd.groups[group],data,KM_SOCD_BYTES);++k->socd.revision;
    }
    return 0;
}
int km_socd_clear(struct km_state *k,unsigned int group)
{
    if(!k||(group>=KM_SOCD_GROUPS&&group!=KM_SOCD_ALL))return -EINVAL;
    if(held(k))return -EBUSY;
    if(group!=KM_SOCD_ALL)return km_socd_set(k,group,empty);
    if(km_socd_present(&k->socd)){
        for(unsigned int i=0;i<KM_SOCD_GROUPS;++i)memcpy(k->socd.groups[i],empty,KM_SOCD_BYTES);
        ++k->socd.revision;
    }
    return 0;
}
void km_socd_latch(struct km_state *k,unsigned int r,unsigned int s)
{
    unsigned int l=(k->layers&4u)?2u:(k->layers&2u)?1u:0u;
    k->socd.context[s][r]=(uint8_t)(k->profile*KM_LAYERS+l);
    k->socd.order[s][r]=k->socd.epoch;
}
static bool eligible(const struct km_state *k,const uint8_t *e)
{
    if(!endpoint_valid(e))return false;
    unsigned int r=e[2],s=e[3];
    km_action a=k->held[s][r];
    return a>=4&&a<=0xe7&&
           k->socd.context[s][r]==(e[0]-1u)*KM_LAYERS+e[1];
}
uint8_t km_socd_state(const struct km_state *k,unsigned int group)
{
    if(!k||group>=KM_SOCD_GROUPS)return 0;
    const uint8_t *g=k->socd.groups[group];
    bool a=eligible(k,g),b=eligible(k,g+4);
    uint8_t in=(a?1u:0u)|(b?2u:0u),out=in;
    if(in==3u){
        switch(g[8]){
        case KM_SOCD_LAST:
            /* Same debounced scan has no chronological distinction: B wins. */
            out=k->socd.order[g[3]][g[2]]>k->socd.order[g[7]][g[6]]?1u:2u;
            break;
        case KM_SOCD_PRIMARY:out=1u;break;
        case KM_SOCD_SECONDARY:out=2u;break;
        case KM_SOCD_NEUTRAL:out=0u;break;
        default:break;
        }
    }
    return (uint8_t)(in|(out<<2));
}
void km_socd_filter(const struct km_state *k,struct nrf54lm20a_matrix_frame *suppressed)
{
    memset(suppressed,0,sizeof(*suppressed));
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i){
        const uint8_t *g=k->socd.groups[i];
        if(g[8]>=KM_SOCD_DISABLE)continue;
        uint8_t flags=km_socd_state(k,i);
        if((flags&3u)!=3u)continue;
        if(!(flags&4u))suppressed->s[g[3]]|=UINT32_C(1)<<g[2];
        if(!(flags&8u))suppressed->s[g[7]]|=UINT32_C(1)<<g[6];
    }
}

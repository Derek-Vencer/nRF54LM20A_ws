#include "mod_tap.h"
#include <errno.h>
#include <string.h>
static const uint8_t empty[KM_MT_ENTRY]={0};
static uint16_t be16(const uint8_t *p){return (uint16_t)(((uint16_t)p[0]<<8)|p[1]);}
static uint16_t term(const uint8_t *p){return (uint16_t)(p[8]|((uint16_t)p[9]<<8));}
static bool usage(uint16_t a){return a>=4u&&a<=0xe7u;}
static bool entry_valid(const uint8_t *p)
{
    if(!memcmp(p,empty,sizeof(empty)))return true;
    return p[0]>=1&&p[0]<=KM_PROFILES&&p[1]<KM_LAYERS&&
        p[2]<NRF54LM20A_MATRIX_R&&p[3]<NRF54LM20A_MATRIX_S&&!(p[2]==16u&&p[3]<4u)&&
        usage(be16(p+4))&&usage(be16(p+6))&&term(p)>=KM_MT_MIN_MS&&term(p)<=KM_MT_MAX_MS&&p[10]<=1;
}
bool km_mt_conflict(const struct km_mt_table *t,const uint8_t e[4])
{
    for(unsigned int i=0;i<KM_MT_COUNT;++i)
        if(t->slots[i][0]&&!memcmp(t->slots[i],e,4))return true;
    return false;
}
bool km_mt_socd_conflict(const struct km_state *k,const uint8_t e[4])
{
    for(unsigned int i=0;i<KM_SOCD_GROUPS;++i){
        const uint8_t *g=k->socd.groups[i];
        if(g[8]<KM_SOCD_DISABLE&&(!memcmp(g,e,4)||!memcmp(g+4,e,4)))return true;
    }
    return false;
}
static bool table_bytes_valid(const uint8_t *data)
{
    for(unsigned int i=0;i<KM_MT_COUNT;++i){
        const uint8_t *e=data+i*KM_MT_ENTRY;
        if(!entry_valid(e))return false;
        if(!e[0])continue;
        for(unsigned int j=0;j<i;++j)if(!memcmp(e,data+j*KM_MT_ENTRY,4))return false;
    }
    return true;
}
bool km_mt_table_valid(const struct km_mt_table *t)
{
    return t&&table_bytes_valid((const uint8_t *)t->slots);
}
void km_mt_init(struct km_modtap *m){memset(m,0,sizeof(*m));}
void km_mt_reset(struct km_modtap *m)
{
    memset(m->key,0,sizeof(m->key));m->tap_count=m->pending=0;km_tg_reset(&m->toggle);
}
int km_mt_find(const struct km_modtap *m,const struct km_state *k,unsigned int r,unsigned int s)
{
    if(!m)return -1;
    uint8_t e[4]={(uint8_t)(k->profile+1u),(uint8_t)((k->layers&4u)?2u:(k->layers&2u)?1u:0u),
                 (uint8_t)r,(uint8_t)s};
    for(unsigned int i=0;i<KM_MT_COUNT;++i){
        if(memcmp(m->config.slots[i],e,4))continue;
        /* Older firmware can configure SOCD after downgrade; SOCD wins on
         * re-upgrade rather than combining conflicting behavior engines. */
        return km_mt_socd_conflict(k,e)?-1:(int)i;
    }
    return -1;
}
km_action km_mt_down(struct km_modtap *m,unsigned int i,unsigned int r,unsigned int s,uint32_t now,bool other)
{
    struct km_mt_key *v=&m->key[s][r];const uint8_t *e=m->config.slots[i];
    v->index=(uint8_t)i;v->since=now;
    if(other&&e[10]){v->phase=2;++m->held;return be16(e+4);}
    v->phase=1;++m->pending;return KM_NONE;
}
void km_mt_up(struct km_modtap *m,unsigned int r,unsigned int s,uint32_t now)
{
    if(!m)return;
    struct km_mt_key *v=&m->key[s][r];
    if(v->phase==1){
        const uint8_t *e=m->config.slots[v->index];
        /* A delayed scan may reach release before a due hold tick. */
        bool late=now-v->since>=term(e);
        if(m->tap_count<sizeof(m->taps)){
            m->taps[m->tap_count++]=(uint8_t)be16(e+(late?4:6));
            if(late){++m->late;++m->held;}else ++m->clicked;
        }else ++m->skipped;
        --m->pending;
    }
    v->phase=0;
}
void km_mt_promote(struct km_modtap *m,struct km_state *k,const struct nrf54lm20a_matrix_frame *f,uint32_t now,bool other)
{
    if(!m||!m->pending)return;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
            struct km_mt_key *v=&m->key[s][r];
            if(v->phase!=1||!(f->s[s]&(UINT32_C(1)<<r)))continue;
            const uint8_t *e=m->config.slots[v->index];
            if(now-v->since<term(e)&&!(other&&e[10]))continue;
            k->held[s][r]=be16(e+4);v->phase=2;--m->pending;++m->held;
        }
}
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void put32(uint8_t *p,uint32_t v){for(unsigned int i=0;i<4;++i)p[i]=(uint8_t)(v>>(8u*i));}
static uint32_t crc32(const uint8_t *p,size_t n)
{
    uint32_t v=UINT32_C(0xffffffff);
    while(n--){v^=*p++;for(unsigned int i=0;i<8;++i)v=(v>>1)^((v&1u)?UINT32_C(0xedb88320):0u);}
    return ~v;
}
int km_mt_encode(const struct km_mt_table *t,uint32_t epoch,uint8_t *out,size_t len)
{
    if(!epoch||!out||len!=KM_MT_RECORD_SIZE||!km_mt_table_valid(t))return -EINVAL;
    memcpy(out,"MTP1",4);put32(out+4,epoch);
    memcpy(out+8,t->slots,sizeof(t->slots));put32(out+len-4,crc32(out,len-4));
    return 0;
}
int km_mt_decode(struct km_mt_table *t,uint32_t *epoch,const uint8_t *in,size_t len)
{
    if(!t||!epoch||!in||len!=KM_MT_RECORD_SIZE||memcmp(in,"MTP1",4)||
       !le32(in+4)||le32(in+len-4)!=crc32(in,len-4)||!table_bytes_valid(in+8))return -EINVAL;
    memcpy(t->slots,in+8,sizeof(t->slots));*epoch=le32(in+4);return 0;
}
int km_mt_api(struct km_modtap *m,const struct km_state *k,const uint8_t *q,size_t len,uint8_t out[32],
              bool idle,bool storage,km_mt_save_fn save,void *ctx)
{
    if(!m||!k||!q||!out||len<2||len>32||q[0]!=0xfa||q[1]<KM_MT_GET||q[1]>KM_MT_INFO)return -EINVAL;
    memset(out,0,32);out[0]='M';out[1]='T';out[2]=1;out[3]=q[1];
    unsigned int i=len>=3?q[2]:255;out[4]=(uint8_t)i;
    if(q[1]==KM_MT_INFO){
        out[6]=KM_MT_COUNT;
        for(unsigned int j=0;j<KM_MT_COUNT;++j)if(m->config.slots[j][0])++out[7];
        out[8]=storage?1:0;out[9]=(uint8_t)m->pending;
        put32(out+10,m->clicked);put32(out+14,m->held);put32(out+18,m->late);put32(out+22,m->skipped);
        return 1;
    }
    out[5]=1;
    if(len<3||(i>=KM_MT_COUNT&&!(q[1]==KM_MT_CLEAR&&i==255)))return 1;
    if(q[1]==KM_MT_GET){
        memcpy(out+6,m->config.slots[i],KM_MT_ENTRY);out[5]=0;
        return 1;
    }
    if(!idle){out[5]=3;return 1;}
    if(!storage||!save){out[5]=4;return 1;}
    m->stage=m->config;
    if(q[1]==KM_MT_SET){
        if(len<3u+KM_MT_ENTRY||!entry_valid(q+3)||!q[3])return 1;
        if(km_mt_socd_conflict(k,q+3)||km_tg_conflict(&m->toggle.config,q+3)){out[5]=2;return 1;}
        for(unsigned int j=0;j<KM_MT_COUNT;++j)
            if(j!=i&&!memcmp(m->stage.slots[j],q+3,4)){out[5]=2;return 1;}
        memcpy(m->stage.slots[i],q+3,KM_MT_ENTRY);
    }else if(i==255)memset(&m->stage,0,sizeof(m->stage));
    else memset(m->stage.slots[i],0,KM_MT_ENTRY);
    /* Explicit Clear All also repairs an invalid saved overlay. */
    if(i==255||memcmp(&m->stage,&m->config,sizeof(m->stage))){
        if(save(ctx,&m->stage)<0){out[5]=4;return 1;}
        m->config=m->stage;
    }
    out[5]=0;
    if(i<KM_MT_COUNT)memcpy(out+6,m->config.slots[i],KM_MT_ENTRY);
    return 1;
}

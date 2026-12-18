#include "macro_engine.h"
#include <errno.h>
#include <string.h>
static uint16_t le16(const uint8_t *p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static uint32_t le32(const uint8_t *p)
{
    uint32_t v=0;for(unsigned int i=0;i<4;++i)v|=(uint32_t)p[i]<<(8u*i);return v;
}
static void put32(uint8_t *p,uint32_t v){for(unsigned int i=0;i<4;++i)p[i]=(uint8_t)(v>>(8u*i));}
static uint32_t crc(const uint8_t *p,size_t n)
{
    uint32_t v=UINT32_C(0xffffffff);
    while(n--){v^=*p++;for(unsigned int i=0;i<8;++i)v=(v>>1)^((v&1u)?UINT32_C(0xedb88320):0u);}
    return ~v;
}
bool km_macro_step_valid(const uint8_t s[6])
{
    if(!s||s[0]>1||s[3]>2)return false;
    uint16_t a=le16(s+4);
    return s[3]==0?a==0:((a>=4&&a<=0xe7)||km_consumer_bit(a)>=0);
}
bool km_macro_slot_valid(const struct km_macro_slot *s)
{
    if(!s||s->count>KM_MACRO_STEPS)return false;
    for(unsigned int i=0;i<s->count;++i)if(!km_macro_step_valid(s->steps[i]))return false;
    return true;
}
void km_macro_init(struct km_macro *m)
{
    memset(m,0,sizeof(*m));m->active=m->editing=KM_MACRO_IDLE;
}
void km_macro_cancel(struct km_macro *m)
{
    if(m->active!=KM_MACRO_IDLE)++m->cancelled;
    m->active=KM_MACRO_IDLE;m->pos=0;m->media=0;memset(&m->keys,0,sizeof(m->keys));
}
void km_macro_reset(struct km_macro *m)
{
    km_macro_cancel(m);m->editing=KM_MACRO_IDLE;
}
static unsigned int delay(struct km_macro *m,const uint8_t *s)
{
    uint32_t n=le16(s+1);
    if(!s[0])return n;
    /* Non-cryptographic bounded jitter. No busy-wait or sleep. */
    uint32_t x=m->rng;x^=x<<13;x^=x>>17;x^=x<<5;m->rng=x;
    return (unsigned int)(((uint64_t)x*(n+1u))>>32);
}
bool km_macro_start(struct km_macro *m,unsigned int index,int64_t now,uint32_t seed)
{
    if(index>=KM_MACRO_COUNT||m->active!=KM_MACRO_IDLE||m->editing!=KM_MACRO_IDLE||
       !m->slots[index].count||!km_macro_slot_valid(&m->slots[index])){
        ++m->skipped;return false;
    }
    m->active=(uint8_t)index;m->pos=0;m->rng=seed?seed:1u;
    m->due_ms=now+delay(m,m->slots[index].steps[0]);++m->started;return true;
}
bool km_macro_tick(struct km_macro *m,int64_t now)
{
    if(m->editing!=KM_MACRO_IDLE&&now>=m->edit_deadline)m->editing=KM_MACRO_IDLE;
    if(m->active==KM_MACRO_IDLE||now<m->due_ms)return false;
    const struct km_macro_slot *slot=&m->slots[m->active];
    if(m->pos>=slot->count){
        m->active=KM_MACRO_IDLE;m->pos=0;m->media=0;memset(&m->keys,0,sizeof(m->keys));
        ++m->completed;return true;
    }
    const uint8_t *s=slot->steps[m->pos++];
    uint16_t a=le16(s+4);
    if(s[3]){
        uint32_t bit;uint32_t *word;
        if(a>=4&&a<=0xe7){bit=UINT32_C(1)<<(a%32u);word=&m->keys.bits[a/32u];}
        else{
            int b=km_consumer_bit(a);
            if(b<0){km_macro_cancel(m);return true;}
            bit=UINT32_C(1)<<b;word=&m->media;
        }
        if(s[3]==1)*word|=bit;else *word&=~bit;
    }
    /* Last step remains visible for at least one service/USB completion. */
    m->due_ms=now+(m->pos<slot->count?delay(m,slot->steps[m->pos]):1u);
    return true;
}
void km_macro_merge(const struct km_macro *m,struct km_output *out)
{
    for(unsigned int i=0;i<8;++i)out->keys.bits[i]|=m->keys.bits[i];
    out->media|=m->media;
}
int km_macro_encode(const struct km_macro_slot *s,unsigned int index,uint32_t epoch,uint8_t *out,size_t cap)
{
    if(!out||!epoch||index>=KM_MACRO_COUNT||!km_macro_slot_valid(s))return -EINVAL;
    size_t n=12u+(size_t)s->count*6u;
    if(cap<n+4u)return -ENOSPC;
    memcpy(out,"MAC1",4);put32(out+4,epoch);out[8]=(uint8_t)index;out[9]=s->count;out[10]=out[11]=0;
    memcpy(out+12,s->steps,n-12u);put32(out+n,crc(out,n));return (int)(n+4u);
}
int km_macro_decode(struct km_macro_slot *s,unsigned int index,uint32_t *epoch,const uint8_t *in,size_t len)
{
    if(!s||!epoch||!in||len<16u||len>KM_MACRO_RECORD_MAX||index>=KM_MACRO_COUNT||
       memcmp(in,"MAC1",4)||!le32(in+4)||in[8]!=index||in[9]>KM_MACRO_STEPS||
       in[10]||in[11]||len!=16u+(size_t)in[9]*6u||le32(in+len-4u)!=crc(in,len-4u))return -EINVAL;
    for(unsigned int i=0;i<in[9];++i)if(!km_macro_step_valid(in+12u+6u*i))return -EINVAL;
    memset(s,0,sizeof(*s));s->count=in[9];memcpy(s->steps,in+12,len-16u);*epoch=le32(in+4);return 0;
}
/* status 0 OK, 1 invalid, 2 no matching transaction, 3 busy, 4 storage. */
static uint8_t commit(struct km_macro *m,unsigned int i,const struct km_macro_slot *s,
                      bool idle,km_macro_save_fn save,void *ctx)
{
    if(!idle||m->active!=KM_MACRO_IDLE)return 3;
    if(!km_macro_slot_valid(s))return 1;
    if(!save||save(ctx,i,s)<0)return 4;
    m->slots[i]=*s;return 0;
}
int km_macro_api(struct km_macro *m,const uint8_t *q,size_t len,uint8_t out[32],
                 bool idle,int64_t now,km_macro_save_fn save,void *ctx)
{
    if(!m||!q||!out||len<2||len>32||q[0]!=0xfa||q[1]<0xa0||q[1]>0xa5)return -EINVAL;
    if(m->editing!=KM_MACRO_IDLE&&now>=m->edit_deadline)m->editing=KM_MACRO_IDLE;
    memset(out,0,32);out[0]=0xfa;out[1]=q[1];unsigned int i=len>=3?q[2]:255;
    out[2]=(uint8_t)i;
    if(q[1]==KM_MACRO_CMD_STATUS){
        if(i==1)km_macro_cancel(m);
        out[3]=m->active;out[4]=m->pos;
        out[5]=m->active==KM_MACRO_IDLE?0:m->slots[m->active].count;
        out[6]=i<=1?0:1;out[7]=m->editing;
        return 1;
    }
    unsigned int status_at=q[1]==KM_MACRO_CMD_READ?29u:q[1]==KM_MACRO_CMD_FIELD?5u:4u;
    out[status_at]=1;
    if(i>=KM_MACRO_COUNT)return 1;
    struct km_macro_slot *s=&m->slots[i];
    if(q[1]==KM_MACRO_CMD_INFO){
        out[3]=s->count;out[4]=0;out[5]=m->active;out[6]=m->editing;return 1;
    }
    if(q[1]==KM_MACRO_CMD_READ){
        unsigned int start=len>=4?q[3]:255,n=len>=5?q[4]:0;
        out[3]=(uint8_t)start;
        if(n<1||n>4||start>=KM_MACRO_STEPS||start>s->count)return 1;
        if(n>s->count-start)n=s->count-start;
        out[4]=(uint8_t)n;memcpy(out+5,s->steps[start],n*6u);out[29]=0;return 1;
    }
    if(q[1]==KM_MACRO_CMD_DELETE){
        out[3]=s->count;
        if(m->editing!=KM_MACRO_IDLE){out[4]=3;return 1;}
        memset(&m->stage,0,sizeof(m->stage));
        out[4]=commit(m,i,&m->stage,idle,save,ctx);out[3]=s->count;return 1;
    }
    unsigned int op=len>=4?q[3]:255;
    out[3]=(uint8_t)op;
    if(q[1]==KM_MACRO_CMD_TXN){
        if(op==0){
            if(!idle||m->active!=KM_MACRO_IDLE||m->editing!=KM_MACRO_IDLE){out[4]=3;return 1;}
            m->stage=*s;m->editing=(uint8_t)i;out[4]=0;
        }else if(m->editing!=i){out[4]=2;return 1;}
        else if(op==1){
            out[4]=commit(m,i,&m->stage,idle,save,ctx);
            if(!out[4])m->editing=KM_MACRO_IDLE;
        }else if(op==2){m->editing=KM_MACRO_IDLE;out[4]=0;}
        else if(op==3&&len>=6&&q[5]>=1&&q[5]<=4&&q[4]+q[5]<=m->stage.count&&len>=6u+6u*q[5]){
            bool ok=true;for(unsigned int j=0;j<q[5];++j)if(!km_macro_step_valid(q+6+6*j))ok=false;
            if(ok){memcpy(m->stage.steps[q[4]],q+6,6u*q[5]);out[4]=0;}
        }
        m->edit_deadline=now+30000;return 1;
    }
    /* A2 field edits are staged; incomplete steps cannot enter playback. */
    unsigned int field=len>=5?q[4]:255;out[4]=(uint8_t)field;
    if(m->editing!=i){out[5]=2;return 1;}
    if(len<6||op>=KM_MACRO_STEPS)return 1;
    uint8_t *step=m->stage.steps[op];
    switch(field){
    case 0:if(len<7)return 1;step[4]=q[5];step[5]=q[6];break;
    case 1:if(q[5]>1)return 1;step[0]=q[5];break;
    case 2:if(len<7)return 1;step[1]=q[5];step[2]=q[6];break;
    case 3:if(q[5]>2)return 1;step[3]=q[5];break;
    case 4:
        if(q[5]>KM_MACRO_STEPS)return 1;
        if(q[5]!=m->stage.count){
            unsigned int lo=q[5]<m->stage.count?q[5]:m->stage.count;
            unsigned int hi=q[5]>m->stage.count?q[5]:m->stage.count;
            memset(m->stage.steps[lo],0,(hi-lo)*6u);
        }
        m->stage.count=q[5];break;
    case 5:memset(step,0,6);break;
    default:return 1;
    }
    m->edit_deadline=now+30000;out[5]=0;return 1;
}

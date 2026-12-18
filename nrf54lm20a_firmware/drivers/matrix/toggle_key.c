#include "toggle_key.h"
#include "mod_tap.h"
#include <errno.h>
#include <string.h>
static const uint8_t empty[KM_TG_ENTRY]={0};
/* Reviewed full board population, excluding the virtual rotary positions. */
static const uint32_t populated[NRF54LM20A_MATRIX_S]={
    0x0ffff,0x0ffff,0x0ffff,0x0efff,0x06ffd,0x1ff97,0x1ffff,0x1ffff
};
static uint16_t usage(const uint8_t *e){return (uint16_t)(((uint16_t)e[4]<<8)|e[5]);}
static bool entry_valid(const uint8_t *e)
{
    if(!memcmp(e,empty,sizeof(empty)))return true;
    return e[0]>=1&&e[0]<=KM_PROFILES&&e[1]<KM_LAYERS&&e[2]<NRF54LM20A_MATRIX_R&&
        e[3]<NRF54LM20A_MATRIX_S&&(populated[e[3]]&(UINT32_C(1)<<e[2]))&&usage(e)>=4&&usage(e)<=0xe7;
}
static bool table_valid(const uint8_t *data)
{
    for(unsigned int i=0;i<KM_TG_COUNT;++i){
        const uint8_t *e=data+i*KM_TG_ENTRY;
        if(!entry_valid(e))return false;
        if(e[0])for(unsigned int j=0;j<i;++j)if(!memcmp(e,data+j*KM_TG_ENTRY,4))return false;
    }
    return true;
}
void km_tg_reset(struct km_toggle *t)
{
    memset(t->active,0,sizeof(t->active));memset(&t->triggers,0,sizeof(t->triggers));
}
unsigned int km_tg_active(const struct km_toggle *t)
{
    unsigned int n=0;
    for(unsigned int i=0;i<KM_TG_COUNT;++i)if(t->active[i])++n;
    return n;
}
bool km_tg_conflict(const struct km_tg_table *t,const uint8_t e[4])
{
    for(unsigned int i=0;i<KM_TG_COUNT;++i)
        if(t->slots[i][0]&&!memcmp(t->slots[i],e,4))return true;
    return false;
}
int km_tg_find(const struct km_toggle *t,const struct km_state *k,unsigned int r,unsigned int s)
{
    if(!t)return -1;
    uint8_t e[4]={(uint8_t)(k->profile+1u),(uint8_t)((k->layers&4u)?2u:(k->layers&2u)?1u:0u),(uint8_t)r,(uint8_t)s};
    for(unsigned int i=0;i<KM_TG_COUNT;++i)
        if(!memcmp(t->config.slots[i],e,4))return km_mt_socd_conflict(k,e)?-1:(int)i;
    return -1;
}
void km_tg_press(struct km_toggle *t,unsigned int i,unsigned int r,unsigned int s)
{
    t->triggers.s[s]|=UINT32_C(1)<<r;
    t->active[i]=!t->active[i];
    if(t->active[i])++t->on_count;else ++t->off_count;
}
void km_tg_release(struct km_toggle *t,unsigned int r,unsigned int s)
{
    if(t)t->triggers.s[s]&=~(UINT32_C(1)<<r);
}
void km_tg_merge(const struct km_toggle *t,struct km_output *o)
{
    for(unsigned int i=0;i<KM_TG_COUNT;++i)if(t->active[i]){
        uint16_t a=usage(t->config.slots[i]);
        if(a>=4&&a<=0xe7)o->keys.bits[a/32u]|=UINT32_C(1)<<(a%32u);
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
int km_tg_encode(const struct km_tg_table *t,uint32_t epoch,uint8_t *out,size_t len)
{
    if(!t||!epoch||!out||len!=KM_TG_RECORD_SIZE||!table_valid((const uint8_t *)t->slots))return -EINVAL;
    memcpy(out,"TGL1",4);put32(out+4,epoch);memcpy(out+8,t->slots,sizeof(t->slots));
    put32(out+len-4,crc32(out,len-4));return 0;
}
int km_tg_decode(struct km_tg_table *t,uint32_t *epoch,const uint8_t *in,size_t len)
{
    if(!t||!epoch||!in||len!=KM_TG_RECORD_SIZE||memcmp(in,"TGL1",4)||!le32(in+4)||
       le32(in+len-4)!=crc32(in,len-4)||!table_valid(in+8))return -EINVAL;
    memcpy(t->slots,in+8,sizeof(t->slots));*epoch=le32(in+4);return 0;
}
int km_tg_api(struct km_modtap *m,const struct km_state *k,const uint8_t *q,size_t len,uint8_t out[32],
              bool idle,bool storage,km_tg_save_fn save,void *ctx)
{
    if(!m||!k||!q||!out||len<2||len>32||q[0]!=0xfa||q[1]<KM_TG_GET||q[1]>KM_TG_RELEASE)return -EINVAL;
    struct km_toggle *t=&m->toggle;
    memset(out,0,32);out[0]='T';out[1]='G';out[2]=1;out[3]=q[1];
    unsigned int i=len>=3?q[2]:255;out[4]=(uint8_t)i;out[5]=1;
    if(len<3)return 1;
    if(q[1]==KM_TG_INFO){
        if(i!=255)return 1;
        out[5]=0;out[6]=KM_TG_COUNT;
        for(unsigned int j=0;j<KM_TG_COUNT;++j)if(t->config.slots[j][0])++out[7];
        out[8]=storage?1:0;out[9]=(uint8_t)km_tg_active(t);
        put32(out+10,t->on_count);put32(out+14,t->off_count);return 1;
    }
    if(q[1]==KM_TG_RELEASE){
        if(i!=255)return 1;
        if(!idle){out[5]=3;return 1;}
        km_tg_reset(t);out[5]=0;return 1;
    }
    if(i>=KM_TG_COUNT&&!(q[1]==KM_TG_CLEAR&&i==255))return 1;
    if(q[1]==KM_TG_GET){
        memcpy(out+6,t->config.slots[i],KM_TG_ENTRY);out[12]=t->active[i];out[5]=0;return 1;
    }
    if(!idle){out[5]=3;return 1;}
    if(!storage||!save){out[5]=4;return 1;}
    t->stage=t->config;
    if(q[1]==KM_TG_SET){
        if(len<3u+KM_TG_ENTRY||!entry_valid(q+3)||!q[3])return 1;
        if(km_mt_socd_conflict(k,q+3)||km_mt_conflict(&m->config,q+3)){out[5]=2;return 1;}
        for(unsigned int j=0;j<KM_TG_COUNT;++j)
            if(j!=i&&!memcmp(t->stage.slots[j],q+3,4)){out[5]=2;return 1;}
        memcpy(t->stage.slots[i],q+3,KM_TG_ENTRY);
    }else if(i==255)memset(&t->stage,0,sizeof(t->stage));
    else memset(t->stage.slots[i],0,KM_TG_ENTRY);
    if(i==255||memcmp(&t->stage,&t->config,sizeof(t->stage))){
        if(save(ctx,&t->stage)<0){out[5]=4;return 1;}
        if(i==255)km_tg_reset(t);else t->active[i]=false;
        t->config=t->stage;
    }
    out[5]=0;
    if(i<KM_TG_COUNT){memcpy(out+6,t->config.slots[i],KM_TG_ENTRY);out[12]=t->active[i];}
    return 1;
}

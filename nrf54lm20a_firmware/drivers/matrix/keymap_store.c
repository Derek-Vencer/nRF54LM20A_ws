#include "keymap_store.h"
#include <errno.h>
#include <string.h>

static uint32_t crc(const uint8_t *data,size_t len)
{
    uint32_t v=UINT32_C(0xffffffff);
    while(len--){
        v^=*data++;
        for(unsigned int i=0;i<8;++i)
            v=(v>>1)^((v&1u)?UINT32_C(0xedb88320):0u);
    }
    return ~v;
}
static void put32(uint8_t *p,uint32_t v)
{
    for(unsigned int i=0;i<4;++i)p[i]=(uint8_t)(v>>(8u*i));
}
static uint32_t get32(const uint8_t *p)
{
    uint32_t v=0;
    for(unsigned int i=0;i<4;++i)v|=(uint32_t)p[i]<<(8u*i);
    return v;
}
/* Independent record: KMP1/2/3 layout remains downgrade-compatible. */
static bool layer_prefs_valid(const uint8_t *p)
{
    for(unsigned int i=0;i<KM_PROFILES;++i)
        if(p[i]>=KM_LAYERS&&p[i]!=KM_LAYER_AUTO)return false;
    return true;
}
int km_layer_record_encode(const struct km_state *k,uint8_t out[KM_LAYER_RECORD_SIZE])
{
    if(!k||!out||!k->macro_epoch||!layer_prefs_valid(k->preferred_layer))return -EINVAL;
    out[0]=1;put32(out+1,k->macro_epoch);
    memcpy(out+5,k->preferred_layer,KM_PROFILES);return 0;
}
int km_layer_record_decode(struct km_state *k,const uint8_t *data,size_t len)
{
    if(!k||!data||len!=KM_LAYER_RECORD_SIZE||data[0]!=1||!k->macro_epoch||
       k->profile>=KM_PROFILES||!layer_prefs_valid(data+5))return -EINVAL;
    if(get32(data+1)!=k->macro_epoch)return -ESTALE;
    memcpy(k->preferred_layer,data+5,KM_PROFILES);km_reset(k);return 0;
}
static const uint8_t header[]={ 'K','M','P','1',1,KM_PROFILES,KM_LAYERS,
                              NRF54LM20A_MATRIX_S,NRF54LM20A_MATRIX_R };
int km_store_encode(const struct km_state *k,uint8_t *out,size_t len)
{
    if(!k||!out||(len!=KM_STORE_SIZE&&len!=KM_STORE_V1_SIZE)||k->profile>=KM_PROFILES)return -EINVAL;
    bool v2=len==KM_STORE_SIZE;
    if(!v2&&k->macro_epoch)return -EINVAL;
    if(!km_socd_table_valid((const uint8_t *)k->socd.groups)||(!v2&&km_socd_present(&k->socd)))return -EINVAL;
    memset(out,0,len);memcpy(out,header,sizeof(header));out[9]=k->profile;
    if(v2){out[3]=k->macro_epoch?'3':'2';out[4]=k->macro_epoch?3:2;put32(out+10,k->macro_epoch);}
    size_t n=16;
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l)
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
                    km_action a=k->map[p][l][s][r];
                    if(!km_action_valid(a,l))return -EINVAL;
                    out[n++]=(uint8_t)a;out[n++]=(uint8_t)(a>>8);
                }
    if(v2){memcpy(out+n,k->socd.groups,KM_SOCD_TABLE_SIZE);n+=KM_SOCD_TABLE_SIZE;}
    put32(out+n,crc(out,n));
    return 0;
}
int km_store_decode(struct km_state *k,const uint8_t *data,size_t len)
{
    if(!k||!data||(len!=KM_STORE_SIZE&&len!=KM_STORE_V1_SIZE))return -EINVAL;
    bool v2=len==KM_STORE_SIZE;
    bool v3=v2&&data[3]=='3'&&data[4]==3;
    if(memcmp(data,header,3)||(!v3&&(data[3]!=(v2?'2':'1')||data[4]!=(v2?2:1)))||
       memcmp(data+5,header+5,4)||data[9]>=KM_PROFILES)return -EINVAL;
    if(v3){if(!get32(data+10)||data[14]||data[15])return -EINVAL;}
    else for(unsigned int i=10;i<16;++i)if(data[i])return -EINVAL;
    if(get32(data+len-4u)!=crc(data,len-4u))return -EIO;
    /* Validate the whole record before changing even one RAM key. */
    size_t n=16;
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l)
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
                    km_action a=(km_action)(data[n]|((uint16_t)data[n+1u]<<8));
                    if(!km_action_valid(a,l))return -EINVAL;
                    n+=2;
                }
    if(v2&&!km_socd_table_valid(data+n))return -EINVAL;
    n=16;
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l)
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
                    k->map[p][l][s][r]=(km_action)(data[n]|((uint16_t)data[n+1u]<<8));
                    n+=2;
                }
    km_socd_init(&k->socd);
    if(v2)memcpy(k->socd.groups,data+n,KM_SOCD_TABLE_SIZE);
    k->macro_epoch=v3?get32(data+10):0;
    k->profile=data[9];memset(k->preferred_layer,KM_LAYER_AUTO,sizeof(k->preferred_layer));km_reset(k);
    return 0;
}
int km_store_init(struct km_store *s,struct km_state *k,int mount_rc,
    int (*read)(uint8_t *,size_t),int (*write)(const uint8_t *,size_t))
{
    if(!s||!k||!read||!write)return -EINVAL;
    memset(s,0,sizeof(*s));s->write=write;
    if(mount_rc){s->load=2;s->blocked=true;s->error=mount_rc;return mount_rc;}
    s->ready=true;
    int rc=read(s->record,sizeof(s->record));
    if(rc==-ENOENT)return 0;
    if(rc==(int)KM_STORE_SIZE||rc==(int)KM_STORE_V1_SIZE)rc=km_store_decode(k,s->record,(size_t)rc);
    else if(rc>=0)rc=-EINVAL;
    if(rc){s->load=2;s->blocked=true;s->error=rc;return rc;}
    s->load=1;s->stored_profile=(uint8_t)(k->profile+1u);return 0;
}
void km_store_changed(struct km_store *s,int64_t now_ms)
{
    s->dirty=true;s->due_ms=now_ms+KM_STORE_DELAY_MS;
}
static int commit(struct km_store *s,const struct km_state *k)
{
    if(!s->ready)return -ENODEV;
    /* Empty table keeps v1 encoding; active/disabled configured groups
     * use one CRC-protected v2 record, atomically with all keymaps. */
    size_t len=(k->macro_epoch||km_socd_present(&k->socd))?KM_STORE_SIZE:KM_STORE_V1_SIZE;
    int rc=km_store_encode(k,s->record,len);
    if(!rc){
        rc=s->write(s->record,len);
        if(rc>0&&rc!=(int)len)rc=-EIO;
    }
    if(rc<0){s->error=rc;return rc;}
    if(rc>0)++s->writes;
    s->stored_profile=(uint8_t)(k->profile+1u);
    s->dirty=false;s->blocked=false;s->failures=0;s->error=0;
    return 0;
}
int km_store_service(struct km_store *s,const struct km_state *k,int64_t now_ms,bool idle)
{
    if(!s->ready||s->blocked||!s->dirty||!idle||now_ms<s->due_ms)return 0;
    int rc=commit(s,k);
    if(rc){
        s->due_ms=now_ms+KM_STORE_RETRY_MS;
        if(++s->failures>=3u)s->blocked=true;
        return rc;
    }
    return 1;
}
int km_store_factory(struct km_store *s,const struct km_state *defaults)
{
    /* Does not erase a partition or unrelated records. Old data can remain
     * in the ZMS log; this is a logical reset, not secure erasure. */
    return commit(s,defaults);
}

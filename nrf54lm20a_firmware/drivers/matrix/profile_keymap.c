#include "profile_keymap.h"
#include "mod_tap.h"
#include <errno.h>
#include <string.h>
/* Existing usage indexes 0..7 are stable; appended entries use the same
 * 16-bit native action encoding and Consumer report descriptor. */
static const uint16_t consumer_usages[KM_CONSUMER_COUNT]={
        0xb5,0xb6,0xcd,0xe2,0xe9,0xea,0x6f,0x70,
        0xb7,0xb3,0xb4,0xcc,0x183,0x18a,0x192,0x194,
        0x221,0x223,0x224,0x225,0x226,0x227,0x22a,0x19f,
        0x1cb,0x29f,0x2a0,0x196
};
_Static_assert(KM_CONSUMER_COUNT<=32u,"consumer mask capacity");
int km_consumer_bit(km_action a)
{
    for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i)
        if(a==KM_CONSUMER(consumer_usages[i]))return (int)i;
    return -1;
}
uint16_t km_consumer_select(uint32_t mask,uint16_t previous)
{
    if(previous){
        for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i)
            if(consumer_usages[i]==previous&&(mask&(UINT32_C(1)<<i)))return previous;
    }
    for(unsigned int i=0;i<KM_CONSUMER_COUNT;++i)
        if(mask&(UINT32_C(1)<<i))return consumer_usages[i];
    return 0;
}
bool km_is_profile_action(km_action a)
{
    return a>=KM_PROFILE_NEXT&&a<=KM_PROFILE_SELECT(KM_PROFILES);
}
static bool valid(km_action a)
{
    return a == KM_NONE || a == KM_TRANSPARENT || (a >= 4 && a <= 0xe7) ||
           km_consumer_bit(a) >= 0 || a == KM_LAYER(1) || a == KM_LAYER(2) ||
           km_is_profile_action(a) || KM_IS_MACRO(a) || (a >= KM_LOCAL(1) && a <= KM_LOCAL(255));
}
bool km_action_valid(km_action a,unsigned int layer)
{
    return layer<KM_LAYERS&&valid(a)&&!(layer==0&&a==KM_TRANSPARENT);
}
int km_set(struct km_state *k, unsigned int p, unsigned int l, unsigned int s, unsigned int r, km_action a)
{
    if (!k || p >= KM_PROFILES || l >= KM_LAYERS || s >= NRF54LM20A_MATRIX_S ||
        r >= NRF54LM20A_MATRIX_R || !km_action_valid(a,l))
        return -EINVAL;
    k->map[p][l][s][r] = a;
    return 0;
}
int km_init(struct km_state *k, const km_layers defaults)
{
    if (!k || !defaults) return -EINVAL;
    memset(k, 0, sizeof(*k));km_socd_init(&k->socd);
    for (unsigned int p=0;p<KM_PROFILES;++p)
        for (unsigned int l=0;l<KM_LAYERS;++l)
            for (unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for (unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)
                    if(km_set(k,p,l,s,r,defaults[l][s][r]))return -EINVAL;
    k->layers=1;
    memset(k->preferred_layer,KM_LAYER_AUTO,sizeof(k->preferred_layer));
    k->forced_layer=KM_LAYER_AUTO;
    return 0;
}
int km_init_profiles(struct km_state *k,const km_layers defaults[KM_PROFILES])
{
    if(!k||!defaults)return -EINVAL;
    memset(k,0,sizeof(*k));km_socd_init(&k->socd);
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int l=0;l<KM_LAYERS;++l)
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)
                    if(km_set(k,p,l,s,r,defaults[p][l][s][r]))return -EINVAL;
    k->layers=1;
    memset(k->preferred_layer,KM_LAYER_AUTO,sizeof(k->preferred_layer));
    k->forced_layer=KM_LAYER_AUTO;
    return 0;
}
int km_wireless_factory_defaults(struct km_state *k)
{
    if(!k)return -EINVAL;
    uint8_t rows[KM_PROFILES][5],cols[KM_PROFILES][5];
    for(unsigned int p=0;p<KM_PROFILES;++p){
        for(unsigned int i=0;i<5;++i){
            unsigned int found=0;
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)
                    if(k->map[p][0][s][r]==0x1eu+i){
                        /* R16/S0..3 are virtual rotary positions. */
                        if(r==16u&&s<4u)return -EINVAL;
                        rows[p][i]=(uint8_t)r;cols[p][i]=(uint8_t)s;++found;
                    }
            if(found!=1u)return -EINVAL;
        }
    }
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i)
            k->map[p][1][cols[p][i]][rows[p][i]]=(km_action)(KM_BT1+i);
    return 0;
}
int km_wireless_migrate_defaults(struct km_state *k,const km_layers defaults[KM_PROFILES])
{
    if(!k||!defaults)return -EINVAL;
    uint8_t rows[KM_PROFILES][5],cols[KM_PROFILES][5];
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i){
            unsigned int found=0;
            for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)
                    if(defaults[p][0][s][r]==0x1eu+i){
                        if(r==16u&&s<4u)return -EINVAL;
                        rows[p][i]=(uint8_t)r;cols[p][i]=(uint8_t)s;++found;
                    }
            if(found!=1u)return -EINVAL;
        }
    int changed=0;
    for(unsigned int p=0;p<KM_PROFILES;++p)
        for(unsigned int i=0;i<5;++i){
            km_action action=(km_action)(KM_BT1+i);
            km_action *target=&k->map[p][1][cols[p][i]][rows[p][i]];
            if(*target!=KM_TRANSPARENT)continue;
            bool assigned=false;
            for(unsigned int l=0;l<KM_LAYERS;++l)
                for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
                    for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)
                        if(k->map[p][l][s][r]==action)assigned=true;
            if(!assigned){*target=action;++changed;}
        }
    return changed;
}
void km_reset(struct km_state *k)
{
    memset(k->held,0,sizeof(k->held));km_socd_reset(&k->socd);
    memset(&k->previous,0,sizeof(k->previous));
    k->forced_layer=k->preferred_layer[k->profile];
    k->layers=k->forced_layer<KM_LAYERS?(uint8_t)((1u<<(k->forced_layer+1u))-1u):1u;
}
km_action km_resolve(const struct km_state *k,unsigned int s,unsigned int r)
{
    for(int l=(int)KM_LAYERS-1;l>=0;--l){
        if(!(k->layers&(1u<<l)))continue;
        km_action a=k->map[k->profile][l][s][r];
        if(a!=KM_TRANSPARENT)return a;
    }
    return KM_NONE;
}
static void layers(struct km_state *k)
{
    k->forced_layer=k->preferred_layer[k->profile];
    if(k->forced_layer<KM_LAYERS){
        k->layers=(uint8_t)((1u<<(k->forced_layer+1u))-1u);
        return;
    }
    k->layers=1;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
            km_action a=k->held[s][r];
            if(a==KM_LAYER(1)||a==KM_LAYER(2))k->layers|=(uint8_t)(1u<<(a&3u));
        }
}
int km_select_profile(struct km_state *k,unsigned int profile)
{
    if(!k||profile>=KM_PROFILES)return -EINVAL;
    k->profile=(uint8_t)profile;layers(k);return 0;
}
int km_set_active_layer(struct km_state *k,unsigned int layer)
{
    if(!k||k->profile>=KM_PROFILES||(layer>=KM_LAYERS&&layer!=KM_LAYER_AUTO))return -EINVAL;
    k->preferred_layer[k->profile]=(uint8_t)layer;
    /* Only new presses use the new layer; the held action latch is unchanged. */
    layers(k);
    return 0;
}
int km_update(struct km_state *k,const struct nrf54lm20a_matrix_frame *frame,
              struct km_output *out,km_edge_fn emit)
{
    return km_update_modtap(k,frame,out,emit,0,0);
}
int km_update_modtap(struct km_state *k,const struct nrf54lm20a_matrix_frame *frame,
                     struct km_output *out,km_edge_fn emit,struct km_modtap *mt,uint32_t now_ms)
{
    if(!k||!frame||!out||k->profile>=KM_PROFILES)return -EINVAL;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        if(frame->s[s]&~NRF54LM20A_MATRIX_R_MASK)return -ERANGE;
    struct nrf54lm20a_matrix_frame pending;
    unsigned int new_keys=0;
    if(mt){
        mt->tap_count=0;
        for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s){
            uint32_t n=frame->s[s]&~k->previous.s[s];
            while(n){++new_keys;n&=n-1u;}
        }
        km_mt_promote(mt,k,frame,now_ms,new_keys!=0);
    }
    ++k->socd.epoch;
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s){
        uint32_t gone=k->previous.s[s]&~frame->s[s];
        pending.s[s]=frame->s[s]&~k->previous.s[s];
        for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)if(gone&(UINT32_C(1)<<r)){
            km_mt_up(mt,r,s,now_ms);
            if(mt)km_tg_release(&mt->toggle,r,s);
            if(emit)emit(r,s,false,k->held[s][r],k->profile,k->layers);
            k->held[s][r]=KM_NONE;
        }
    }
    layers(k);
    /* Controls first. Release uses latched action even across profile changes. */
    bool changed;
    do {
        changed=false;
        for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
            for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
                uint32_t bit=UINT32_C(1)<<r;
                if(!(pending.s[s]&bit))continue;
                if(km_mt_find(mt,k,r,s)>=0||(mt&&km_tg_find(&mt->toggle,k,r,s)>=0))continue;
                km_action a=km_resolve(k,s,r);
                if(a!=KM_LAYER(1)&&a!=KM_LAYER(2)&&!km_is_profile_action(a))continue;
                pending.s[s]&=~bit;
                k->held[s][r]=a;
                if(a==KM_PROFILE_NEXT)k->profile=(uint8_t)((k->profile+1u)%KM_PROFILES);
                else if(km_is_profile_action(a))k->profile=(uint8_t)(a-KM_PROFILE_SELECT(1));
                layers(k);
                if(emit)emit(r,s,true,a,k->profile,k->layers);
                changed=true;
            }
    }while(changed);
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r)if(pending.s[s]&(UINT32_C(1)<<r)){
            int binding=km_mt_find(mt,k,r,s);
            int toggle=mt&&binding<0?km_tg_find(&mt->toggle,k,r,s):-1;
            km_action a;
            if(toggle>=0){km_tg_press(&mt->toggle,(unsigned int)toggle,r,s);a=KM_NONE;}
            else a=binding>=0?km_mt_down(mt,(unsigned int)binding,r,s,now_ms,new_keys>1u):km_resolve(k,s,r);
            k->held[s][r]=a;
            km_socd_latch(k,r,s);
            if(emit)emit(r,s,true,a,k->profile,k->layers);
        }
    memset(out,0,sizeof(*out));
    km_socd_filter(k,&out->suppressed);
    for(unsigned int s=0;s<NRF54LM20A_MATRIX_S;++s)
        for(unsigned int r=0;r<NRF54LM20A_MATRIX_R;++r){
            km_action a=k->held[s][r];
            if(a>=4&&a<=0xe7&&!(out->suppressed.s[s]&(UINT32_C(1)<<r)))
                out->keys.bits[a/32u]|=UINT32_C(1)<<(a%32u);
            int b=km_consumer_bit(a);
            if(b>=0)out->media|=UINT32_C(1)<<b;
        }
    k->previous=*frame;
    return 0;
}

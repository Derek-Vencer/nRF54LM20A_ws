#ifndef NRF54LM20A_RGB_PROFILE_H
#define NRF54LM20A_RGB_PROFILE_H
#include "rgb_fx.h"
#include <string.h>
#define FX_PROFILE_COUNT 3u
struct fx_profiles {
    uint8_t data[FX_PROFILE_COUNT][FX_SETTINGS_BYTES];
    uint8_t saved_mask;
    uint8_t active;
};
/* Data deliberately excludes live press timestamps via the existing codec.
 * The caller owns the shared power config and overwrites that field on load. */
static inline void fx_profiles_seed(struct fx_profiles *p,const uint8_t *data,unsigned int active,bool saved)
{
    for(unsigned int i=0;i<FX_PROFILE_COUNT;++i)memcpy(p->data[i],data,FX_SETTINGS_BYTES);
    p->active=(uint8_t)(active<FX_PROFILE_COUNT?active:0u);
    p->saved_mask=saved?7u:0u;
}
static inline void fx_profiles_capture(struct fx_profiles *p,const struct fx_saved *s,const struct fx_scene *scene,bool saved)
{
    fx_settings_pack(p->data[p->active],s,scene);
    if(saved)p->saved_mask|=(uint8_t)(1u<<p->active);
    else p->saved_mask&=(uint8_t)~(1u<<p->active);
}
static inline bool fx_profiles_restore(struct fx_profiles *p,unsigned int next,struct fx_saved *s,struct fx_scene *scene,const struct fx_power_config *shared)
{
    if(next>=FX_PROFILE_COUNT||!fx_settings_unpack(p->data[next],s,scene))return false;
    s->power=*shared;p->active=(uint8_t)next;return true;
}
#endif

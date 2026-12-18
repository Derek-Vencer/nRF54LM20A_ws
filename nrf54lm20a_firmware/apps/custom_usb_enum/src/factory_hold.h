#ifndef NRF54LM20A_FACTORY_HOLD_H
#define NRF54LM20A_FACTORY_HOLD_H
#include <stdbool.h>
#include <stdint.h>
#define KM_FACTORY_HOLD_MS 10000u
struct km_factory_hold {uint32_t since;bool tracking,latched;};
/* Called on every debounced scan. Lock/extra keys cancel until chord released. */
static inline bool km_factory_hold_update(struct km_factory_hold *h,bool pair,bool allowed,uint32_t now)
{
    if(!pair){h->tracking=false;h->latched=false;return false;}
    if(!allowed){h->tracking=false;h->latched=true;return false;}
    if(h->latched)return false;
    if(!h->tracking){h->tracking=true;h->since=now;return false;}
    if(now-h->since<KM_FACTORY_HOLD_MS)return false;
    h->latched=true;return true;
}
#endif

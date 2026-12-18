#include "rgb_physical_map.h"
#include "chroma.h"
/* Generated in the build directory from the tracked, reviewed RGB JSON. */
#include "rgb_physical_map_data.h"
const char *rgb_physical_map_id(void){return RGB_PHYSICAL_MAP_ID;}
bool rgb_physical_map_valid(void)
{
    unsigned int n=0,t=0;bool seen[FX_S][FX_R]={{false}};
    for(unsigned int i=0;i<FX_CHIPS;++i)for(unsigned int g=0;g<FX_GROUPS;++g)
        for(unsigned int w=0;w<FX_SWITCHES;++w){
            const struct rgb_physical_position *p=&rgb_physical_map[i][g][w];
            if((bool)p->position_valid!=chroma_static_populated(i,w+1u,g+1u))return false;
            if(!p->position_valid)continue;
            ++n;
            if(p->x>RGB_GLOBAL_X_MAX||p->y>RGB_GLOBAL_Y_MAX)return false;
            if(!p->trigger_valid){if(p->r!=255u||p->s!=255u)return false;continue;}
            if(p->r>=FX_R||p->s>=FX_S||(p->r==16u&&p->s<4u)||seen[p->s][p->r])return false;
            seen[p->s][p->r]=true;++t;
        }
    return n==RGB_PHYSICAL_COUNT&&t==RGB_TRIGGER_COUNT;
}
unsigned int rgb_wave_hue(unsigned int x,unsigned int phase)
{
    return (x*1536u/RGB_GLOBAL_X_MAX+1536u-phase%1536u)%1536u;
}
uint32_t rgb_physical_distance(unsigned int x0,unsigned int y0,unsigned int x1,unsigned int y1)
{
    uint32_t dx=x0>x1?x0-x1:x1-x0,dy=y0>y1?y0-y1:y1-y0;
    uint32_t v=dx*dx+dy*dy,root=0,bit=UINT32_C(1)<<30;
    while(bit>v)bit>>=2;
    while(bit){
        if(v>=root+bit){v-=root+bit;root=(root>>1)+bit;}
        else root>>=1;
        bit>>=2;
    }
    return root;
}

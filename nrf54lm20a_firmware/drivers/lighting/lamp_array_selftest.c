#include "lamp_array.h"
#include "chroma.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct lamp_array a;
static struct fx_image image;
static unsigned val(const struct fx_image *im,unsigned id,unsigned ch)
{
    struct lamp_position l=a.pos[id];
    return im->row[l.chip][3u*l.group+ch][3u*(l.sw/2u)+(l.sw%2u)];
}
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
int main(void)
{
    assert(rgb_physical_map_valid()&&lamp_init(&a)&&a.count==162);
    uint16_t anchors[LAMP_DIAG_POINTS];
    assert(lamp_diag_anchors(&a,anchors));
    for(unsigned i=0;i<LAMP_DIAG_POINTS;++i){
        assert(anchors[i]<a.count);
        for(unsigned j=0;j<i;++j)assert(anchors[i]!=anchors[j]);
        const struct lamp_position l=a.pos[anchors[i]];
        const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
        assert(p->position_valid);
        if(i<4){
            assert((i%2u)?p->x>RGB_GLOBAL_X_MAX/2u:p->x<RGB_GLOBAL_X_MAX/2u);
            assert((i/2u)?p->y>RGB_GLOBAL_Y_MAX/2u:p->y<RGB_GLOBAL_Y_MAX/2u);
        }
    }
    unsigned bits[7]={0},id=0,size=0,count=0;
    for(unsigned i=0;i<lamp_descriptor_size;){
        unsigned h=lamp_descriptor[i++],n=h&3u;if(n==3)n=4;
        unsigned v=0;for(unsigned j=0;j<n;++j)v|=(unsigned)lamp_descriptor[i++]<<(8*j);
        if(h==0x85)id=v;else if(h==0x75)size=v;else if(h==0x95)count=v;
        else if(h==0xb1){assert(id>=1&&id<=6);bits[id]+=size*count;}
    }
    const unsigned lens[]={0,22,2,28,50,9,1};
    for(unsigned i=1;i<=6;++i)assert(bits[i]==lens[i]*8);
    uint8_t b[64]={0};
    assert(lamp_get(&a,1,64,b)==23&&b[0]==1&&b[1]==162);
    assert(le32(b+19)==33333u&&le32(b+3)==LAMP_WIDTH_UM&&le32(b+7)==LAMP_HEIGHT_UM);
    assert(lamp_get(&a,1,22,b)<0);
    bool seen[FX_CHIPS][FX_GROUPS][FX_SWITCHES]={0};
    /* Compare every LampId with the exact v0.3.0.24 enumeration. */
    unsigned expected=0;
    for(unsigned c=0;c<FX_CHIPS;++c)for(unsigned g=0;g<FX_GROUPS;++g)
        for(unsigned w=0;w<FX_SWITCHES;++w){
            if(!rgb_physical_map[c][g][w].position_valid)continue;
            assert(expected<a.count);
            struct lamp_position l=a.pos[expected++];
            assert(l.chip==c&&l.group==g&&l.sw==w);
        }
    assert(expected==a.count);
    for(unsigned i=0;i<a.count;++i){
        uint8_t req[]={2,(uint8_t)i,0};
        assert(!lamp_set(&a,2,3,req));
        assert(lamp_get(&a,3,64,b)==29&&b[1]==i&&b[27]==1);
        struct lamp_position l=a.pos[i];
        const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
        assert(p->position_valid&&!seen[l.chip][l.group][l.sw]);
        seen[l.chip][l.group][l.sw]=true;
        assert(le32(b+3)==(uint32_t)p->x*LAMP_WIDTH_UM/RGB_GLOBAL_X_MAX);
        assert(le32(b+7)==(uint32_t)p->y*LAMP_HEIGHT_UM/RGB_GLOBAL_Y_MAX);
        assert(le32(b+3)<=LAMP_WIDTH_UM&&le32(b+7)<=LAMP_HEIGHT_UM);
        assert(le32(b+15)==LAMP_LATENCY_US);
    }
    uint8_t range[]={5,1,0,0,161,0,255,0,0,255};
    assert(!lamp_set(&a,5,sizeof(range),range)&&val(&a.frame,0,2)==0);
    uint8_t control[]={6,0};assert(!lamp_set(&a,6,2,control)&&a.host);
    uint8_t padded[51]={6,0};assert(!lamp_set(&a,6,sizeof(padded),padded)&&a.host);
    range[1]=0;assert(!lamp_set(&a,5,sizeof(range),range)&&val(&a.frame,0,2)==0&&a.frame_seq==0);
    range[1]=1;assert(!lamp_set(&a,5,sizeof(range),range)&&val(&a.frame,161,2)==255&&a.frame_seq==1);
    for(unsigned i=0;i<LAMP_DIAG_POINTS;++i)assert(lamp_diag_rgb(&a,&a.frame,anchors[i])==0xff0000u);
    uint8_t multi[51]={4,2,1,0,0,162,0};multi[19]=0;multi[20]=255;multi[22]=255;
    assert(lamp_set(&a,4,sizeof(multi),multi)<0&&val(&a.frame,0,2)==255&&a.frame_seq==1);
    multi[5]=1;assert(!lamp_set(&a,4,sizeof(multi),multi)&&val(&a.frame,0,1)==255&&a.frame_seq==2);
    assert(lamp_diag_rgb(&a,&a.frame,0)==0x00ff00u);
    assert(lamp_set(&a,4,7,multi)<0);
    /* Host remains separate: final overlay restores full lock without mutating frame. */
    unsigned key=0;
    for(;key<a.count;++key){
        struct lamp_position l=a.pos[key];
        if(rgb_physical_map[l.chip][l.group][l.sw].trigger_valid)break;
    }
    assert(key<a.count);
    struct lamp_position l=a.pos[key];
    const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
    uint8_t targets[FX_S][FX_R]={{0}};
    targets[p->s][p->r]=5;
    image=a.frame;(void)fx_lock_overlay(&image,targets);
    assert(val(&image,key,0)==255&&val(&image,key,1)==255&&val(&image,key,2)==255);
    assert(val(&a.frame,key,0)==0);
    memset(targets,0,sizeof(targets));image=a.frame;(void)fx_lock_overlay(&image,targets);
    assert(val(&image,key,0)==0);
    control[1]=1;assert(!lamp_set(&a,6,2,control)&&!a.host&&val(&a.frame,0,1)==0);
    puts("[LAMP_ARRAY_SELFTEST] PASS descriptor lengths, 162 unique lamps in v0.3.0.24 order and XY, timing, attributes, staged/complete frames, malformed reports, autonomous, lock overlay and restore, diagnostic anchors and RGB readback");
    return 0;
}

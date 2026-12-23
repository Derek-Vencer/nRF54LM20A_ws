#include "lamp_array.h"
#include <errno.h>
#include <string.h>
/* HID Usage Tables, Lighting And Illumination page. Feature payloads are
 * explicitly little endian; no packed structures or unaligned accesses. */
#define U(x) 0x09,x
#define N(x) 0x95,x
#define S(x) 0x75,x
#define MAX8 0x26,0xff,0x00
#define MAX16 0x27,0xff,0xff,0x00,0x00
#define MAX32 0x27,0xff,0xff,0xff,0x7f
#define F 0xb1,0x02
#define C 0xb1,0x03
#define REPORT(id,u) 0x85,id,U(u),0xa1,0x02
#define RGBA U(0x51),U(0x52),U(0x53),U(0x54)
const uint8_t lamp_descriptor[]={
    0x05,0x59,U(0x01),0xa1,0x01,0x15,0,
    REPORT(1,0x02),U(0x03),MAX16,N(1),S(16),C,
    U(0x04),U(0x05),U(0x06),U(0x07),U(0x08),MAX32,N(5),S(32),C,0xc0,
    REPORT(2,0x20),U(0x21),MAX16,N(1),S(16),F,0xc0,
    REPORT(3,0x22),U(0x21),N(1),S(16),F,
    U(0x23),U(0x24),U(0x25),U(0x27),U(0x26),MAX32,N(5),S(32),F,
    U(0x28),U(0x29),U(0x2a),U(0x2b),U(0x2c),U(0x2d),MAX8,N(6),S(8),F,0xc0,
    REPORT(4,0x50),U(0x03),0x25,8,N(1),S(8),F,U(0x55),0x25,1,F,
    U(0x21),MAX16,N(8),S(16),F,
    RGBA,RGBA,RGBA,RGBA,RGBA,RGBA,RGBA,RGBA,MAX8,N(32),S(8),F,0xc0,
    REPORT(5,0x60),U(0x55),0x25,1,N(1),S(8),F,
    U(0x61),U(0x62),MAX16,N(2),S(16),F,RGBA,MAX8,N(4),S(8),F,0xc0,
    REPORT(6,0x70),U(0x71),0x25,1,N(1),S(8),F,0xc0,0xc0
};
const uint16_t lamp_descriptor_size=sizeof(lamp_descriptor);
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>(8*i));}
void lamp_reset(struct lamp_array *a)
{
    a->host=false;a->selected=0;
    memset(&a->staging,0,sizeof(a->staging));memset(&a->frame,0,sizeof(a->frame));
}
bool lamp_init(struct lamp_array *a)
{
    memset(a,0,sizeof(*a));
    for(unsigned i=0;i<FX_CHIPS;++i)for(unsigned g=0;g<FX_GROUPS;++g)
        for(unsigned w=0;w<FX_SWITCHES;++w){
            if(!rgb_physical_map[i][g][w].position_valid)continue;
            if(a->count>=RGB_PHYSICAL_COUNT)return false;
            /* Preserve the v0.3.0.24 LampId-to-LED identity used by Windows. */
            a->pos[a->count++]=(struct lamp_position){i,g,w};
        }
    return a->count==RGB_PHYSICAL_COUNT;
}
bool lamp_diag_anchors(const struct lamp_array *a,uint16_t ids[LAMP_DIAG_POINTS])
{
    static const uint16_t xy[LAMP_DIAG_POINTS][2]={
        {0,0},{RGB_GLOBAL_X_MAX,0},{0,RGB_GLOBAL_Y_MAX},
        {RGB_GLOBAL_X_MAX,RGB_GLOBAL_Y_MAX},{RGB_GLOBAL_X_MAX/2u,RGB_GLOBAL_Y_MAX/2u}};
    if(!a||!ids||a->count<LAMP_DIAG_POINTS)return false;
    for(unsigned n=0;n<LAMP_DIAG_POINTS;++n){
        uint32_t best=UINT32_MAX;
        for(unsigned id=0;id<a->count;++id){
            bool used=false;
            for(unsigned j=0;j<n;++j)if(ids[j]==id)used=true;
            if(used)continue;
            struct lamp_position l=a->pos[id];
            const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
            int32_t dx=(int32_t)p->x-xy[n][0],dy=(int32_t)p->y-xy[n][1];
            uint32_t d=(uint32_t)(dx*dx+dy*dy);
            if(d<best){best=d;ids[n]=(uint16_t)id;}
        }
    }
    return true;
}
uint32_t lamp_diag_rgb(const struct lamp_array *a,const struct fx_image *image,uint16_t id)
{
    if(!a||!image||id>=a->count)return 0;
    struct lamp_position l=a->pos[id];
    unsigned col=3u*(l.sw/2u)+(l.sw%2u),row=3u*l.group;
    return ((uint32_t)image->row[l.chip][row+2u][col]<<16)|
           ((uint32_t)image->row[l.chip][row+1u][col]<<8)|
            (uint32_t)image->row[l.chip][row][col];
}
int lamp_get(struct lamp_array *a,uint8_t id,uint16_t len,uint8_t *buf)
{
    if(!buf||!a->count)return -EINVAL;
    unsigned n=id==LAMP_ATTR?23u:id==LAMP_RESPONSE?29u:id==LAMP_CONTROL?2u:0u;
    if(!n||len<n)return -EINVAL;
    memset(buf,0,n);buf[0]=id;
    if(id==LAMP_ATTR){
        put16(buf+1,a->count);put32(buf+3,LAMP_WIDTH_UM);put32(buf+7,LAMP_HEIGHT_UM);
        put32(buf+11,1000);put32(buf+15,1); /* Keyboard */
        put32(buf+19,LAMP_INTERVAL_US);
    }else if(id==LAMP_RESPONSE){
        struct lamp_position l=a->pos[a->selected];
        const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
        put16(buf+1,a->selected);
        put32(buf+3,(uint32_t)p->x*LAMP_WIDTH_UM/RGB_GLOBAL_X_MAX);
        put32(buf+7,(uint32_t)p->y*LAMP_HEIGHT_UM/RGB_GLOBAL_Y_MAX);
        put32(buf+15,LAMP_LATENCY_US);put32(buf+19,p->trigger_valid?1u:2u);
        memset(buf+23,255,4);buf[27]=1; /* no fixed InputBinding: users can remap */
        a->selected=(uint16_t)((a->selected+1u)%a->count);
    }else buf[1]=!a->host;
    return (int)n;
}
static void pixel(struct lamp_array *a,unsigned id,const uint8_t *rgba)
{
    struct lamp_position p=a->pos[id];unsigned col=3u*(p.sw/2u)+(p.sw%2u);
    for(unsigned k=0;k<3;++k)
        a->staging.row[p.chip][3u*p.group+k][col]=(uint8_t)(((unsigned)rgba[2u-k]*rgba[3]+127u)/255u);
}
int lamp_set(struct lamp_array *a,uint8_t id,uint16_t len,const uint8_t *buf)
{
    if(!buf||!a->count)return -EINVAL;
    unsigned n=id==LAMP_REQUEST?2u:id==LAMP_MULTI?50u:id==LAMP_RANGE?9u:id==LAMP_CONTROL?1u:0u;
    if(!n)return -EINVAL;
    /* Windows may pad Feature reports to the largest report in this collection. */
    if(len>=n+1u&&len<=51u&&buf[0]==id)++buf;
    else if(len!=n)return -EINVAL;
    if(id==LAMP_REQUEST){unsigned i=le16(buf);a->selected=i<a->count?i:0;return 0;}
    if(id==LAMP_CONTROL){
        if(buf[0]>1)return -EINVAL;
        if(buf[0])lamp_reset(a);
        else if(!a->host){lamp_reset(a);a->host=true;}
        return 0;
    }
    if(!a->host)return 0; /* autonomous: ignore host colors */
    unsigned flags;
    if(id==LAMP_MULTI){
        unsigned count=buf[0];flags=buf[1];
        if(count>LAMP_SLOTS||flags>1)return -EINVAL;
        for(unsigned i=0;i<count;++i)if(le16(buf+2+2*i)>=a->count)return -EINVAL;
        for(unsigned i=0;i<count;++i)pixel(a,le16(buf+2+2*i),buf+18+4*i);
    }else{
        unsigned start=le16(buf+1),end=le16(buf+3);flags=buf[0];
        if(flags>1||start>end||end>=a->count)return -EINVAL;
        for(unsigned i=start;i<=end;++i)pixel(a,i,buf+5);
    }
    if(flags&1u){a->frame=a->staging;++a->frame_seq;}
    return 0;
}

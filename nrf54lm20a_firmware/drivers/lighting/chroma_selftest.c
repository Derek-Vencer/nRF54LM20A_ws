#include "chroma.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[RGB_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
/* Model the separate writable shadow and latched PWM banks. This is a
 * register-protocol model, not an optical/electrical simulation. */
struct sim {uint8_t regs[2][256],latched[2][256];unsigned int page;bool unlock,sdb;unsigned int updates;};
static int simulate(const struct chroma_plan *p,struct sim *s)
{
    if(p->count>CHROMA_MAX_OPS)return -9;
    for(size_t i=0;i<p->count;++i){
        struct chroma_op a=p->ops[i];unsigned int pg=s->page;
        if(a.read){if(s->regs[pg][a.reg]!=a.value)return -1;}
        else if(a.reg==0xff){if(a.value!=0xc5)return -2;s->unlock=true;}
        else if(a.reg==0xfe){if(!s->unlock||a.value>1)return -3;s->page=a.value;s->unlock=false;}
        else if(pg==1&&a.reg==0xdf){if(a.value!=0xae)return -4;memset(s->regs,0,sizeof(s->regs));memset(s->latched,0,sizeof(s->latched));s->page=0;s->updates=0;}
        else if(pg==1&&a.reg==0xfd){
            if(a.value||!s->sdb||!(s->regs[1][0x60]&1u))return -5;
            memcpy(s->latched,s->regs,sizeof(s->latched));++s->updates;
        }else s->regs[pg][a.reg]=a.value;
    }
    return 0;
}
static bool check_frame(struct sim *s,unsigned int chip,unsigned int count,uint8_t r,uint8_t g,uint8_t b)
{
    const uint8_t colors[]={b,g,r};unsigned int n=0;
    for(unsigned int group=1;group<=6;++group)for(unsigned int sw=1;sw<=(chip==2?6u:12u);++sw){
        bool on=chroma_static_populated(chip,sw,group)&&n<count;
        if(on)++n;
        for(unsigned int i=0;i<3;++i){uint8_t pg,reg;
            if(chroma_pwm_location(chip==2?6:12,sw,(group-1)*3+i+1,&pg,&reg)||s->latched[pg][reg]!=(on?colors[i]:0))return false;
        }
    }
    return n==count;
}
int main(void)
{
    CHECK(CHROMA_GCC_LAB==16u&&CHROMA_STATIC_MAX_PERCENT==100u);
    uint8_t pg,reg,addr;
    CHECK(!chroma_pwm_location(12,1,1,&pg,&reg)&&pg==0&&reg==1);
    CHECK(!chroma_pwm_location(12,12,14,&pg,&reg)&&pg==0&&reg==0xfb);
    CHECK(!chroma_pwm_location(12,12,15,&pg,&reg)&&pg==1&&reg==0x11);
    CHECK(!chroma_pwm_location(12,12,18,&pg,&reg)&&pg==1&&reg==0x47);
    CHECK(!chroma_pwm_location(6,6,14,&pg,&reg)&&pg==0&&reg==0xf2);
    CHECK(!chroma_pwm_location(6,6,18,&pg,&reg)&&pg==1&&reg==0x3e);
    CHECK(chroma_pwm_location(6,7,1,&pg,&reg)<0&&chroma_pwm_location(12,0,1,&pg,&reg)<0);
    CHECK(chroma_pwm_location(12,1,19,&pg,&reg)<0);
    const uint8_t addresses[]={0x60,0x61,0x62,0x63};
    CHECK(!chroma_media_address(addresses,7,&addr)&&addr==0x62);
    CHECK(!chroma_media_address(addresses,11,&addr)&&addr==0x63);
    CHECK(chroma_media_address(addresses,15,&addr)==-EADDRINUSE&&!addr);
    CHECK(chroma_media_address(addresses,3,&addr)==-ENODEV&&!addr);
    CHECK(chroma_media_address(addresses,6,&addr)==-ENODEV&&!addr);
    struct chroma_plan reset,p;struct sim s={0};
    CHECK(!chroma_reset_plan(&reset));
    for(unsigned int n=6;n<=12;n+=6)for(unsigned int sw=1;sw<=n;++sw)for(unsigned int g=1;g<=6;++g){
        s.sdb=false;CHECK(!simulate(&reset,&s));s.sdb=true;
        CHECK(!chroma_pixel_plan(&p,n,sw,g,17,42,81)&&!simulate(&p,&s)&&s.updates==1);
        CHECK(s.regs[1][0x60]==(n==6?0xb3:3)&&s.regs[1][0x61]==16u&&s.latched[1][0x61]==16u);
        const uint8_t bgr[]={81,42,17};
        for(unsigned int cs=1;cs<=18;++cs)for(unsigned int c=1;c<=n;++c){
            uint8_t v=(c==sw&&(cs-1)/3==g-1)?bgr[(cs-1)%3]:0;
            CHECK(!chroma_pwm_location(n,c,cs,&pg,&reg)&&s.latched[pg][reg]==v);
        }
    }
    CHECK(chroma_pixel_plan(&p,6,7,1,1,1,1)<0&&!p.count);
    CHECK(chroma_pixel_plan(&p,12,1,7,1,1,1)<0&&!p.count);
    CHECK(chroma_pixel_plan(&p,12,1,1,0,0,0)<0&&!p.count);
    CHECK(chroma_static_count(1)==66&&chroma_static_count(2)==64&&chroma_static_count(4)==32);
    CHECK(chroma_static_count(7)==162&&!chroma_static_count(0)&&!chroma_static_count(8));
    CHECK(chroma_static_load(7,255,0,0,100)==49470u);
    CHECK(chroma_static_load(7,255,255,255,100)==148410u);
    CHECK(chroma_static_load(7,255,255,255,49)<=CHROMA_LED_LOAD_LIMIT);
    CHECK(chroma_static_load(7,255,255,255,50)>CHROMA_LED_LOAD_LIMIT);
    CHECK(!chroma_static_populated(2,2,3)&&!chroma_static_populated(2,4,3));
    CHECK(!chroma_static_populated(3,1,1)&&!chroma_static_populated(2,7,1));
    CHECK(chroma_scale(255,10)==26&&chroma_scale(255,25)==64&&chroma_scale(255,100)==255);
    for(unsigned int chip=0;chip<3;++chip){
        unsigned int full=chroma_static_count((uint8_t)(1u<<chip));
        for(unsigned int percent=1;percent<=CHROMA_STATIC_MAX_PERCENT;++percent){
            s.sdb=false;CHECK(!simulate(&reset,&s));s.sdb=true;
            uint8_t r=chroma_scale(255,(uint8_t)percent),g=chroma_scale(128,(uint8_t)percent),b=chroma_scale(64,(uint8_t)percent);
            CHECK(!chroma_static_plan(&p,chip,255,128,64,(uint8_t)percent)&&!simulate(&p,&s)&&!s.updates);
            CHECK(!(s.regs[1][0x60]&1u));
            CHECK(!chroma_update_plan(&p,chip)&&simulate(&p,&s)<0&&!s.updates);
            CHECK(!chroma_static_enable_plan(&p,chip)&&!simulate(&p,&s)&&!s.updates);
            CHECK(!chroma_update_plan(&p,chip)&&!simulate(&p,&s)&&s.updates==1);
            CHECK(!chroma_frame_plan(&p,chip,full,r,g,b,true)&&!simulate(&p,&s)&&check_frame(&s,chip,full,r,g,b));
            CHECK(s.regs[1][0x61]==16u&&s.latched[1][0x61]==16u);
            /* An unexpected register value after Update must fail readback. */
            s.regs[0][1]^=1;CHECK(simulate(&p,&s)<0);s.regs[0][1]^=1;
        }
        for(unsigned int count=1;count<=16;count*=2)for(unsigned int color=0;color<4;++color){
            uint8_t r=color==0||color==3?255:0,g=color==1||color==3?255:0,b=color==2||color==3?255:0;
            CHECK(chroma_multi_count_valid(count));s.sdb=false;CHECK(!simulate(&reset,&s));s.sdb=true;
            CHECK(!chroma_frame_plan(&p,chip,count,r,g,b,false)&&!simulate(&p,&s));
            CHECK(!chroma_static_enable_plan(&p,chip)&&!simulate(&p,&s));
            CHECK(!chroma_update_plan(&p,chip)&&!simulate(&p,&s));
            CHECK(!chroma_frame_plan(&p,chip,count,r,g,b,true)&&!simulate(&p,&s)&&check_frame(&s,chip,count,r,g,b));
            CHECK(s.regs[1][0x61]==16u&&s.latched[1][0x61]==16u);
        }
    }
    CHECK(!chroma_multi_count_valid(0)&&!chroma_multi_count_valid(3)&&!chroma_multi_count_valid(17));
    CHECK(chroma_static_plan(&p,0,255,255,255,101)<0&&!p.count);
    CHECK(chroma_static_plan(&p,3,255,255,255,10)<0&&!p.count);
    CHECK(chroma_static_plan(&p,0,0,0,0,10)<0&&!p.count);
    CHECK(chroma_static_plan(&p,0,255,0,0,0)<0&&!p.count);
    CHECK(chroma_frame_plan(&p,2,33,255,0,0,false)<0&&!p.count);
    puts("[RGB_BOOST_SELFTEST] PASS: GCC 16 written and latched in pixel, static and multi register model; PWM cap 100%");
    puts("[RGB_SELFTEST] PASS: legacy pixel, BGR, mapping and address ambiguity");
    puts("[RGB_STATIC_FIX_SELFTEST] PASS: 162 positions, sparse frame, SSD before Update, post-Update readback, 1/2/4/8/16 pixels, caps");
    return 0;
}

#include "rgb_fx.h"
#include "rgb_profile.h"
#include "chroma.h"
#include "rgb_physical_map.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("[RGB_FX_SELFTEST] FAIL line=%d\n",__LINE__);return 1;}}while(0)
static struct fx_scene scene;
static struct fx_image image;
static struct fx_ripple_bank waves,first,second;
static unsigned int nonzero(void)
{
    unsigned int count=0;
    for(unsigned int i=0;i<3u;++i)for(unsigned int g=0;g<6u;++g)for(unsigned int w=0;w<12u;++w){
        unsigned int col=3u*(w/2u)+w%2u;
        bool on=false;
        for(unsigned int k=0;k<3u;++k){
            uint8_t v=image.row[i][g*3u+k][col];
            if(v)on=true;
            if(!chroma_static_populated(i,w+1u,g+1u)&&v)return 9999u;
        }
        if(on)++count;
    }
    for(unsigned int i=0;i<3u;++i)for(unsigned int j=0;j<18u;++j)
        for(unsigned int k=0;k<18u;++k)
            if((k%3u==2u||k>=fx_row_bytes(i))&&image.row[i][j][k])return 9999u;
    return count;
}
static bool pixel_on(unsigned int i,unsigned int g,unsigned int w)
{
    unsigned int col=3u*(w/2u)+w%2u;
    return image.row[i][g*3u][col]||image.row[i][g*3u+1u][col]||image.row[i][g*3u+2u][col];
}
int main(void)
{
    CHECK(rgb_physical_map_valid());
    CHECK(rgb_wave_hue(0,0)==0&&rgb_wave_hue(1365,512)==0&&rgb_wave_hue(2730,1024)==0);
    CHECK(rgb_physical_distance(0,0,300,400)==500);
    struct fx_power_config power={60,1000,300,15};
    CHECK(fx_power_valid(&power));power.timeout=3601;CHECK(!fx_power_valid(&power));
    struct fx_fade fade={20480,20480,100,0};
    fx_fade_target(&fade,3840,1000,100);
    CHECK(fx_fade_value(&fade,100)==20480&&fx_fade_value(&fade,600)==12160&&fx_fade_value(&fade,1100)==3840);
    fx_fade_target(&fade,20480,300,600);
    CHECK(fx_fade_value(&fade,600)==12160&&fx_fade_value(&fade,900)==20480);
    fade=(struct fx_fade){20480,3840,UINT32_MAX-99u,1000};
    CHECK(fx_fade_value(&fade,400)==12160);
    uint32_t ph=fx_phase_step(0,2000,8000,false);
    CHECK(ph==UINT32_C(0x40000000)&&fx_phase_step(ph,0,8000,true)==ph&&fx_phase_step(ph,2000,8000,true)==0);
    struct fx_config cycle={FX_CYCLE,7,100,255,0,0,30,1,8000};
    for(uint32_t n=0;n<8000u;n+=17u){
        fx_render(&image,&scene,&waves,&cycle,n,n);
        CHECK(!fx_limit_frame(&image)&&nonzero()==162);
        CHECK(fx_chip_load(&image,0)+fx_chip_load(&image,1)+fx_chip_load(&image,2)==49470u);
    }
    puts("[RGB_POWER_SELFTEST] PASS fade, wake reversal, wrap, phase direction, constant load Color Cycle");
    struct fx_config c={FX_STATIC,7,25,255,255,255,30,0,2000};
    CHECK(fx_config_valid(&c));fx_render(&image,&scene,&waves,&c,1000,0);
    CHECK(nonzero()==162);
    c.scope=1;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==66);
    c.scope=2;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==64);
    c.scope=4;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==32);
    c.scope=7;c.pct=0;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==0);
    c.pct=101;CHECK(!fx_config_valid(&c));c.pct=100;
    c.mode=FX_STATIC;fx_render(&image,&scene,&waves,&c,1000,0);
    CHECK(nonzero()==162&&image.row[0][0][0]==255&&image.row[0][1][0]==255&&image.row[0][2][0]==255);
    CHECK(fx_chip_load(&image,0)+fx_chip_load(&image,1)+fx_chip_load(&image,2)==148410u);
    CHECK(fx_limit_frame(&image)&&nonzero()==162&&image.row[0][0][0]==127);
    CHECK(fx_chip_load(&image,0)+fx_chip_load(&image,1)+fx_chip_load(&image,2)<=CHROMA_LED_LOAD_LIMIT);
    c.g=c.b=0;fx_render(&image,&scene,&waves,&c,1000,0);
    CHECK(!fx_limit_frame(&image)&&image.row[0][2][0]==255);
    c.g=c.b=255;c.pct=25;
    c.mode=FX_BREATH;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==0);
    fx_render(&image,&scene,&waves,&c,2000,1000);CHECK(nonzero()==162);
    c.mode=FX_CYCLE;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==162);
    c.mode=FX_WAVE;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==162);
    c.mode=FX_REACTIVE;fx_render(&image,&scene,&waves,&c,1000,0);CHECK(nonzero()==0);
    const struct rgb_physical_position *origin=0,*target=0,*other=0;
    unsigned int oi=0,og=0,ow=0,ti=0,tg=0,tw=0;
    for(unsigned int i=0;i<FX_CHIPS;++i)for(unsigned int g=0;g<FX_GROUPS;++g)
        for(unsigned int w=0;w<FX_SWITCHES;++w){
            const struct rgb_physical_position *p=&rgb_physical_map[i][g][w];
            if(!p->position_valid)continue;
            if(!origin&&p->trigger_valid){origin=p;oi=i;og=g;ow=w;}
            else if(!other&&p->trigger_valid)other=p;
            if(!target&&!p->trigger_valid){target=p;ti=i;tg=g;tw=w;}
        }
    CHECK(origin&&target&&other);
    scene.press[origin->s][origin->r]=1000;
    fx_render(&image,&scene,&waves,&c,1100,0);CHECK(nonzero()==1&&pixel_on(oi,og,ow));
    scene.layout[oi][og][ow].valid=2;
    fx_render(&image,&scene,&waves,&c,1100,0);CHECK(nonzero()==0);
    scene.layout[oi][og][ow].valid=0;
    fx_render(&image,&scene,&waves,&c,1700,0);CHECK(nonzero()==0);
    c.mode=FX_RIPPLE;
    struct fx_press_event e={1000,origin->r,origin->s};
    CHECK(fx_ripple_add(&waves,&scene,e,1000));
    fx_render(&image,&scene,&waves,&c,1000,0);CHECK(pixel_on(oi,og,ow));
    uint32_t arrival=rgb_physical_distance(origin->x,origin->y,target->x,target->y)/3u;
    CHECK(arrival<1600u);
    fx_render(&image,&scene,&waves,&c,1000u+arrival,0);CHECK(pixel_on(ti,tg,tw));
    first=waves;
    CHECK(fx_ripple_add(&waves,&scene,(struct fx_press_event){1200,other->r,other->s},1200));
    second.count=1;second.wave[0]=waves.wave[1];
    /* Same-key re-press creates a third independent wave; no old event overwritten. */
    CHECK(fx_ripple_add(&waves,&scene,(struct fx_press_event){1400,origin->r,origin->s},1400));
    CHECK(waves.count==3&&waves.wave[0].at==1000&&waves.wave[1].at==1200&&waves.wave[2].at==1400);
    for(unsigned int x=0;x<=4095u;x+=83u)for(unsigned int y=0;y<=1318u;y+=71u){
        uint32_t a=fx_ripple_level(&first,x,y,1500),b=fx_ripple_level(&second,x,y,1500);
        CHECK(fx_ripple_level(&waves,x,y,1500)>=a&&fx_ripple_level(&waves,x,y,1500)>=b);
    }
    fx_ripple_prune(&waves,2600);CHECK(waves.count==2&&waves.wave[0].at==1200);
    fx_ripple_prune(&waves,2800);CHECK(waves.count==1&&waves.wave[0].at==1400);
    fx_ripple_prune(&waves,3000);CHECK(waves.count==0);
    fx_render(&image,&scene,&waves,&c,3000,0);CHECK(nonzero()==0);
    /* Burst overload rejects newest, preserving every admitted wave. */
    for(unsigned int j=0;j<FX_RIPPLE_CAP;++j)
        CHECK(fx_ripple_add(&waves,&scene,(struct fx_press_event){4000u+j,origin->r,origin->s},4200));
    CHECK(!fx_ripple_add(&waves,&scene,(struct fx_press_event){4201,origin->r,origin->s},4201));
    CHECK(waves.count==FX_RIPPLE_CAP&&waves.dropped==1&&waves.wave[0].at==4000);
    fx_ripple_prune(&waves,6000);CHECK(waves.count==0);
    CHECK(fx_ripple_add(&waves,&scene,(struct fx_press_event){UINT32_MAX-99u,origin->r,origin->s},100));
    CHECK(fx_ripple_level(&waves,origin->x,origin->y,100)==0); /* radius 600, center dark */
    fx_ripple_prune(&waves,1500);CHECK(waves.count==0);
    c.mode=FX_CUSTOM;scene.custom[2][0][0]=(struct fx_color){255,128,0};
    scene.custom[2][2][1]=(struct fx_color){255,255,255}; /* excluded */
    fx_render(&image,&scene,&waves,&c,1000,0);
    CHECK(nonzero()==1&&image.row[2][0][0]==0&&image.row[2][1][0]==32&&image.row[2][2][0]==64);
    c.pct=100;fx_render(&image,&scene,&waves,&c,1000,0);
    CHECK(nonzero()==1&&image.row[2][0][0]==0&&image.row[2][1][0]==128&&image.row[2][2][0]==255);
    c.fps=31;CHECK(!fx_config_valid(&c));
    static struct fx_keypress_bank keys;
    static struct fx_scene clean,loaded;
    static struct fx_image base;
    static uint8_t record[FX_SETTINGS_BYTES];
    struct fx_saved settings,decoded;
    fx_settings_defaults(&settings,&clean);
    CHECK(settings.enabled==1&&settings.general.mode==FX_WAVE&&settings.general.pct==80&&settings.keypress.enabled==1&&settings.keypress.mode==1&&settings.keypress.speed==2);
    fx_render_phase(&base,&clean,&waves,&settings.general,1000,1234567,20480);
    image=base;fx_keypress_mix(&image,&clean,&keys,1000);CHECK(!memcmp(&image,&base,sizeof(image)));
    CHECK(fx_keypress_add(&keys,&clean,&settings.keypress,(struct fx_press_event){1000,origin->r,origin->s},1000));
    fx_keypress_mix(&image,&clean,&keys,1000);
    unsigned int col=3u*(ow/2u)+(ow%2u);
    CHECK(image.row[oi][3u*og][col]==204&&image.row[oi][3u*og+1u][col]==204&&image.row[oi][3u*og+2u][col]==204);
    CHECK(fx_keypress_add(&keys,&clean,&settings.keypress,(struct fx_press_event){1200,origin->r,origin->s},1200));
    settings.keypress.mode=2;settings.keypress.speed=0;
    CHECK(fx_keypress_add(&keys,&clean,&settings.keypress,(struct fx_press_event){1300,origin->r,origin->s},1300));
    fx_keypress_prune(&keys,1700);CHECK(keys.count==2&&keys.event[0].at==1200&&keys.event[1].cfg.mode==2);
    fx_keypress_prune(&keys,4499);CHECK(keys.count==1);fx_keypress_prune(&keys,4500);CHECK(!keys.count);
    for(unsigned int j=0;j<FX_RIPPLE_CAP;++j)CHECK(fx_keypress_add(&keys,&clean,&settings.keypress,(struct fx_press_event){5000+j,origin->r,origin->s},5200));
    CHECK(!fx_keypress_add(&keys,&clean,&settings.keypress,(struct fx_press_event){5201,origin->r,origin->s},5201)&&keys.dropped==1&&keys.event[0].at==5000);
    for(unsigned int mode=FX_OFF;mode<=FX_CUSTOM;++mode){
        settings.general.mode=(uint8_t)mode;fx_render_phase(&image,&clean,&waves,&settings.general,5200,1234567,20480);
        fx_keypress_mix(&image,&clean,&keys,5200);fx_limit_frame(&image);
        CHECK(fx_chip_load(&image,0)+fx_chip_load(&image,1)+fx_chip_load(&image,2)<=CHROMA_LED_LOAD_LIMIT&&nonzero()!=9999);
    }
    settings.enabled=0;settings.reverse=1;settings.power.timeout=123;settings.keypress.enabled=0;settings.keypress.r=17;
    clean.custom[oi][og][ow]=(struct fx_color){23,45,67};clean.layout[oi][og][ow]=(struct fx_binding){origin->r,origin->s,0,0,1};
    fx_settings_pack(record,&settings,&clean);CHECK(fx_settings_unpack(record,&decoded,&loaded));
    CHECK(!decoded.enabled&&decoded.reverse&&decoded.power.timeout==123&&decoded.keypress.mode==2&&!decoded.keypress.enabled&&decoded.keypress.r==17);
    CHECK(loaded.custom[oi][og][ow].g==45&&loaded.layout[oi][og][ow].valid==1);
    settings.general.mode=FX_OFF;settings.enabled=1;settings.keypress.enabled=1;
    fx_settings_pack(record,&settings,&clean);CHECK(fx_settings_unpack(record,&decoded,&loaded));
    CHECK(decoded.enabled&&decoded.general.mode==FX_OFF&&decoded.keypress.enabled);
    fx_render_phase(&image,&loaded,&waves,&decoded.general,5200,1234567,20480);CHECK(nonzero()==0);
    memset(&keys,0,sizeof(keys));decoded.keypress=(struct fx_keypress_config){1,1,2,255,255,255};
    CHECK(fx_keypress_add(&keys,&loaded,&decoded.keypress,(struct fx_press_event){5200,origin->r,origin->s},5200));
    fx_keypress_mix(&image,&loaded,&keys,5200);CHECK(nonzero()>=1&&image.row[oi][3u*og][col]==204);
    fx_keypress_prune(&keys,5850);fx_render_phase(&image,&loaded,&waves,&decoded.general,5850,1234567,20480);
    fx_keypress_mix(&image,&loaded,&keys,5850);CHECK(nonzero()==0);
    decoded.general.mode=FX_WAVE;fx_render_phase(&base,&loaded,&waves,&decoded.general,6000,1234567,20480);
    decoded.keypress.speed=4;fx_render_phase(&image,&loaded,&waves,&decoded.general,6000,1234567,20480);CHECK(!memcmp(&base,&image,sizeof(base)));
    puts("[RGB_INDEPENDENT_SELFTEST] PASS main OFF, overlay only, expiry, saved OFF, independent speed");
    record[21]=5;CHECK(!fx_settings_unpack(record,&decoded,&loaded));
    fx_settings_defaults(&decoded,&loaded);CHECK(decoded.enabled&&decoded.general.mode==FX_WAVE&&decoded.power.timeout==60&&decoded.keypress.mode==1&&loaded.layout[oi][og][ow].valid==0&&!loaded.custom[oi][og][ow].g);
    puts("[RGB_DUAL_SELFTEST] PASS independent events, fixed 80%, speed, MAX blend, all modes, overload, settings roundtrip/defaults");
    puts("[RGB_RIPPLE_SELFTEST] PASS independent repeated press, 128 waves, MAX blend, individual expiry, overload and clock wrap");
    puts("[RGB_FX_SELFTEST] PASS physical map, global wave, smooth breathing, reactive, unbound ripple, BGR and weighted load cap");
    static struct fx_profiles profiles;
    struct fx_saved profile_cfg;
    static struct fx_scene profile_scene;
    static uint8_t profile_seed[FX_SETTINGS_BYTES];
    struct fx_power_config shared={90,1000,300,15};
    fx_settings_defaults(&profile_cfg,&profile_scene);
    fx_settings_pack(profile_seed,&profile_cfg,&profile_scene);
    fx_profiles_seed(&profiles,profile_seed,1,true);
    CHECK(profiles.active==1&&profiles.saved_mask==7);
    profile_cfg.general.mode=FX_OFF;profile_cfg.keypress.mode=2;profile_cfg.keypress.speed=4;
    profile_scene.press[0][0]=1234;
    fx_profiles_capture(&profiles,&profile_cfg,&profile_scene,false);
    CHECK(profiles.saved_mask==5);
    CHECK(fx_profiles_restore(&profiles,0,&profile_cfg,&profile_scene,&shared));
    CHECK(profile_cfg.general.mode==FX_WAVE&&profile_cfg.keypress.mode==1&&profile_cfg.power.timeout==90);
    profile_cfg.general.pct=44;fx_profiles_capture(&profiles,&profile_cfg,&profile_scene,true);
    CHECK(fx_profiles_restore(&profiles,1,&profile_cfg,&profile_scene,&shared));
    CHECK(profile_cfg.general.mode==FX_OFF&&profile_cfg.keypress.mode==2&&profile_cfg.keypress.speed==4&&profile_scene.press[0][0]==0);
    CHECK(fx_profiles_restore(&profiles,2,&profile_cfg,&profile_scene,&shared));
    CHECK(profile_cfg.general.pct==80&&profile_cfg.keypress.speed==2);
    CHECK(fx_profiles_restore(&profiles,0,&profile_cfg,&profile_scene,&shared)&&profile_cfg.general.pct==44);
    CHECK(!fx_profiles_restore(&profiles,3,&profile_cfg,&profile_scene,&shared));
    puts("[RGB_PROFILE_SELFTEST] PASS 3 profiles, migration seed, RAM retention, shared standby, event reset, saved mask");
    uint8_t locks[FX_S][FX_R]={{0}};
    /* Full PWM regardless of animation/standby; release restores fresh frame. */
    for(unsigned int color=1;color<=5u;++color){
        memset(&image,0,sizeof(image));locks[origin->s][origin->r]=(uint8_t)color;
        CHECK(!fx_lock_overlay(&image,locks));
        static const uint8_t bgr[5][3]={{0,0,255},{0,255,0},{255,0,0},{255,0,255},{255,255,255}};
        for(unsigned int k=0;k<3u;++k)CHECK(image.row[oi][3u*og+k][col]==bgr[color-1u][k]);
    }
    memset(&image,255,sizeof(image));CHECK(fx_lock_overlay(&image,locks));
    CHECK(image.row[oi][3u*og][col]==255&&image.row[oi][3u*og+1u][col]==255&&image.row[oi][3u*og+2u][col]==255);
    CHECK(fx_chip_load(&image,0)+fx_chip_load(&image,1)+fx_chip_load(&image,2)<=CHROMA_LED_LOAD_LIMIT);
    memset(locks,0,sizeof(locks));memset(&image,0,sizeof(image));image.row[oi][3u*og][col]=37;
    CHECK(!fx_lock_overlay(&image,locks)&&image.row[oi][3u*og][col]==37);
    puts("[RGB_LOCK_SELFTEST] PASS five colors, full PWM, load priority, unlock restores base");
    memset(&image,255,sizeof(image));
    CHECK(!fx_channel_frame(&image,true,origin->r,origin->s));
    CHECK(image.row[oi][3u*og][col]==255&&image.row[oi][3u*og+1u][col]==0&&image.row[oi][3u*og+2u][col]==0);
    unsigned int blue=0;
    for(unsigned int i=0;i<FX_CHIPS;++i)for(unsigned int g=0;g<FX_GROUPS;++g)
        for(unsigned int w=0;w<FX_SWITCHES;++w){
            const struct rgb_physical_position *p=&rgb_physical_map[i][g][w];
            unsigned int c=3u*(w/2u)+(w%2u);
            bool match=p->trigger_valid&&p->r==origin->r&&p->s==origin->s&&chroma_static_populated(i,w+1u,g+1u);
            CHECK(image.row[i][3u*g][c]==(match?255u:0u));
            CHECK(image.row[i][3u*g+1u][c]==0&&image.row[i][3u*g+2u][c]==0);
            if(match)++blue;
        }
    CHECK(blue>0);
    CHECK(!fx_channel_frame(&image,false,origin->r,origin->s));
    CHECK(!fx_chip_load(&image,0)&&!fx_chip_load(&image,1)&&!fx_chip_load(&image,2));
    puts("[RGB_CHANNEL_SELFTEST] PASS exclusive blue key, black off frame");
    return 0;
}

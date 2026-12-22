#include <assert.h>
#include <stdio.h>
#include "wireless_power_diag.h"

static int sda,scl,reads,sets,stretch,abort_after,gate_reads;
static unsigned elapsed;
static int samples[19]; /* 3 ACKs + 16 received bits */
static bool busy;
static int set(bool clk,int release)
{
    ++sets;
    if(clk)scl=release;else sda=release;
    return 0;
}
static int get(bool clk)
{
    if(clk){
        if(stretch && sets && scl){--stretch;return 0;}
        return scl;
    }
    if(busy)return 0;
    if(sets && reads>=2 && reads<21 && scl && sda){
        return samples[reads++-2];
    }
    ++reads;
    return sda;
}
static bool allowed(void){return !abort_after||++gate_reads<abort_after;}
static void delay(unsigned us){elapsed+=us;}
static const struct wl_diag_bus bus={set,get,allowed,delay};
static void init(void)
{
    sda=scl=1;reads=sets=stretch=abort_after=gate_reads=0;elapsed=0;busy=false;
    for(unsigned i=0;i<19;i++)samples[i]=0;
    /* Voltage response 0x0e74, little endian. */
    for(unsigned i=0;i<8;i++){
        samples[3+i]=!!(0x74&(0x80>>i));
        samples[11+i]=!!(0x0e&(0x80>>i));
    }
}
int main(void)
{
    init();struct wl_diag_result r=wl_diag_probe(&bus,5);
    assert(!r.rc && r.address_w==1 && r.pointer==1 && r.address_r==1 && r.voltage==0x0e74);
    unsigned fast=elapsed;
    init();r=wl_diag_probe(&bus,10);
    assert(!r.rc && r.voltage==0x0e74 && elapsed>fast);
    init();samples[0]=1;r=wl_diag_probe(&bus,5);
    assert(r.rc==-ENXIO && r.address_w==0 && r.pointer==-1 && r.address_r==-1 && sda && scl);
    init();samples[1]=1;r=wl_diag_probe(&bus,5);
    assert(r.rc==-ENXIO && r.address_w==1 && r.pointer==0 && r.address_r==-1);
    init();samples[2]=1;r=wl_diag_probe(&bus,5);
    assert(r.rc==-ENXIO && r.address_w==1 && r.pointer==1 && r.address_r==0);
    init();busy=true;r=wl_diag_probe(&bus,5);assert(r.rc==-EBUSY && !sets);
    init();stretch=4000;r=wl_diag_probe(&bus,5);assert(!r.rc && elapsed>=4000);
    init();stretch=7000;r=wl_diag_probe(&bus,5);assert(r.rc==-ETIMEDOUT && sda && scl);
    init();abort_after=1;r=wl_diag_probe(&bus,5);assert(r.rc==-ECANCELED && !sets);
    init();abort_after=15;r=wl_diag_probe(&bus,5);assert(r.rc==-ECANCELED && sda && scl);
    assert(wl_ts_name(5)[0]=='P' && wl_ts_name(7)[0]=='B');
    puts("WIRELESS_POWER_DIAG_SELFTEST PASS");
}

/* Portable bounded counters and extension protocol regression test. */
#include "rf_lab_perf.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    struct rf_perf_hist hist={0};
    struct rf_perf_rssi r={0};
    uint8_t q[32]={0};
    memcpy(q,"RPT2",4);q[4]=5;
    assert(!rf_lab_request_valid(q,true));
    assert(rf_perf_request_valid(q,true));
    assert(!rf_perf_request_valid(q,false));
    q[31]=1;assert(!rf_perf_request_valid(q,true));q[31]=0;
    q[4]=4;assert(rf_perf_request_valid(q,false));
    assert(!rf_lab_request_valid(q,false));
    for(unsigned i=0;i<1000;i++){
        rf_perf_hist_add(&hist,i<600,(i%4)+1);
        rf_perf_rssi_add(&r,(i%2)?-128:127);
    }
    for(unsigned i=0;i<4;i++){assert(hist.ok[i]==150);assert(hist.fail[i]==100);}
    assert(r.n==1000&&r.min==-128&&r.max==127&&r.sum==-500&&r.squares==16256500);
    rf_perf_hist_add(&hist,true,0);rf_perf_hist_add(&hist,false,99);
    assert(hist.ok[4]==1&&hist.fail[4]==1);
    puts("RF_LAB_PERF_SELFTEST PASS");
    return 0;
}

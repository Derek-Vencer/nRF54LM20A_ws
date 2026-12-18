#include "factory_hold.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    struct km_factory_hold h={0};
    assert(!km_factory_hold_update(&h,true,true,100));
    assert(!km_factory_hold_update(&h,true,true,10099));
    assert(km_factory_hold_update(&h,true,true,10100));
    assert(!km_factory_hold_update(&h,true,true,20100));
    assert(!km_factory_hold_update(&h,false,true,20101));
    assert(!km_factory_hold_update(&h,true,true,20200));
    assert(!km_factory_hold_update(&h,false,true,25000));
    assert(!km_factory_hold_update(&h,true,true,26000));
    assert(!km_factory_hold_update(&h,true,false,30000));
    assert(!km_factory_hold_update(&h,true,true,50000));
    assert(!km_factory_hold_update(&h,false,true,50001));
    assert(!km_factory_hold_update(&h,true,true,UINT32_MAX-4999u));
    assert(!km_factory_hold_update(&h,true,true,4999u));
    assert(km_factory_hold_update(&h,true,true,5000u));
    puts("[FACTORY_HOLD_SELFTEST] PASS 10s, once, early release, DFU/extra-key lock, clock wrap");
    return 0;
}

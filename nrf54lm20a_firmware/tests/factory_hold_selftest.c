#include "factory_hold.h"
#include "factory_request.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    const uint8_t valid[]={0xfa,3,'N','V',1},legacy[]={0xfa,3,0,0,0};
    const uint8_t probe[]={0xfa,3,'N','V',0};
    assert(factory_probe_request(probe,sizeof(probe)));
    assert(!factory_probe_request(valid,sizeof(valid)));
    assert(!factory_probe_request(probe,4));
    assert(!factory_probe_request(legacy,sizeof(legacy)));
    assert(!factory_probe_request(NULL,0));
    assert(factory_request_status(probe,sizeof(probe),true,true)==-EINVAL);
    assert(factory_request_status(valid,sizeof(valid),true,true)==0);
    assert(factory_request_status(valid,sizeof(valid),false,true)==-EBUSY);
    assert(factory_request_status(valid,sizeof(valid),true,false)==-EBUSY);
    assert(factory_request_status(valid,sizeof(valid),false,false)==-EBUSY);
    assert(factory_request_status(legacy,sizeof(legacy),true,true)==-EINVAL);
    assert(factory_request_status(valid,4,true,true)==-EINVAL);
    assert(factory_request_status(NULL,0,true,true)==-EINVAL);
    puts("[FACTORY_REQUEST_SELFTEST] PASS valid, invalid, DFU refusal, idle refusal");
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

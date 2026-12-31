/* Host-side test of V2 request validation and bitmap format. */
#include "rf_lab_v2.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    uint8_t q[32]={0},b[RF_LAB_BITMAP_BYTES]={0},out[32];
    memcpy(q,"RPT2",4);q[4]=1;q[5]=40;q[6]=2;q[7]=0;q[8]=(uint8_t)-4;
    assert(rf_lab_request_valid(q,true));
    struct rf_lab_cfg c=rf_lab_cfg_read(q);
    assert(c.channel==40&&c.phy==2&&c.noack==0&&c.power==-4);
    q[5]=81;assert(!rf_lab_request_valid(q,true));q[5]=2;
    q[6]=3;assert(!rf_lab_request_valid(q,true));q[6]=1;
    q[7]=2;assert(!rf_lab_request_valid(q,true));q[7]=1;
    q[8]=4;assert(!rf_lab_request_valid(q,true));q[8]=0;
    assert(rf_lab_request_valid(q,false));
    q[31]=1;assert(!rf_lab_request_valid(q,false));q[31]=0;
    memset(q+5,0,27);q[4]=3;q[5]=4;assert(rf_lab_request_valid(q,true));
    q[5]=5;assert(!rf_lab_request_valid(q,false));
    q[4]=4;q[5]=0;assert(rf_lab_request_valid(q,true));assert(!rf_lab_request_valid(q,false));
    assert(rf_lab_mark(b,0));assert(!rf_lab_mark(b,0));
    assert(rf_lab_mark(b,199));assert(rf_lab_mark(b,200));assert(rf_lab_mark(b,999));
    assert(!rf_lab_mark(b,1000));
    rf_lab_bitmap_reply(out,"RBM2",0,b);
    assert(!memcmp(out,"RBM2",4)&&out[4]==0&&out[5]==5&&out[6]==0);
    assert(out[7]==1&&out[31]==128);
    rf_lab_bitmap_reply(out,"RBM2",4,b);
    assert(out[31]==128);
    puts("RF_LAB_V2_SELFTEST PASS");
    return 0;
}

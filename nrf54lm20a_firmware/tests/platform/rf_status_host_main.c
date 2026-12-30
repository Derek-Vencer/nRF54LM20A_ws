#include "rf_status.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    uint8_t b[RF_STATUS_SIZE];
    struct rf_status s={.channel=255,.rx_age_ms=UINT32_MAX};
    assert(rf_status_encode(&s,b));assert(b[5]==255&&b[6]==0&&b[7]==0);
    s.flags=RF_STATUS_CHANNEL_VALID|RF_STATUS_ACTIVE|RF_STATUS_AUTHENTICATED|
            RF_STATUS_RSSI_VALID|RF_STATUS_COUNTERS_VALID;
    s.channel=40;s.phy_mbps=2;s.rssi_dbm=-55;s.rx_age_ms=9;
    s.tx=123;s.rx=120;s.ack=118;s.retry=5;
    assert(rf_status_encode(&s,b));
    assert(b[4]==31&&b[5]==40&&b[6]==0x88&&b[7]==0x09&&b[8]==201);
    assert(b[9]==2&&b[12]==123&&b[16]==120&&b[20]==118&&b[24]==5&&b[28]==9);
    s.channel=81;assert(!rf_status_encode(&s,b));
    s.channel=1;assert(!rf_status_encode(&s,b));
    s.channel=2;assert(rf_status_encode(&s,b));
    s.channel=80;assert(rf_status_encode(&s,b));
    s.flags=RF_STATUS_ACTIVE;assert(!rf_status_encode(&s,b));
    s.flags=0x80;assert(!rf_status_encode(&s,b));
    puts("RF_STATUS_SELFTEST PASS");
    return 0;
}

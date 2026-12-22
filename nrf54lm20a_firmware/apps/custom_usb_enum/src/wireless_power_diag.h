#ifndef WIRELESS_POWER_DIAG_H
#define WIRELESS_POWER_DIAG_H
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>

/* Single-owner, open-drain GPIO I2C diagnostic. A high output releases
 * the line; never reconfigure pins or send a configuration command. */
struct wl_diag_bus {
    int (*set)(bool clock, int release);
    int (*get)(bool clock);
    bool (*allowed)(void);
    void (*delay)(unsigned us);
};
struct wl_diag_result {
    int rc, stop_rc;
    int address_w, pointer, address_r; /* -1 not sampled, 0 NACK, 1 ACK */
    uint16_t voltage;
};
static inline const char *wl_ts_name(uint8_t fault)
{
    static const char *const names[] = {"NORMAL","COLD_OR_BIAS_OFF","HOT",
        "COOL","WARM","PRECOOL","PREWARM","BIAS_FAULT"};
    return names[fault & 7u];
}
static inline int wl_diag_high(const struct wl_diag_bus *b, unsigned half)
{
    int rc=b->set(true,1);
    if(rc)return rc;
    for(unsigned n=0;n<6000;n++){
        if(!b->allowed())return -ECANCELED;
        rc=b->get(true);
        if(rc<0)return rc;
        if(rc){b->delay(half);return 0;}
        b->delay(1);
    }
    return -ETIMEDOUT;
}
static inline int wl_diag_bit(const struct wl_diag_bus *b, unsigned half,
                              int release, int *sample)
{
    if(!b->allowed())return -ECANCELED;
    int rc=b->set(false,release);
    if(rc)return rc;
    b->delay(half);
    rc=wl_diag_high(b,half);
    if(rc)return rc;
    if(sample){
        *sample=b->get(false);
        if(*sample<0)return *sample;
    }
    return b->set(true,0);
}
static inline int wl_diag_byte(const struct wl_diag_bus *b,unsigned half,
                               uint8_t v,int *ack)
{
    for(unsigned i=0;i<8;i++){
        int rc=wl_diag_bit(b,half,!!(v&0x80),0);
        if(rc)return rc;
        v <<= 1;
    }
    int sample;
    int rc=wl_diag_bit(b,half,1,&sample);
    if(rc)return rc;
    *ack=!sample;
    return *ack?0:-ENXIO;
}
static inline int wl_diag_read(const struct wl_diag_bus *b,unsigned half,
                               uint8_t *v,bool last)
{
    *v=0;
    for(unsigned i=0;i<8;i++){
        int sample;
        int rc=wl_diag_bit(b,half,1,&sample);
        if(rc)return rc;
        *v=(uint8_t)((*v<<1)|!!sample);
    }
    return wl_diag_bit(b,half,last?1:0,0);
}
static inline struct wl_diag_result wl_diag_probe(const struct wl_diag_bus *b,
                                                   unsigned half)
{
    struct wl_diag_result r={.address_w=-1,.pointer=-1,.address_r=-1};
    uint8_t lo=0,hi=0;
    if(!b->allowed()){r.rc=-ECANCELED;return r;}
    int d=b->get(false),c=b->get(true);
    if(d<0||c<0){r.rc=d<0?d:c;return r;}
    if(!d||!c){r.rc=-EBUSY;return r;} /* no bus recovery or pulses */
    b->delay(100); /* TI bus-free interval */
    if(!b->allowed()){r.rc=-ECANCELED;return r;}
    if(b->get(false)!=1||b->get(true)!=1){r.rc=-EBUSY;return r;}
    r.rc=b->set(false,0); /* START */
    if(!r.rc){b->delay(half);r.rc=b->set(true,0);}
    if(!r.rc)r.rc=wl_diag_byte(b,half,0xaa,&r.address_w);
    /* The only payload is the standard read-only Voltage register pointer. */
    if(!r.rc)r.rc=wl_diag_byte(b,half,0x04,&r.pointer);
    if(!r.rc)r.rc=b->set(false,1);
    if(!r.rc){b->delay(half);r.rc=wl_diag_high(b,half);}
    if(!r.rc)r.rc=b->set(false,0); /* repeated START */
    if(!r.rc){b->delay(half);r.rc=b->set(true,0);}
    if(!r.rc)r.rc=wl_diag_byte(b,half,0xab,&r.address_r);
    if(!r.rc)r.rc=wl_diag_read(b,half,&lo,false);
    if(!r.rc)r.rc=wl_diag_read(b,half,&hi,true);
    /* STOP only while USB/CE gate remains valid, otherwise only release. */
    if(b->allowed() && r.rc!=-ETIMEDOUT && r.rc!=-ECANCELED){
        r.stop_rc=b->set(true,0);
        if(!r.stop_rc)r.stop_rc=b->set(false,0);
        if(!r.stop_rc){b->delay(half);r.stop_rc=wl_diag_high(b,half);}
    }
    int sd=b->set(false,1),sc=b->set(true,1);
    if(!r.stop_rc)r.stop_rc=sd?sd:sc;
    b->delay(100);
    if(!r.stop_rc && (b->get(false)!=1 || b->get(true)!=1))r.stop_rc=-EBUSY;
    if(!r.rc)r.rc=r.stop_rc;
    if(!r.rc)r.voltage=(uint16_t)(lo|((uint16_t)hi<<8));
    return r;
}
#endif

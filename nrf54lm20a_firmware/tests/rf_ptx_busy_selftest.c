#include "rf_ptx_busy.h"
#include <assert.h>
static unsigned calls, pauses, busy_for;
static int stop_rc, next_rc;
static int step(void){calls++;return calls<=busy_for?-EBUSY:next_rc;}
static int pause_step(void *unused){(void)unused;pauses++;return stop_rc;}
static void reset(unsigned n,int rc,int pause_rc){calls=pauses=0;busy_for=n;next_rc=rc;stop_rc=pause_rc;}
int main(void)
{
    bool busy=false;
    struct rf_busy_stats s={0};
    reset(0,0,0);assert(rf_busy_retry(step,pause_step,0,&busy)==0&&!busy&&calls==1);
    reset(3,0,0);assert(rf_busy_retry(step,pause_step,0,&busy)==0&&busy&&calls==4&&pauses==3);
    rf_busy_record(&s,RF_SITE_IDLE,0);
    reset(100,0,0);assert(rf_busy_retry(step,pause_step,0,&busy)==-EBUSY&&busy&&calls==26&&pauses==25);
    rf_busy_record(&s,RF_SITE_FLUSH,-EBUSY);
    reset(5,0,-ECANCELED);assert(rf_busy_retry(step,pause_step,0,&busy)==-ECANCELED&&calls==1);
    reset(0,-EIO,0);assert(rf_busy_retry(step,pause_step,0,&busy)==-EIO&&!busy&&calls==1);
    rf_busy_record(&s,RF_SITE_WRITE,-EBUSY);
    assert(s.busy==3&&s.recovered==1&&s.failed==2&&s.idle==1&&s.flush==1&&s.write==1);
    assert(rf_reinit_eligible(RF_SITE_IDLE,-EBUSY,10,9,1,0));
    assert(!rf_reinit_eligible(RF_SITE_IDLE,-EBUSY,10,9,0,0));
    assert(!rf_reinit_eligible(RF_SITE_IDLE,-EBUSY,10,11,0,0));
    assert(!rf_reinit_eligible(RF_SITE_IDLE,-EBUSY,10,9,1,RF_REINIT_MAX_PER_ROUND));
    assert(!rf_reinit_eligible(RF_SITE_FLUSH,-EBUSY,10,9,1,0));
    assert(!rf_reinit_eligible(RF_SITE_WRITE,-EBUSY,10,9,1,0));
    assert(!rf_reinit_eligible(RF_SITE_IDLE,-ECANCELED,10,9,1,0));
    return 0;
}

#include "rgb_resume.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    struct rgb_resume_intent off={0},s;
    /* Suspend captures running intent before reset; resume repeats while worker
     * is already idle. No dependence on exact event ordering. */
    s=rgb_resume_epoch(off,true,false,true);assert(s.boot_pending&&!s.profile_pending);
    s=rgb_resume_epoch(s,true,false,false);assert(s.boot_pending);
    s=rgb_resume_epoch(off,true,false,false);assert(!s.boot_pending); /* master off */
    s=rgb_resume_epoch((struct rgb_resume_intent){true,true,false,false},true,false,false);
    assert(s.boot_pending&&!s.profile_pending); /* switch/restore pending */
    s=rgb_resume_epoch((struct rgb_resume_intent){true,false,false,false},true,true,false);
    assert(s.boot_pending); /* trial boot pending, service remains locked until confirm */
    s=rgb_resume_epoch(off,true,true,true);assert(!s.boot_pending); /* no new DFU start */
    s=rgb_resume_epoch((struct rgb_resume_intent){false,false,true,true},true,false,true);
    assert(s.dfu_paused&&s.dfu_resume_pending&&!s.boot_pending);
    s=rgb_resume_epoch(s,true,true,false);assert(s.dfu_paused&&!s.boot_pending);
    s=rgb_resume_epoch(s,false,false,true);assert(!s.dfu_paused&&!s.dfu_resume_pending&&!s.boot_pending);
    s=rgb_resume_epoch((struct rgb_resume_intent){true,true,false,false},false,false,true);
    assert(!s.boot_pending&&!s.profile_pending); /* VBUS loss/fault fail-dark */
    puts("[RGB_RESUME_SELFTEST] PASS powered suspend/resume, pending profile, master Off, trial lock, DFU pause, disconnect/fault");
    return 0;
}

#ifndef NRF54LM20A_RGB_RESUME_H
#define NRF54LM20A_RGB_RESUME_H
#include <stdbool.h>
/* Pure main-loop intent transition, before HID reset stops the worker.
 * Retain only within a powered, non-faulted USB session. DFU pause is
 * explicit ownership: a bus suspend must never silently release it. */
struct rgb_resume_intent {
    bool boot_pending,profile_pending,dfu_paused,dfu_resume_pending;
};
static inline struct rgb_resume_intent rgb_resume_epoch(struct rgb_resume_intent old,
    bool retain,bool locked,bool running)
{
    if(!retain)return (struct rgb_resume_intent){0};
    old.profile_pending=false; /* resume through normal idle/arm gate */
    if(old.dfu_paused)old.boot_pending=false;
    else if(!locked&&running)old.boot_pending=true;
    return old;
}
/* Saved preferences start only in an idle, valid physical USB session.
 * Retained pending state survives startup before mode straps settle. */
static inline bool rgb_saved_restore_ready(bool pending,bool link,bool idle,
    bool locked,bool paused,bool retain,bool quiet,bool dark_idle)
{
    return pending&&link&&idle&&!locked&&!paused&&retain&&quiet&&dark_idle;
}
#endif

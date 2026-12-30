#ifndef NRF54LM20A_DFU_PAGE_WORK_H
#define NRF54LM20A_DFU_PAGE_WORK_H
#include <errno.h>
#include <stddef.h>

/* Synchronous, bounded erase units; caller owns the validated inactive
 * partition. Check live interlocks before each page AND after the last page.
 * Never retry a failed erase or proceed after a failed checkpoint. */
static inline int dfu_erase_pages(size_t total,size_t page,
    int (*checkpoint)(void *,size_t),int (*erase)(void *,size_t,size_t),void *ctx)
{
    if(!total||!page||page>total||total%page||!checkpoint||!erase)return -EINVAL;
    for(size_t offset=0;offset<total;offset+=page){
        int rc=checkpoint(ctx,offset);
        if(rc)return rc;
        rc=erase(ctx,offset,page);
        if(rc)return rc;
    }
    return checkpoint(ctx,total);
}
#endif

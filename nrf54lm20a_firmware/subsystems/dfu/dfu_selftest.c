#include "dfu_policy.h"
#include "dfu_page_work.h"
#include <errno.h>
#include <stddef.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static const struct nrf54lm20a_dfu_config cfg = {1, 10, 5, 128};
static const struct nrf54lm20a_dfu_gate ok = {true,true,true,true,true,true};
static const struct nrf54lm20a_dfu_image img = {1, 128, 11, 5, {1,2,3}};
struct erase_fake {
    size_t erased,page,checks,fail_check,fail_erase;
};
static int fake_checkpoint(void *ctx,size_t pos)
{
    struct erase_fake *f=ctx;
    if(pos!=f->erased)return -EINVAL;
    ++f->checks;
    return pos==f->fail_check?-EAGAIN:0;
}
static int fake_erase(void *ctx,size_t pos,size_t page)
{
    struct erase_fake *f=ctx;
    if(pos!=f->erased||page!=f->page||f->checks!=pos/page+1)return -EINVAL;
    if(pos==f->fail_erase)return -EIO;
    f->erased+=page;return 0;
}
static int page_work_selftest(void)
{
    const size_t never=(size_t)-1;
    struct erase_fake f={.page=16,.fail_check=never,.fail_erase=never};
    CHECK(dfu_erase_pages(0,16,fake_checkpoint,fake_erase,&f)==-EINVAL);
    CHECK(dfu_erase_pages(48,0,fake_checkpoint,fake_erase,&f)==-EINVAL);
    CHECK(dfu_erase_pages(48,32,fake_checkpoint,fake_erase,&f)==-EINVAL);
    CHECK(dfu_erase_pages(48,16,NULL,fake_erase,&f)==-EINVAL);
    CHECK(f.erased==0&&f.checks==0);
    CHECK(dfu_erase_pages(48,16,fake_checkpoint,fake_erase,&f)==0);
    CHECK(f.erased==48&&f.checks==4);
    /* Loss of fresh power/link before any page, between pages, or during
     * the final page cannot advance into the upload phase. */
    for(size_t stop=0;stop<=48;stop+=16){
        f=(struct erase_fake){.page=16,.fail_check=stop,.fail_erase=never};
        CHECK(dfu_erase_pages(48,16,fake_checkpoint,fake_erase,&f)==-EAGAIN);
        CHECK(f.erased==stop&&f.checks==stop/16+1);
    }
    f=(struct erase_fake){.page=16,.fail_check=never,.fail_erase=16};
    CHECK(dfu_erase_pages(48,16,fake_checkpoint,fake_erase,&f)==-EIO);
    CHECK(f.erased==16&&f.checks==2);
    return 0;
}
static int stage(struct nrf54lm20a_dfu_policy *d)
{
    uint32_t token;
    CHECK(nrf54lm20a_dfu_begin(d, &img, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(d, ok, 0, img.size, &token) == 0);
    CHECK(nrf54lm20a_dfu_written(d, ok, token, 0) == 0);
    CHECK(nrf54lm20a_dfu_finish(d, ok) == 0);
    CHECK(nrf54lm20a_dfu_verified(d, ok, &img, true) == 0);
    return 0;
}
int nrf54lm20a_dfu_selftest(void)
{
    CHECK(page_work_selftest()==0);
    struct nrf54lm20a_dfu_policy d = {0};
    struct nrf54lm20a_dfu_image bad = img;
    struct nrf54lm20a_dfu_gate g = ok;
    uint32_t token, old;
    CHECK(nrf54lm20a_dfu_busy(&d));
    CHECK(!nrf54lm20a_dfu_input_owned(&d));
    CHECK(nrf54lm20a_dfu_init(&d, (struct nrf54lm20a_dfu_config){0}) == -EINVAL);
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0 && !nrf54lm20a_dfu_busy(&d));
    CHECK(!nrf54lm20a_dfu_input_owned(&d)); /* idle or fresh trial */
    g.io_quiet = false;
    CHECK(nrf54lm20a_dfu_begin(&d, &img, g, true) == -EACCES);
    CHECK(!nrf54lm20a_dfu_input_owned(&d)); /* rejected D2 cannot freeze inputs */
    g = ok; g.power_ok = false;
    CHECK(nrf54lm20a_dfu_begin(&d, &img, g, true) == -EACCES);
    g = ok; g.revert_supported = false;
    CHECK(nrf54lm20a_dfu_begin(&d, &img, g, true) == -EACCES);
    g = ok; g.current_confirmed = false;
    CHECK(nrf54lm20a_dfu_begin(&d, &img, g, true) == -EACCES);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, false) == -EACCES);
    bad.target = 2;
    CHECK(nrf54lm20a_dfu_begin(&d, &bad, ok, true) == -EPERM);
    bad = img; bad.release = 10;
    CHECK(nrf54lm20a_dfu_begin(&d, &bad, ok, true) == -EPERM);
    bad = img; bad.security_counter = 4;
    CHECK(nrf54lm20a_dfu_begin(&d, &bad, ok, true) == -EPERM);
    bad = img; bad.size = 129;
    CHECK(nrf54lm20a_dfu_begin(&d, &bad, ok, true) == -ERANGE);
    bad.size = 0;
    CHECK(nrf54lm20a_dfu_begin(&d, &bad, ok, true) == -ERANGE);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0 && nrf54lm20a_dfu_busy(&d));
    CHECK(nrf54lm20a_dfu_input_owned(&d));
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == -EBUSY);
    CHECK(nrf54lm20a_dfu_request_test(&d, ok) == -EPERM);
    CHECK(nrf54lm20a_dfu_finish(&d, ok) == -EAGAIN);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, UINT32_MAX, &token) == -ERANGE);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 1, 1, &token) == -ERANGE);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 0, &token) == -EINVAL);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 64, &token) == 0);
    old = token;
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 64, &token) == -EBUSY);
    CHECK(nrf54lm20a_dfu_finish(&d, ok) == -EBUSY);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token + 1, 0) == -ESTALE && !d.written);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == 0 && d.written == 64);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == -ESTALE);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 64, &token) == -ERANGE);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 64, 65, &token) == -ERANGE);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 64, 64, &token) == 0);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == 0 && d.written == 128);
    CHECK(nrf54lm20a_dfu_finish(&d, ok) == 0 && d.state == NRF54LM20A_DFU_VERIFYING);
    CHECK(nrf54lm20a_dfu_input_owned(&d));
    bad = img; bad.sha256[31] ^= 1;
    CHECK(nrf54lm20a_dfu_verified(&d, ok, &bad, true) == -EBADMSG && d.state == NRF54LM20A_DFU_ABORT_REQUIRED);
    CHECK(nrf54lm20a_dfu_cleanup(&d, false, true, true) == -EBUSY && nrf54lm20a_dfu_busy(&d));
    CHECK(nrf54lm20a_dfu_input_owned(&d));
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == 0 && !nrf54lm20a_dfu_busy(&d));
    CHECK(!nrf54lm20a_dfu_input_owned(&d));
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 128, &token) == 0 && token > old);
    CHECK(nrf54lm20a_dfu_written(&d, ok, old, 0) == -ESTALE);
    g = ok; g.power_ok = false;
    CHECK(nrf54lm20a_dfu_written(&d, g, token, 0) == -EACCES && d.state == NRF54LM20A_DFU_ABORT_REQUIRED);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == 0);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 1, &token) == 0);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, -EIO) == -EIO && d.state == NRF54LM20A_DFU_ABORT_REQUIRED);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == 0);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 128, &token) == 0);
    nrf54lm20a_dfu_cancel(&d);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == -ESTALE);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, false) == -EBUSY);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == 0);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 128, &token) == 0);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == 0);
    CHECK(nrf54lm20a_dfu_finish(&d, ok) == 0);
    CHECK(nrf54lm20a_dfu_verified(&d, ok, &img, false) == -EBADMSG);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == 0);
    CHECK(stage(&d) == 0);
    CHECK(nrf54lm20a_dfu_request_test(&d, ok) == 0 && d.state == NRF54LM20A_DFU_MARKING);
    CHECK(nrf54lm20a_dfu_request_test(&d, ok) == -EPERM);
    CHECK(nrf54lm20a_dfu_test_marked(&d, ok, -EIO) == -EIO && d.state == NRF54LM20A_DFU_RECOVERY_REQUIRED);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, true, true) == -EPERM);
    /* Independent fixtures: no actual boot operation was issued. */
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0 && stage(&d) == 0);
    CHECK(nrf54lm20a_dfu_request_test(&d, ok) == 0);
    CHECK(nrf54lm20a_dfu_reboot_check(&d, ok) == -EPERM);
    CHECK(nrf54lm20a_dfu_test_marked(&d, ok, 0) == 0 && d.state == NRF54LM20A_DFU_REBOOT_READY);
    CHECK(nrf54lm20a_dfu_input_owned(&d));
    CHECK(nrf54lm20a_dfu_reboot_check(&d, ok) == 0 && nrf54lm20a_dfu_busy(&d));
    g = ok; g.io_quiet = false;
    CHECK(nrf54lm20a_dfu_reboot_check(&d, g) == -EACCES && d.state == NRF54LM20A_DFU_RECOVERY_REQUIRED);
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0 && stage(&d) == 0);
    nrf54lm20a_dfu_cancel(&d);
    CHECK(nrf54lm20a_dfu_cleanup(&d, true, false, true) == -EPERM && d.state == NRF54LM20A_DFU_RECOVERY_REQUIRED);
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0);
    CHECK(nrf54lm20a_dfu_begin(&d, &img, ok, true) == 0);
    d.next_token = UINT32_MAX;
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, 1, &token) == -EOVERFLOW);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, true, true, true, NRF54LM20A_DFU_HEALTH_PENDING) == NRF54LM20A_DFU_HOLD);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, true, true, true, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_CONFIRM_ELIGIBLE);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, true, true, true, NRF54LM20A_DFU_HEALTH_FAIL) == NRF54LM20A_DFU_REVERT_REQUEST);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &bad, true, true, true, true, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_HOLD);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, false, true, true, true, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_HOLD);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, false, true, true, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_HOLD);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, true, false, true, NRF54LM20A_DFU_HEALTH_FAIL) == NRF54LM20A_DFU_HOLD);
    CHECK(nrf54lm20a_dfu_trial_decide(&img, &img, true, true, true, false, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_HOLD);
    /* Waiting on an authenticated BLE image does not authorize flash writes.
     * Power failure before verified still aborts; actual link loss and
     * timeout discard the staged transaction, not MCUboot metadata. */
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_RECEIVING,true,true,true,false,false)==NRF54LM20A_DFU_ABORT_POWER);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_VERIFYING,true,true,true,false,false)==NRF54LM20A_DFU_ABORT_POWER);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_VERIFIED,true,true,true,false,false)==NRF54LM20A_DFU_KEEP);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_VERIFIED,true,true,false,true,false)==NRF54LM20A_DFU_ABORT_LINK);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_VERIFIED,true,true,true,false,true)==NRF54LM20A_DFU_ABORT_DEADLINE);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_VERIFIED,true,false,false,true,false)==NRF54LM20A_DFU_ABORT_LINK);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_IDLE,true,true,true,false,false)==NRF54LM20A_DFU_ABORT_POWER);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_IDLE,false,true,false,false,true)==NRF54LM20A_DFU_KEEP);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_REBOOT_READY,true,true,false,false,true)==NRF54LM20A_DFU_KEEP);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_MARKING,true,true,false,false,true)==NRF54LM20A_DFU_KEEP);
    CHECK(nrf54lm20a_dfu_wait_reason(NRF54LM20A_DFU_ABORT_REQUIRED,true,true,false,false,true)==NRF54LM20A_DFU_ABORT_LINK);
    /* Independent bidirectional lab fixture; retain original upgrade-only tests. */
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0);
    struct nrf54lm20a_dfu_image older = img;
    older.release = 9;
    CHECK(nrf54lm20a_dfu_begin(&d, &older, ok, true) == -EPERM);
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &older, ok, false) == -EACCES);
    g = ok; g.storage_ok = false;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &older, g, true) == -EACCES);
    bad = older; bad.target = 2;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &bad, ok, true) == -EPERM);
    bad = older; bad.security_counter = 4;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &bad, ok, true) == -EPERM);
    bad = older; bad.release = cfg.active_release;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &bad, ok, true) == -EPERM);
    bad = older; bad.release = 0;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &bad, ok, true) == -EPERM);
    bad = older; bad.size = cfg.staging_capacity + 1;
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &bad, ok, true) == -ERANGE);
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &older, ok, true) == 0);
    CHECK(nrf54lm20a_dfu_prepare(&d, ok, 0, older.size, &token) == 0);
    CHECK(nrf54lm20a_dfu_written(&d, ok, token, 0) == 0);
    CHECK(nrf54lm20a_dfu_finish(&d, ok) == 0);
    CHECK(nrf54lm20a_dfu_verified(&d, ok, &older, true) == 0);
    CHECK(nrf54lm20a_dfu_request_test(&d, ok) == 0);
    CHECK(nrf54lm20a_dfu_test_marked(&d, ok, 0) == 0);
    CHECK(nrf54lm20a_dfu_reboot_check(&d, ok) == 0);
    CHECK(nrf54lm20a_dfu_trial_decide(&older, &older, true, true, true, true, NRF54LM20A_DFU_HEALTH_PASS) == NRF54LM20A_DFU_CONFIRM_ELIGIBLE);
    CHECK(nrf54lm20a_dfu_trial_decide(&older, &older, true, true, true, true, NRF54LM20A_DFU_HEALTH_FAIL) == NRF54LM20A_DFU_REVERT_REQUEST);
    CHECK(nrf54lm20a_dfu_init(&d, cfg) == 0);
    CHECK(nrf54lm20a_dfu_begin_version_change(&d, &img, ok, true) == 0);
    return 0;
}

#include "dfu_policy.h"
#include <errno.h>
#include <string.h>

static bool gates(struct nrf54lm20a_dfu_gate g)
{
    return g.authorized && g.power_ok && g.io_quiet && g.storage_ok &&
        g.current_confirmed && g.revert_supported;
}
static bool same_image(const struct nrf54lm20a_dfu_image *a, const struct nrf54lm20a_dfu_image *b)
{
    return a && b && a->target == b->target && a->size == b->size &&
        a->release == b->release && a->security_counter == b->security_counter &&
        !memcmp(a->sha256, b->sha256, NRF54LM20A_DFU_DIGEST_SIZE);
}
int nrf54lm20a_dfu_init(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_config cfg)
{
    if (!d || !cfg.target || !cfg.staging_capacity) return -EINVAL;
    memset(d, 0, sizeof(*d));
    d->cfg = cfg;
    d->initialized = true;
    return 0;
}
bool nrf54lm20a_dfu_busy(const struct nrf54lm20a_dfu_policy *d)
{
    return !d || !d->initialized || d->state != NRF54LM20A_DFU_IDLE;
}
void nrf54lm20a_dfu_cancel(struct nrf54lm20a_dfu_policy *d)
{
    if (!d || !d->initialized || d->state == NRF54LM20A_DFU_IDLE) return;
    if (d->state == NRF54LM20A_DFU_MARKING || d->state == NRF54LM20A_DFU_REBOOT_READY ||
        d->state == NRF54LM20A_DFU_RECOVERY_REQUIRED) d->state = NRF54LM20A_DFU_RECOVERY_REQUIRED;
    else d->state = NRF54LM20A_DFU_ABORT_REQUIRED;
    /* Backend still owns any outstanding operation, even after cancellation. */
}
static int require(struct nrf54lm20a_dfu_policy *d, enum nrf54lm20a_dfu_state state, struct nrf54lm20a_dfu_gate gate)
{
    if (!d || !d->initialized) return -EINVAL;
    if (d->state != state) return -EPERM;
    if (!gates(gate)) { nrf54lm20a_dfu_cancel(d); return -EACCES; }
    return 0;
}
static int begin(struct nrf54lm20a_dfu_policy *d, const struct nrf54lm20a_dfu_image *image,
                 struct nrf54lm20a_dfu_gate gate, bool manifest_authenticated, bool allow_downgrade)
{
    if (!d || !d->initialized || !image) return -EINVAL;
    if (d->state != NRF54LM20A_DFU_IDLE) return -EBUSY;
    if (!gates(gate) || !manifest_authenticated) return -EACCES;
    if (image->target != d->cfg.target || !image->release ||
        image->release == d->cfg.active_release ||
        (!allow_downgrade && image->release < d->cfg.active_release) ||
        image->security_counter < d->cfg.security_floor) return -EPERM;
    if (!image->size || image->size > d->cfg.staging_capacity) return -ERANGE;
    d->image = *image;
    d->written = 0;
    d->state = NRF54LM20A_DFU_RECEIVING;
    return 0;
}
int nrf54lm20a_dfu_begin(struct nrf54lm20a_dfu_policy *d, const struct nrf54lm20a_dfu_image *image,
                       struct nrf54lm20a_dfu_gate gate, bool manifest_authenticated)
{
    return begin(d, image, gate, manifest_authenticated, false);
}
int nrf54lm20a_dfu_begin_version_change(struct nrf54lm20a_dfu_policy *d,
    const struct nrf54lm20a_dfu_image *image, struct nrf54lm20a_dfu_gate gate,
    bool manifest_authenticated)
{
    return begin(d, image, gate, manifest_authenticated, true);
}
int nrf54lm20a_dfu_prepare(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                         uint32_t offset, uint32_t len, uint32_t *token)
{
    int rc = require(d, NRF54LM20A_DFU_RECEIVING, gate);
    if (rc) return rc;
    if (!token || !len) return -EINVAL;
    if (d->pending_len) return -EBUSY;
    if (offset != d->written || len > d->image.size - d->written) return -ERANGE;
    if (d->next_token == UINT32_MAX) { nrf54lm20a_dfu_cancel(d); return -EOVERFLOW; }
    d->token = ++d->next_token;
    d->pending_len = len;
    *token = d->token;
    return 0;
}
int nrf54lm20a_dfu_written(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                         uint32_t token, int status)
{
    if (!d || !d->initialized) return -EINVAL;
    if (d->state != NRF54LM20A_DFU_RECEIVING || !d->pending_len || token != d->token) return -ESTALE;
    int rc = require(d, NRF54LM20A_DFU_RECEIVING, gate);
    if (rc) return rc;
    if (status) { nrf54lm20a_dfu_cancel(d); return status < 0 ? status : -EIO; }
    d->written += d->pending_len;
    d->pending_len = 0;
    return 0;
}
int nrf54lm20a_dfu_finish(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate)
{
    int rc = require(d, NRF54LM20A_DFU_RECEIVING, gate);
    if (rc) return rc;
    if (d->pending_len) return -EBUSY;
    if (d->written != d->image.size) return -EAGAIN;
    d->state = NRF54LM20A_DFU_VERIFYING;
    return 0;
}
int nrf54lm20a_dfu_verified(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                          const struct nrf54lm20a_dfu_image *actual, bool authenticated)
{
    int rc = require(d, NRF54LM20A_DFU_VERIFYING, gate);
    if (rc) return rc;
    if (!authenticated || !same_image(&d->image, actual)) {
        nrf54lm20a_dfu_cancel(d); return -EBADMSG;
    }
    d->state = NRF54LM20A_DFU_VERIFIED;
    return 0;
}
int nrf54lm20a_dfu_request_test(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate)
{
    int rc = require(d, NRF54LM20A_DFU_VERIFIED, gate);
    if (rc) return rc;
    d->state = NRF54LM20A_DFU_MARKING;
    return 0;
}
int nrf54lm20a_dfu_test_marked(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate, int status)
{
    int rc = require(d, NRF54LM20A_DFU_MARKING, gate);
    if (rc) return rc;
    if (status) { nrf54lm20a_dfu_cancel(d); return status < 0 ? status : -EIO; }
    d->state = NRF54LM20A_DFU_REBOOT_READY;
    return 0;
}
int nrf54lm20a_dfu_reboot_check(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate)
{
    return require(d, NRF54LM20A_DFU_REBOOT_READY, gate);
}
int nrf54lm20a_dfu_cleanup(struct nrf54lm20a_dfu_policy *d, bool quiesced,
                         bool no_boot_request, bool staging_safe)
{
    if (!d || !d->initialized) return -EINVAL;
    if (d->state != NRF54LM20A_DFU_ABORT_REQUIRED) return -EPERM;
    if (!no_boot_request) { d->state = NRF54LM20A_DFU_RECOVERY_REQUIRED; return -EPERM; }
    if (!quiesced || !staging_safe) return -EBUSY;
    memset(&d->image, 0, sizeof(d->image));
    d->written = 0; d->pending_len = 0; d->token = 0;
    d->state = NRF54LM20A_DFU_IDLE; /* next_token retained, no stale reuse. */
    return 0;
}
enum nrf54lm20a_dfu_trial nrf54lm20a_dfu_trial_decide(const struct nrf54lm20a_dfu_image *expected,
    const struct nrf54lm20a_dfu_image *running, bool verified_trial, bool revert_supported,
    bool power_ok, bool io_quiet, enum nrf54lm20a_dfu_health health)
{
    if (!verified_trial || !revert_supported || !power_ok || !io_quiet ||
        !expected || !expected->target || !expected->size || !same_image(expected, running))
        return NRF54LM20A_DFU_HOLD;
    if (health == NRF54LM20A_DFU_HEALTH_PASS) return NRF54LM20A_DFU_CONFIRM_ELIGIBLE;
    if (health == NRF54LM20A_DFU_HEALTH_FAIL) return NRF54LM20A_DFU_REVERT_REQUEST;
    return NRF54LM20A_DFU_HOLD;
}

#ifndef NRF54LM20A_DFU_POLICY_H
#define NRF54LM20A_DFU_POLICY_H
#include <stdbool.h>
#include <stdint.h>

#define NRF54LM20A_DFU_DIGEST_SIZE 32u

enum nrf54lm20a_dfu_state { NRF54LM20A_DFU_IDLE, NRF54LM20A_DFU_RECEIVING,
    NRF54LM20A_DFU_VERIFYING, NRF54LM20A_DFU_VERIFIED, NRF54LM20A_DFU_MARKING,
    NRF54LM20A_DFU_REBOOT_READY, NRF54LM20A_DFU_ABORT_REQUIRED,
    NRF54LM20A_DFU_RECOVERY_REQUIRED };
/* Values must come from trusted local configuration and an authenticated
 * manifest. This module does not authenticate, parse, hash or sign images. */
struct nrf54lm20a_dfu_config {
    uint32_t target, active_release, security_floor, staging_capacity;
};
struct nrf54lm20a_dfu_image {
    uint32_t target, size, release, security_counter;
    uint8_t sha256[NRF54LM20A_DFU_DIGEST_SIZE];
};
struct nrf54lm20a_dfu_gate {
    bool authorized, power_ok, io_quiet, storage_ok, current_confirmed, revert_supported;
};
struct nrf54lm20a_dfu_policy {
    struct nrf54lm20a_dfu_config cfg;
    struct nrf54lm20a_dfu_image image;
    enum nrf54lm20a_dfu_state state;
    uint32_t written, pending_len, token, next_token;
    bool initialized;
};
/* Single owner. Initialize only with reconciled boot metadata and no old
 * operations/callbacks. Never reset this RAM state to clear a live fault. */
int nrf54lm20a_dfu_init(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_config cfg);
int nrf54lm20a_dfu_begin(struct nrf54lm20a_dfu_policy *d, const struct nrf54lm20a_dfu_image *image,
                       struct nrf54lm20a_dfu_gate gate, bool manifest_authenticated);
/* Explicit lab opt-in: accept a different release in either direction.
 * Authentication, target, capacity, security_floor and all gates stay enforced.
 * The ordinary begin() remains upgrade-only for other callers. */
int nrf54lm20a_dfu_begin_version_change(struct nrf54lm20a_dfu_policy *d,
    const struct nrf54lm20a_dfu_image *image, struct nrf54lm20a_dfu_gate gate,
    bool manifest_authenticated);
/* Prepare exactly one sequential staging write. No primary-slot writes.
 * Backend owns data and performs bounded writes; completion only after durable
 * success. Tokens protect chunk callbacks within one initialized instance. */
int nrf54lm20a_dfu_prepare(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                         uint32_t offset, uint32_t len, uint32_t *token);
int nrf54lm20a_dfu_written(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                         uint32_t token, int status);
int nrf54lm20a_dfu_finish(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate);
/* Trusted verifier must authenticate the exact immutable staged image and
 * its metadata, and report the digest of that image, not a host assertion. */
int nrf54lm20a_dfu_verified(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate,
                          const struct nrf54lm20a_dfu_image *actual, bool authenticated);
/* One test-only boot request; no permanent-upgrade request. Backend must
 * recheck gates, maintain staging ownership and use a revert-capable mode. */
int nrf54lm20a_dfu_request_test(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate);
int nrf54lm20a_dfu_test_marked(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate, int status);
int nrf54lm20a_dfu_reboot_check(struct nrf54lm20a_dfu_policy *d, struct nrf54lm20a_dfu_gate gate);
void nrf54lm20a_dfu_cancel(struct nrf54lm20a_dfu_policy *d);
/* Cleanup only before boot marking, after backend confirms safe staging,
 * no boot request and quiescence. Post-mark ambiguity needs boot recovery. */
int nrf54lm20a_dfu_cleanup(struct nrf54lm20a_dfu_policy *d, bool quiesced,
                         bool no_boot_request, bool staging_safe);
bool nrf54lm20a_dfu_busy(const struct nrf54lm20a_dfu_policy *d);
/* A verified, immutable BLE staging image needs no flash operations while
 * waiting for the user. A temporary power-gate failure blocks marking but
 * does not discard the image. Link loss and the bounded deadline still abort.
 * Never cancel an already marked image through this pre-mark service. */
enum nrf54lm20a_dfu_abort_reason {
    NRF54LM20A_DFU_KEEP, NRF54LM20A_DFU_ABORT_LINK,
    NRF54LM20A_DFU_ABORT_POWER, NRF54LM20A_DFU_ABORT_DEADLINE
};
static inline enum nrf54lm20a_dfu_abort_reason nrf54lm20a_dfu_wait_reason(
    enum nrf54lm20a_dfu_state state, bool manifest_pending, bool ble,
    bool link_ok, bool power_ok, bool expired)
{
    if (state == NRF54LM20A_DFU_MARKING || state == NRF54LM20A_DFU_REBOOT_READY ||
        state == NRF54LM20A_DFU_RECOVERY_REQUIRED ||
        (state == NRF54LM20A_DFU_IDLE && !manifest_pending))
        return NRF54LM20A_DFU_KEEP;
    if (!link_ok) return NRF54LM20A_DFU_ABORT_LINK;
    if (expired) return NRF54LM20A_DFU_ABORT_DEADLINE;
    if (!power_ok && !(ble && state == NRF54LM20A_DFU_VERIFIED))
        return NRF54LM20A_DFU_ABORT_POWER;
    return NRF54LM20A_DFU_KEEP;
}
/* Own physical input only for an accepted staging transaction (including
 * staged verification, boot marking and required cleanup/recovery).
 * A fresh trial boot has no active transaction: allow keyboard testing. */
static inline bool nrf54lm20a_dfu_input_owned(const struct nrf54lm20a_dfu_policy *d)
{
    return d && d->initialized && d->state != NRF54LM20A_DFU_IDLE;
}

enum nrf54lm20a_dfu_health { NRF54LM20A_DFU_HEALTH_PENDING, NRF54LM20A_DFU_HEALTH_PASS, NRF54LM20A_DFU_HEALTH_FAIL };
enum nrf54lm20a_dfu_trial { NRF54LM20A_DFU_HOLD, NRF54LM20A_DFU_CONFIRM_ELIGIBLE, NRF54LM20A_DFU_REVERT_REQUEST };
/* Evaluate after reboot from trusted boot metadata and persisted, authenticated
 * expected image identity. No RAM state or host-provided flags are trusted
 * across reset. Caller still owns actual confirmation/revert/reboot. */
enum nrf54lm20a_dfu_trial nrf54lm20a_dfu_trial_decide(const struct nrf54lm20a_dfu_image *expected,
    const struct nrf54lm20a_dfu_image *running, bool verified_trial, bool revert_supported,
    bool power_ok, bool io_quiet, enum nrf54lm20a_dfu_health health);
int nrf54lm20a_dfu_selftest(void);
#endif

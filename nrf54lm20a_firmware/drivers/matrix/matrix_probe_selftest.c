#include "matrix_probe.h"
#include <errno.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
struct fake {
    struct nrf54lm20a_matrix_frame keys;
    uint32_t low, short_r, short_s;
    unsigned int writes, reads, waits, fail_write, fail_read;
    bool invalid, stuck_high, full_r;
};
static int set_low(void *ctx, uint32_t mask)
{
    struct fake *f = ctx;
    ++f->writes;
    if ((mask & ~NRF54LM20A_PROBE_S_MASK) || (mask && (mask & (mask - 1u))) || (mask && f->low)) {
        f->invalid = true; return -EINVAL;
    }
    if (f->writes == f->fail_write) return -EIO;
    f->low = mask;
    return 0;
}
static int sample(void *ctx, uint32_t *r, uint32_t *s)
{
    struct fake *f = ctx;
    ++f->reads;
    if (f->reads == f->fail_read) return -EIO;
    *r = nrf54lm20a_probe_r_mask(f->full_r) & ~f->short_r;
    *s = NRF54LM20A_PROBE_S_MASK & ~(f->stuck_high ? 0u : f->low) & ~f->short_s;
    for (unsigned int si = 0; si < NRF54LM20A_MATRIX_S; ++si)
        if (f->low == (UINT32_C(1) << nrf54lm20a_probe_s_pins[si]))
            for (unsigned int ri = f->full_r ? 0u : 2u; ri < NRF54LM20A_MATRIX_R; ++ri)
                if (f->keys.s[si] & (UINT32_C(1) << ri)) *r &= ~(UINT32_C(1) << nrf54lm20a_probe_r_pins[ri]);
    return 0;
}
static void wait_us(void *ctx, uint32_t us)
{
    struct fake *f = ctx;
    ++f->waits;
    if (us != NRF54LM20A_PROBE_SETTLE_US) f->invalid = true;
}
int nrf54lm20a_probe_selftest(void)
{
    const struct nrf54lm20a_probe_io io = {set_low, sample, wait_us};
    struct fake f = {0};
    struct nrf54lm20a_probe p = {.io = &io, .ctx = &f};
    struct nrf54lm20a_matrix_frame out, saved;
    uint32_t mask = 0;
    for (unsigned int r = 2; r < NRF54LM20A_MATRIX_R; ++r) {
        uint32_t bit = UINT32_C(1) << nrf54lm20a_probe_r_pins[r];
        CHECK(!(mask & bit)); mask |= bit;
    }
    CHECK(mask == NRF54LM20A_PROBE_R_MASK && !(mask & 6u));
    mask = 0;
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) {
        uint32_t bit = UINT32_C(1) << nrf54lm20a_probe_s_pins[s];
        CHECK(!(mask & bit)); mask |= bit;
    }
    CHECK(mask == NRF54LM20A_PROBE_S_MASK);
    CHECK(nrf54lm20a_probe_scan(&p, &out) == 0 && !f.low && !f.invalid);
    CHECK(f.writes == 17 && f.reads == 17 && f.waits == 17);
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s)
        for (unsigned int r = 2; r < NRF54LM20A_MATRIX_R; ++r) {
            memset(&f, 0, sizeof(f));
            f.keys.s[s] = UINT32_C(1) << r;
            CHECK(nrf54lm20a_probe_scan(&p, &out) == 0);
            CHECK(!memcmp(&out, &f.keys, sizeof(out)) && !f.low && !f.invalid);
        }
    memset(&f, 0, sizeof(f));
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) f.keys.s[s] = NRF54LM20A_PROBE_LOGICAL_R_MASK | 3u;
    CHECK(nrf54lm20a_probe_scan(&p, &out) == 0);
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) CHECK(out.s[s] == NRF54LM20A_PROBE_LOGICAL_R_MASK);
    saved = out;
    for (unsigned int i = 1; i <= 17; ++i) {
        memset(&f, 0, sizeof(f)); f.fail_write = i;
        CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO);
        CHECK(!memcmp(&out, &saved, sizeof(out)) && !f.low && !f.invalid);
        memset(&f, 0, sizeof(f)); f.fail_read = i;
        CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO);
        CHECK(!memcmp(&out, &saved, sizeof(out)) && !f.low && !f.invalid);
    }
    memset(&f, 0, sizeof(f)); f.short_r = UINT32_C(1) << 6;
    CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO && f.writes == 2 && !f.low);
    memset(&f, 0, sizeof(f)); f.short_s = UINT32_C(1) << 1;
    CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO && f.writes == 2 && !f.low);
    memset(&f, 0, sizeof(f)); f.stuck_high = true;
    CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO && !f.low && !f.invalid);
    CHECK(!memcmp(&out, &saved, sizeof(out)));
    /* Full and partial modes are independent of the host build flags. */
    CHECK((NRF54LM20A_PROBE_R_MASK | 6u) == NRF54LM20A_PROBE_FULL_R_MASK);
    CHECK(nrf54lm20a_probe_idle_ok(NRF54LM20A_PROBE_R_MASK, NRF54LM20A_PROBE_S_MASK, false));
    CHECK(!nrf54lm20a_probe_idle_ok(NRF54LM20A_PROBE_R_MASK, NRF54LM20A_PROBE_S_MASK, true));
    p.full_r = true;
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s)
        for (unsigned int r = 0; r < NRF54LM20A_MATRIX_R; ++r) {
            memset(&f, 0, sizeof(f)); f.full_r = true;
            f.keys.s[s] = UINT32_C(1) << r;
            CHECK(nrf54lm20a_probe_scan(&p, &out) == 0);
            CHECK(!memcmp(&out, &f.keys, sizeof(out)) && !f.low && !f.invalid);
        }
    memset(&f, 0, sizeof(f)); f.full_r = true;
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s)
        f.keys.s[s] = NRF54LM20A_PROBE_FULL_LOGICAL_R_MASK;
    CHECK(nrf54lm20a_probe_scan(&p, &out) == 0);
    CHECK(!memcmp(&out, &f.keys, sizeof(out)));
    saved = out;
    for (unsigned int i = 1; i <= 17; ++i) {
        memset(&f, 0, sizeof(f)); f.full_r = true; f.fail_write = i;
        CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO);
        CHECK(!memcmp(&out, &saved, sizeof(out)) && !f.low && !f.invalid);
        memset(&f, 0, sizeof(f)); f.full_r = true; f.fail_read = i;
        CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO);
        CHECK(!memcmp(&out, &saved, sizeof(out)) && !f.low && !f.invalid);
    }
    for (unsigned int r = 0; r < 2; ++r) {
        memset(&f, 0, sizeof(f)); f.full_r = true;
        f.short_r = UINT32_C(1) << nrf54lm20a_probe_r_pins[r];
        CHECK(nrf54lm20a_probe_scan(&p, &out) == -EIO && !f.low);
        CHECK(!memcmp(&out, &saved, sizeof(out)));
    }
    CHECK(nrf54lm20a_probe_scan(NULL, &out) == -EINVAL);
    CHECK(nrf54lm20a_probe_scan(&p, NULL) == -EINVAL);
    return 0;
}

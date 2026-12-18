#include "matrix_scan.h"
#include "matrix_selftest.h"
#include <errno.h>
#include <stddef.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) return __LINE__; } while (0)
enum fail_stage { FAIL_NONE, FAIL_SELECT, FAIL_SETTLE, FAIL_READ, FAIL_IDLE, FAIL_RANGE };
struct fake {
    struct nrf54lm20a_matrix_frame keys;
    int selected;
    enum nrf54lm20a_matrix_axis axis;
    enum fail_stage fault;
    unsigned int selected_count;
    unsigned int read_count;
    unsigned int idle_count;
    bool settled;
};

static int idle(void *ctx)
{
    struct fake *f = ctx;
    bool was_selected = f->selected >= 0;
    f->selected = -1;
    f->settled = false;
    ++f->idle_count;
    if (was_selected && f->fault == FAIL_IDLE) return -EIO;
    return 0;
}
static int select_line(void *ctx, enum nrf54lm20a_matrix_axis axis, unsigned int i)
{
    struct fake *f = ctx;
    if (f->selected >= 0 || i >= (axis == NRF54LM20A_STROBE_S ? NRF54LM20A_MATRIX_S : NRF54LM20A_MATRIX_R))
        return -EINVAL;
    f->selected = (int)i;
    f->axis = axis;
    ++f->selected_count;
    if (f->fault == FAIL_SELECT) return -EIO;
    return 0;
}
static int settle(void *ctx)
{
    struct fake *f = ctx;
    if (f->selected < 0 || f->settled) return -EINVAL;
    if (f->fault == FAIL_SETTLE) return -EIO;
    f->settled = true;
    return 0;
}
static int read_line(void *ctx, uint32_t *pressed)
{
    struct fake *f = ctx;
    if (f->selected < 0 || !f->settled) return -EINVAL;
    ++f->read_count;
    if (f->fault == FAIL_READ && f->selected == 1) return -EIO;
    if (f->fault == FAIL_RANGE) { *pressed = UINT32_C(1) << 31; return 0; }
    *pressed = 0;
    if (f->axis == NRF54LM20A_STROBE_S) {
        *pressed = f->keys.s[f->selected];
    } else {
        for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s)
            if (f->keys.s[s] & (UINT32_C(1) << f->selected)) *pressed |= UINT32_C(1) << s;
    }
    return 0;
}
static const struct nrf54lm20a_matrix_io io = { idle, select_line, settle, read_line };

struct edge_log { unsigned int count; unsigned int r[4]; unsigned int s[4]; bool pressed[4]; };
static void capture(void *ctx, unsigned int r, unsigned int s, bool pressed)
{
    struct edge_log *log = ctx;
    if (log->count < 4u) {
        log->r[log->count] = r;
        log->s[log->count] = s;
        log->pressed[log->count] = pressed;
    }
    ++log->count;
}

int nrf54lm20a_matrix_selftest(void)
{
    const struct nrf54lm20a_matrix_frame empty = {0};
    struct nrf54lm20a_matrix_frame a = {0}, b = {0}, full = {0}, prev;
    struct edge_log log = {0};
    struct fake f = { .selected = -1 };
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_S, &a) == 0);
    CHECK(memcmp(&a, &empty, sizeof(a)) == 0);
    CHECK(f.selected_count == 8u && f.read_count == 8u && f.idle_count == 9u && f.selected == -1);

    f.keys.s[0] = UINT32_C(1);
    f.keys.s[7] = UINT32_C(1) << 16;
    f.keys.s[3] = UINT32_C(1) << 8;
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_S, &a) == 0);
    CHECK(memcmp(&a, &f.keys, sizeof(a)) == 0);
    f.selected_count = f.read_count = f.idle_count = 0;
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_R, &b) == 0);
    CHECK(memcmp(&a, &b, sizeof(a)) == 0);
    CHECK(f.selected_count == 17u && f.read_count == 17u && f.idle_count == 18u && f.selected == -1);
    CHECK(nrf54lm20a_matrix_diff(&empty, &a, capture, &log) == 3);
    CHECK(log.count == 3u && log.r[0] == 0u && log.s[0] == 0u && log.pressed[0]);
    CHECK(log.r[1] == 8u && log.s[1] == 3u && log.pressed[1]);
    CHECK(log.r[2] == 16u && log.s[2] == 7u && log.pressed[2]);
    CHECK(nrf54lm20a_matrix_diff(&a, &b, NULL, NULL) == 0);
    memset(&log, 0, sizeof(log));
    CHECK(nrf54lm20a_matrix_diff(&a, &empty, capture, &log) == 3);
    CHECK(log.count == 3u && !log.pressed[0] && !log.pressed[1] && !log.pressed[2]);

    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) full.s[s] = NRF54LM20A_MATRIX_R_MASK;
    f.keys = full;
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_S, &a) == 0);
    CHECK(memcmp(&a, &full, sizeof(a)) == 0);
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_R, &b) == 0);
    CHECK(memcmp(&a, &b, sizeof(a)) == 0);
    CHECK(nrf54lm20a_matrix_diff(&empty, &full, NULL, NULL) == 136);
    CHECK(nrf54lm20a_matrix_diff(&full, &empty, NULL, NULL) == 136);

    prev = a;
    f.keys = empty;
    for (enum fail_stage fault = FAIL_SELECT; fault <= FAIL_RANGE; ++fault) {
        f.fault = fault;
        CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_S, &a) == (fault == FAIL_RANGE ? -ERANGE : -EIO));
        CHECK(memcmp(&a, &prev, sizeof(a)) == 0 && f.selected == -1);
    }
    f.fault = FAIL_NONE;
    CHECK(nrf54lm20a_matrix_scan(&io, &f, NRF54LM20A_STROBE_S, &a) == 0);
    CHECK(memcmp(&a, &empty, sizeof(a)) == 0);
    CHECK(nrf54lm20a_matrix_scan(NULL, &f, NRF54LM20A_STROBE_S, &a) == -EINVAL);
    CHECK(nrf54lm20a_matrix_scan(&io, &f, (enum nrf54lm20a_matrix_axis)9, &a) == -EINVAL);
    CHECK(nrf54lm20a_matrix_diff(NULL, &a, NULL, NULL) == -EINVAL);
    b.s[7] |= UINT32_C(1) << 31;
    memset(&log, 0, sizeof(log));
    CHECK(nrf54lm20a_matrix_diff(&empty, &b, capture, &log) == -ERANGE && log.count == 0u);
    return 0;
}

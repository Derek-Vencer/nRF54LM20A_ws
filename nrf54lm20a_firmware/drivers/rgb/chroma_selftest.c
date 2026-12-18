#include "chroma.h"
#include <errno.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
struct mock {
    uint8_t regs[2][256], active[2][256];
    uint8_t addr, page;
    bool unlocked, small;
    unsigned int calls, fail_at, latches, delays;
    bool bad_read;
};
static bool legal_pwm(const struct mock *m, uint8_t reg, size_t n)
{
    unsigned int end = m->page ? 72u : 252u;
    unsigned int width = m->small ? 9u : 18u;
    return n == width && reg && (reg - 1u) % 18u == 0 && reg + n - 1u <= end;
}
static int mock_write(void *ctx, uint8_t addr, const uint8_t *v, size_t n)
{
    struct mock *m = ctx;
    if (++m->calls == m->fail_at) return -EIO;
    if (addr != m->addr || !v || n < 2 || n > 19) return -EINVAL;
    uint8_t reg = v[0];
    if (reg == 0xff && n == 2) { m->unlocked = v[1] == 0xc5; return 0; }
    if (reg == 0xfe && n == 2 && m->unlocked && v[1] <= 1) {
        m->page = v[1]; m->unlocked = false; return 0;
    }
    if (m->page == 1 && reg == 0xdf && n == 2 && v[1] == 0xae) {
        memset(m->regs, 0, sizeof(m->regs));
        memset(m->active, 0, sizeof(m->active));
        m->page = 0; m->unlocked = false; return 0;
    }
    if (m->page == 1 && reg == 0xfd && n == 2 && v[1] == 0) {
        if (!(m->regs[1][0x60] & 1u)) return -EIO;
        memcpy(m->active, m->regs, sizeof(m->active)); ++m->latches; return 0;
    }
    if (m->page == 1 && reg == 0x49 && n == 19) {
        memcpy(&m->regs[1][reg], v + 1, n - 1); return 0;
    }
    if (m->page == 1 && (reg == 0x60 || reg == 0x61 || reg == 0x63) && n == 2) {
        if (reg == 0x61 && v[1] && !m->latches) return -EIO;
        m->regs[1][reg] = v[1]; return 0;
    }
    if (!legal_pwm(m, reg, n - 1)) return -ERANGE;
    memcpy(&m->regs[m->page][reg], v + 1, n - 1);
    return 0;
}
static int mock_read(void *ctx, uint8_t addr, uint8_t reg, uint8_t *v)
{
    struct mock *m = ctx;
    if (++m->calls == m->fail_at) return -EIO;
    if (addr != m->addr || !v || m->page != 1) return -EINVAL;
    *v = m->regs[1][reg] ^ (m->bad_read ? 1u : 0u);
    return 0;
}
static void mock_delay(void *ctx, uint32_t ms)
{
    struct mock *m = ctx;
    m->delays += ms;
}
int nrf54lm20a_chroma_selftest(void)
{
    static struct mock m;
    static struct nrf54lm20a_chroma_device d;
    static uint8_t levels[216];
    struct nrf54lm20a_chroma_row r;
    const struct nrf54lm20a_chroma_bus bus = {&m, mock_write, mock_read, mock_delay};
    CHECK(nrf54lm20a_chroma_banks[0].addr7 == 0x60 && nrf54lm20a_chroma_banks[1].addr7 == 0x63 && nrf54lm20a_chroma_banks[2].addr7 == 0x6f);
    for (unsigned int i = 0; i < 216; ++i) levels[i] = (uint8_t)(i + 1);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_216, levels, 216, 1, &r) == 0);
    CHECK(r.page == 0 && r.reg == 1 && r.len == 18 && r.data[0] == 1 && r.data[1] == 19 && r.data[2] == 0 && r.data[16] == 199);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_216, levels, 216, 14, &r) == 0 && r.reg == 0xeb && r.reg + r.len - 1 == 0xfc);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_216, levels, 216, 15, &r) == 0 && r.page == 1 && r.reg == 1);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_216, levels, 216, 18, &r) == 0 && r.reg == 0x37 && r.reg + r.len - 1 == 0x48);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_108, levels, 108, 14, &r) == 0 && r.page == 0 && r.reg == 0xeb && r.reg + r.len - 1 == 0xf3);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_108, levels, 108, 18, &r) == 0 && r.page == 1 && r.reg == 0x37 && r.reg + r.len - 1 == 0x3f);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_108, levels, 108, 19, &r) == -EINVAL);
    CHECK(nrf54lm20a_chroma_pack_row(NRF54LM20A_CHROMA_108, levels, 216, 1, &r) == -EINVAL);
    for (unsigned int i = 0; i < NRF54LM20A_RGB_BANKS; ++i) {
        struct nrf54lm20a_chroma_bank b = nrf54lm20a_chroma_banks[i];
        size_t len = b.model == NRF54LM20A_CHROMA_108 ? 108u : 216u;
        memset(&m, 0, sizeof(m)); memset(&d, 0, sizeof(d));
        m.addr = b.addr7; m.small = len == 108;
        CHECK(nrf54lm20a_chroma_start(&d, &bus, b, 9) == -ERANGE && m.calls == 0);
        CHECK(nrf54lm20a_chroma_start(&d, &bus, (struct nrf54lm20a_chroma_bank){b.model, 0x7f}, 8) == -EINVAL && m.calls == 0);
        CHECK(nrf54lm20a_chroma_start(&d, &bus, b, 8) == 0);
        unsigned int init_calls = m.calls;
        CHECK(d.started && !d.fault && m.latches == 1 && m.delays == 5);
        CHECK(m.regs[1][0x60] == (m.small ? 0xb3 : 3) && m.regs[1][0x61] == 8);
        CHECK(m.regs[1][0x49] == 0xff && m.regs[1][0x5a] == 0xff);
        CHECK(nrf54lm20a_chroma_apply(&d, levels, len) == 0 && m.latches == 2);
        /* Independent per-cell lookup verifies all 108/216 logical values. */
        for (unsigned int cs = 0; cs < 18; ++cs) {
            unsigned int p = cs >= 14, base = 1 + cs % 14 * 18;
            for (unsigned int sw = 0; sw < len / 18; ++sw) {
                unsigned int reg = base + (sw / 2) * 3 + sw % 2;
                CHECK(m.active[p][reg] == levels[sw * 18 + cs]);
                CHECK(m.active[p][base + (sw / 2) * 3 + 2] == 0);
            }
            if (m.small) for (unsigned int j = 9; j < 18; ++j) CHECK(m.active[p][base + j] == 0);
        }
        unsigned int apply_calls = m.calls - init_calls;
        unsigned int before = m.calls;
        CHECK(nrf54lm20a_chroma_apply(&d, levels, len) == 0 && m.calls == before);
        CHECK(nrf54lm20a_chroma_stop(&d) == 0 && !d.started && m.regs[1][0x61] == 0 && !(m.regs[1][0x60] & 1));
        /* Fail each init transaction, then each frame transaction. */
        for (unsigned int k = 1; k <= init_calls; ++k) {
            memset(&m, 0, sizeof(m)); memset(&d, 0, sizeof(d));
            m.addr = b.addr7; m.small = len == 108; m.fail_at = k;
            CHECK(nrf54lm20a_chroma_start(&d, &bus, b, 8) < 0 && d.fault && !d.started);
            CHECK(m.regs[1][0x61] == 0 && !(m.regs[1][0x60] & 1));
        }
        for (unsigned int k = 1; k <= apply_calls; ++k) {
            memset(&m, 0, sizeof(m)); memset(&d, 0, sizeof(d));
            m.addr = b.addr7; m.small = len == 108;
            CHECK(nrf54lm20a_chroma_start(&d, &bus, b, 8) == 0);
            m.fail_at = m.calls + k;
            CHECK(nrf54lm20a_chroma_apply(&d, levels, len) < 0 && d.fault && !d.started);
            CHECK(m.regs[1][0x61] == 0 && !(m.regs[1][0x60] & 1) && d.committed[0] == 0);
            CHECK(nrf54lm20a_chroma_apply(&d, levels, len) == -EIO);
        }
        memset(&m, 0, sizeof(m)); memset(&d, 0, sizeof(d));
        m.addr = b.addr7; m.small = len == 108; m.bad_read = true;
        CHECK(nrf54lm20a_chroma_start(&d, &bus, b, 8) == -EIO && d.fault);
    }
    return 0;
}

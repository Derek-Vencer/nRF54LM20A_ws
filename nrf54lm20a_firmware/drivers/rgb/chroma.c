#include "chroma.h"
#include <errno.h>
#include <string.h>

/* Register behavior: CHROMA-216 U1658A Rev.C pp.16-22 and
 * CHROMA-108 U1659A Rev.C pp.11-16. Board straps are schematic-derived. */
const struct nrf54lm20a_chroma_bank nrf54lm20a_chroma_banks[NRF54LM20A_RGB_BANKS] = {
    {NRF54LM20A_CHROMA_216, 0x60}, {NRF54LM20A_CHROMA_216, 0x63}, {NRF54LM20A_CHROMA_108, 0x6f}
};
static unsigned int rows(enum nrf54lm20a_chroma_model model)
{
    return model == NRF54LM20A_CHROMA_216 ? 12u : model == NRF54LM20A_CHROMA_108 ? 6u : 0u;
}
static uint8_t config(enum nrf54lm20a_chroma_model model)
{
    /* CHROMA-108 needs SWS=1011 for SW1..6. Both PWMM=01. SSD=0. */
    return model == NRF54LM20A_CHROMA_216 ? 0x02u : 0xb2u;
}
static bool valid_bank(struct nrf54lm20a_chroma_bank bank)
{
    if (bank.model == NRF54LM20A_CHROMA_216) return bank.addr7 >= 0x60 && bank.addr7 <= 0x6f;
    return bank.model == NRF54LM20A_CHROMA_108 && (bank.addr7 == 0x60 ||
        bank.addr7 == 0x65 || bank.addr7 == 0x6a || bank.addr7 == 0x6f);
}
int nrf54lm20a_chroma_pack_row(enum nrf54lm20a_chroma_model model, const uint8_t *levels,
                            size_t len, unsigned int cs, struct nrf54lm20a_chroma_row *out)
{
    unsigned int n = rows(model);
    if (!out || !levels || !n || len != n * 18u || cs < 1 || cs > 18) return -EINVAL;
    struct nrf54lm20a_chroma_row r = {0};
    /* CS1..14 on page 0; CS15..18 on page 1. The CS stride is
     * 18 registers even for CHROMA-108, which has 9-byte holes. */
    r.page = cs > 14u;
    r.reg = (uint8_t)(1u + ((cs - 1u) % 14u) * 18u);
    r.len = (uint8_t)(n * 3u / 2u);
    for (unsigned int sw = 0; sw < n; sw += 2u) {
        unsigned int i = sw / 2u * 3u;
        r.data[i] = levels[sw * 18u + cs - 1u];
        r.data[i + 1u] = levels[(sw + 1u) * 18u + cs - 1u];
        r.data[i + 2u] = 0; /* Shared low nibbles zero in 8-bit mode. */
    }
    *out = r;
    return 0;
}
static int write_reg(struct nrf54lm20a_chroma_device *d, uint8_t reg, uint8_t val)
{
    const uint8_t data[] = {reg, val};
    return d->bus.write(d->bus.ctx, d->bank.addr7, data, sizeof(data));
}
static int page(struct nrf54lm20a_chroma_device *d, uint8_t p)
{
    int rc = write_reg(d, 0xff, 0xc5);
    return rc ? rc : write_reg(d, 0xfe, p);
}
static int read_check(struct nrf54lm20a_chroma_device *d, uint8_t reg, uint8_t want)
{
    uint8_t actual = 0;
    int rc = d->bus.read(d->bus.ctx, d->bank.addr7, reg, &actual);
    return rc ? rc : actual == want ? 0 : -EIO;
}
static int pwm(struct nrf54lm20a_chroma_device *d, const uint8_t *levels, size_t len)
{
    for (unsigned int cs = 1; cs <= 18; ++cs) {
        struct nrf54lm20a_chroma_row r;
        int rc = nrf54lm20a_chroma_pack_row(d->bank.model, levels, len, cs, &r);
        if (rc) return rc;
        if (cs == 1 || cs == 15) {
            rc = page(d, r.page);
            if (rc) return rc;
        }
        uint8_t packet[1 + NRF54LM20A_CHROMA_ROW_BYTES];
        packet[0] = r.reg;
        memcpy(packet + 1, r.data, r.len);
        rc = d->bus.write(d->bus.ctx, d->bank.addr7, packet, r.len + 1u);
        if (rc) return rc;
    }
    return 0; /* Last write is on page 1. */
}
static int blank(struct nrf54lm20a_chroma_device *d)
{
    int rc = page(d, 1);
    if (rc) return rc;
    int a = write_reg(d, 0x61, 0);
    int b = write_reg(d, 0x60, config(d->bank.model));
    return a ? a : b;
}
static int fail(struct nrf54lm20a_chroma_device *d, int rc)
{
    d->fault = true;
    d->started = false;
    (void)blank(d); /* Failure to blank is possible; external SDB is required. */
    return rc < 0 ? rc : -EIO;
}
int nrf54lm20a_chroma_start(struct nrf54lm20a_chroma_device *d, const struct nrf54lm20a_chroma_bus *bus,
                         struct nrf54lm20a_chroma_bank bank, uint8_t gcc)
{
    if (!d || !bus || !bus->write || !bus->read || !bus->delay_ms || !valid_bank(bank)) return -EINVAL;
    if (gcc > NRF54LM20A_CHROMA_LAB_GCC_MAX) return -ERANGE;
    if (d->started || d->fault) return -EBUSY;
    d->bus = *bus;
    d->bank = bank;
    int rc = page(d, 1);
    if (!rc) rc = write_reg(d, 0xdf, 0xae);
    if (rc) return fail(d, rc);
    /* Engineering wait, not a specified vendor minimum. */
    d->bus.delay_ms(d->bus.ctx, NRF54LM20A_CHROMA_RESET_WAIT_MS);
    rc = blank(d);
    if (!rc) rc = read_check(d, 0x61, 0);
    if (!rc) rc = read_check(d, 0x60, config(bank.model));
    uint8_t scale[19];
    scale[0] = 0x49;
    memset(scale + 1, 0xff, 18);
    if (!rc) rc = d->bus.write(d->bus.ctx, bank.addr7, scale, sizeof(scale));
    if (!rc) rc = write_reg(d, 0x63, 0); /* PFS=000; SCM off; no random scan. */
    memset(d->committed, 0, sizeof(d->committed));
    if (!rc) rc = pwm(d, d->committed, rows(bank.model) * 18u);
    /* FDh latch requires SDB high and SSD=1. Keep GCC=0 until blank latched. */
    if (!rc) rc = write_reg(d, 0x60, config(bank.model) | 1u);
    if (!rc) rc = read_check(d, 0x60, config(bank.model) | 1u);
    if (!rc) rc = write_reg(d, 0xfd, 0);
    if (!rc) rc = write_reg(d, 0x61, gcc);
    if (!rc) rc = read_check(d, 0x61, gcc);
    if (rc) return fail(d, rc);
    d->started = true;
    return 0;
}
int nrf54lm20a_chroma_apply(struct nrf54lm20a_chroma_device *d, const uint8_t *levels, size_t len)
{
    if (!d || !levels || len != rows(d->bank.model) * 18u || !len) return -EINVAL;
    if (!d->started || d->fault) return -EIO;
    if (!memcmp(d->committed, levels, len)) return 0;
    int rc = pwm(d, levels, len);
    if (!rc) rc = write_reg(d, 0xfd, 0);
    if (rc) return fail(d, rc);
    memcpy(d->committed, levels, len);
    return 0;
}
int nrf54lm20a_chroma_stop(struct nrf54lm20a_chroma_device *d)
{
    if (!d || !d->bus.write || !valid_bank(d->bank)) return -EINVAL;
    int rc = blank(d);
    d->started = false;
    if (rc) d->fault = true;
    return rc;
}

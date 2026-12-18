#include "rgb_core.h"
#include <errno.h>
#include <string.h>

static const uint16_t offsets[] = {0, 216, 432, 540};
static const uint8_t rows[] = {12, 12, 6};
_Static_assert(sizeof(struct nrf54lm20a_rgb_frame) == NRF54LM20A_RGB_CHANNELS, "frame size");

static size_t channel(unsigned int bank, unsigned int sw, unsigned int cs)
{
    return offsets[bank] + (sw - 1u) * 18u + cs - 1u;
}

static uint8_t scale(uint8_t level, uint8_t brightness)
{
    return (uint8_t)(((uint32_t)level * brightness + 127u) / 255u);
}

int nrf54lm20a_rgb_render(const struct nrf54lm20a_rgb_route *routes,
                        const struct nrf54lm20a_rgb_color *colors,
                        size_t count, uint8_t brightness,
                        struct nrf54lm20a_rgb_frame *out)
{
    uint8_t used[(NRF54LM20A_RGB_CHANNELS + 7u) / 8u] = {0};
    if (!out || (count && (!routes || !colors))) return -EINVAL;
    if (count > NRF54LM20A_RGB_MAX_PIXELS) return -ERANGE;
    for (size_t i = 0; i < count; ++i) {
        const struct nrf54lm20a_rgb_route *r = &routes[i];
        if (r->bank >= NRF54LM20A_RGB_BANKS || !r->sw || r->sw > rows[r->bank])
            return -ERANGE;
        const uint8_t cs[] = {r->r_cs, r->g_cs, r->b_cs};
        for (unsigned int c = 0; c < 3u; ++c) {
            if (!cs[c] || cs[c] > 18u) return -ERANGE;
            size_t n = channel(r->bank, r->sw, cs[c]);
            uint8_t bit = (uint8_t)(1u << (n % 8u));
            if (used[n / 8u] & bit) return -EEXIST;
            used[n / 8u] |= bit;
        }
    }
    memset(out->level, 0, sizeof(out->level));
    for (size_t i = 0; i < count; ++i) {
        const struct nrf54lm20a_rgb_route *r = &routes[i];
        out->level[channel(r->bank, r->sw, r->r_cs)] = scale(colors[i].r, brightness);
        out->level[channel(r->bank, r->sw, r->g_cs)] = scale(colors[i].g, brightness);
        out->level[channel(r->bank, r->sw, r->b_cs)] = scale(colors[i].b, brightness);
    }
    return 0;
}

const uint8_t *nrf54lm20a_rgb_bank(const struct nrf54lm20a_rgb_frame *frame,
                               unsigned int bank, size_t *len)
{
    if (len) *len = 0;
    if (!frame || bank >= NRF54LM20A_RGB_BANKS || !len) return NULL;
    *len = offsets[bank + 1u] - offsets[bank];
    return &frame->level[offsets[bank]];
}

uint8_t nrf54lm20a_rgb_dirty_banks(const struct nrf54lm20a_rgb_frame *previous,
                                const struct nrf54lm20a_rgb_frame *next)
{
    if (!previous || !next) return NRF54LM20A_RGB_ALL_BANKS;
    uint8_t mask = 0;
    for (unsigned int b = 0; b < NRF54LM20A_RGB_BANKS; ++b) {
        if (memcmp(&previous->level[offsets[b]], &next->level[offsets[b]],
                   offsets[b + 1u] - offsets[b])) mask |= (uint8_t)(1u << b);
    }
    return mask;
}

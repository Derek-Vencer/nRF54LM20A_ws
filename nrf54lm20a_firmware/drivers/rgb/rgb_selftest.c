#include "rgb_core.h"
#include <errno.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int nrf54lm20a_rgb_selftest(void)
{
    /* Static scratch: avoid consuming the embedded main thread stack. */
    static struct nrf54lm20a_rgb_frame frame, saved;
    static struct nrf54lm20a_rgb_route map[NRF54LM20A_RGB_MAX_PIXELS];
    static struct nrf54lm20a_rgb_color colors[NRF54LM20A_RGB_MAX_PIXELS];
    size_t len = 0;
    CHECK(nrf54lm20a_rgb_render(NULL, NULL, 0, 255, &frame) == 0);
    CHECK(nrf54lm20a_rgb_bank(&frame, 0, &len) == frame.level && len == 216);
    CHECK(nrf54lm20a_rgb_bank(&frame, 1, &len) == frame.level + 216 && len == 216);
    CHECK(nrf54lm20a_rgb_bank(&frame, 2, &len) == frame.level + 432 && len == 108);
    CHECK(!nrf54lm20a_rgb_bank(&frame, 3, &len) && !len);
    CHECK(!nrf54lm20a_rgb_bank(NULL, 0, &len) && !len);
    CHECK(!nrf54lm20a_rgb_bank(&frame, 0, NULL));
    map[0] = (struct nrf54lm20a_rgb_route){0, 1, 3, 1, 2};
    map[1] = (struct nrf54lm20a_rgb_route){2, 6, 16, 18, 17};
    colors[0] = (struct nrf54lm20a_rgb_color){255, 128, 1};
    colors[1] = (struct nrf54lm20a_rgb_color){0, 255, 64};
    saved = frame;
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 128, &frame) == 0);
    CHECK(frame.level[0] == 64 && frame.level[1] == 1 && frame.level[2] == 128);
    CHECK(frame.level[537] == 0 && frame.level[538] == 32 && frame.level[539] == 128);
    for (size_t i = 3; i < 537; ++i) CHECK(frame.level[i] == 0);
    CHECK(nrf54lm20a_rgb_dirty_banks(&saved, &frame) == 5u);
    CHECK(nrf54lm20a_rgb_dirty_banks(&frame, &frame) == 0u);
    CHECK(nrf54lm20a_rgb_dirty_banks(NULL, &frame) == NRF54LM20A_RGB_ALL_BANKS);
    saved = frame;
    map[1] = map[0];
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -EEXIST);
    map[1] = (struct nrf54lm20a_rgb_route){1, 1, 1, 2, 1};
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -EEXIST);
    map[1] = (struct nrf54lm20a_rgb_route){2, 7, 1, 2, 3};
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -ERANGE);
    map[1].bank = 3;
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -ERANGE);
    map[1] = (struct nrf54lm20a_rgb_route){1, 0, 1, 2, 3};
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -ERANGE);
    map[1] = (struct nrf54lm20a_rgb_route){1, 1, 0, 2, 3};
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -ERANGE);
    map[1].r_cs = 19;
    CHECK(nrf54lm20a_rgb_render(map, colors, 2, 255, &frame) == -ERANGE);
    CHECK(nrf54lm20a_rgb_render(map, colors, NRF54LM20A_RGB_MAX_PIXELS + 1u, 255, &frame) == -ERANGE);
    CHECK(nrf54lm20a_rgb_render(NULL, colors, 1, 255, &frame) == -EINVAL);
    CHECK(nrf54lm20a_rgb_render(map, NULL, 1, 255, &frame) == -EINVAL);
    CHECK(nrf54lm20a_rgb_render(map, colors, 1, 255, NULL) == -EINVAL);
    CHECK(!memcmp(&saved, &frame, sizeof(frame)));

    /* Synthetic capacity fixture, not the physical key/LED layout. */
    size_t n = 0;
    for (unsigned int b = 0; b < 3; ++b) {
        for (unsigned int sw = 1; sw <= (b == 2 ? 6u : 12u); ++sw) {
            for (unsigned int cs = 1; cs <= 18; cs += 3) {
                map[n] = (struct nrf54lm20a_rgb_route){(uint8_t)b, (uint8_t)sw,
                    (uint8_t)cs, (uint8_t)(cs + 1), (uint8_t)(cs + 2)};
                colors[n++] = (struct nrf54lm20a_rgb_color){255, 255, 255};
            }
        }
    }
    CHECK(n == NRF54LM20A_RGB_MAX_PIXELS);
    CHECK(nrf54lm20a_rgb_render(map, colors, n, 255, &frame) == 0);
    for (size_t i = 0; i < sizeof(frame.level); ++i) CHECK(frame.level[i] == 255);
    saved = frame;
    CHECK(nrf54lm20a_rgb_render(map, colors, n, 0, &frame) == 0);
    for (size_t i = 0; i < sizeof(frame.level); ++i) CHECK(frame.level[i] == 0);
    CHECK(nrf54lm20a_rgb_dirty_banks(&saved, &frame) == NRF54LM20A_RGB_ALL_BANKS);
    CHECK(nrf54lm20a_rgb_render(map, colors, n, 255, &frame) == 0);
    CHECK(nrf54lm20a_rgb_render(NULL, NULL, 0, 255, &frame) == 0);
    for (size_t i = 0; i < sizeof(frame.level); ++i) CHECK(frame.level[i] == 0);
    return 0;
}

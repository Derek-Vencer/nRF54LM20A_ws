#include "controls.h"
#include <errno.h>
#include <stddef.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static int sample(struct nrf54lm20a_encoder *e, uint8_t ab)
{
    int8_t step = 0;
    return nrf54lm20a_encoder_sample(e, ab, &step) ? 99 : step;
}
int nrf54lm20a_controls_selftest(void)
{
    struct nrf54lm20a_encoder e[NRF54LM20A_ENCODERS] = {0};
    CHECK(nrf54lm20a_encoder_init(&e[0], (struct nrf54lm20a_encoder_config){0, 3, false}) == -EINVAL);
    CHECK(sample(&e[0], 0) == 99);
    CHECK(nrf54lm20a_encoder_init(&e[0], (struct nrf54lm20a_encoder_config){0, 4, false}) == 0);
    CHECK(nrf54lm20a_encoder_init(&e[1], (struct nrf54lm20a_encoder_config){3, 2, true}) == 0);
    CHECK(sample(&e[0], 1) == 0 && sample(&e[0], 3) == 0 && sample(&e[0], 2) == 0);
    CHECK(sample(&e[0], 0) == 0); /* Startup mid-detent must not emit. */
    CHECK(sample(&e[0], 1) == 0 && sample(&e[0], 0) == 0); /* Bounce. */
    CHECK(sample(&e[0], 1) == 0 && sample(&e[0], 1) == 0 && sample(&e[0], 3) == 0);
    CHECK(sample(&e[1], 3) == 0 && sample(&e[1], 2) == 0 && sample(&e[1], 0) == -1);
    CHECK(sample(&e[0], 2) == 0 && sample(&e[0], 0) == 1);
    CHECK(sample(&e[0], 2) == 0 && sample(&e[0], 3) == 0 && sample(&e[0], 1) == 0 && sample(&e[0], 0) == -1);
    CHECK(sample(&e[0], 3) == 0 && e[0].invalid == 1 && !e[0].synced);
    CHECK(sample(&e[0], 2) == 0 && sample(&e[0], 0) == 0);
    CHECK(sample(&e[0], 1) == 0 && sample(&e[0], 3) == 0);
    nrf54lm20a_encoder_resync(&e[0]);
    CHECK(sample(&e[0], 2) == 0 && sample(&e[0], 0) == 0 && sample(&e[0], 4) == 99);
    CHECK(sample(&e[1], 2) == 0 && sample(&e[1], 3) == 1);
    CHECK(sample(&e[1], 0) == 0 && e[1].invalid == 1); /* Diagonal. */
    CHECK(sample(&e[1], 1) == 0 && sample(&e[1], 3) == -1);

    struct nrf54lm20a_media m;
    struct nrf54lm20a_media_action a;
    nrf54lm20a_media_init(&m);
    CHECK(nrf54lm20a_media_enqueue(&m, NRF54LM20A_MEDIA_NEXT) == -ENOTCONN);
    CHECK(nrf54lm20a_media_enqueue(&m, 0) == -EINVAL);
    CHECK(nrf54lm20a_media_tick(&m, 0, &a) == 0);
    CHECK(nrf54lm20a_media_link(&m, true, 7) == 0);
    CHECK(nrf54lm20a_media_tick(&m, 0, &a) == 1 && a.usage == 0 && a.epoch == 7);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 8, 0, 1) == -ESTALE);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 7, 0, 1) == 0);
    CHECK(nrf54lm20a_media_enqueue(&m, 0x2f) == -EINVAL); /* Not consumer mic mute. */
    for (unsigned int i = 0; i < NRF54LM20A_MEDIA_CAPACITY; ++i)
        CHECK(nrf54lm20a_media_enqueue(&m, i % 2 ? NRF54LM20A_MEDIA_NEXT : NRF54LM20A_MEDIA_VOL_UP) == 0);
    CHECK(nrf54lm20a_media_enqueue(&m, NRF54LM20A_MEDIA_MUTE) == -ENOSPC && m.dropped == 1);
    uint32_t t = 2;
    for (unsigned int i = 0; i < NRF54LM20A_MEDIA_CAPACITY; ++i) {
        CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1 && a.usage == (i % 2 ? NRF54LM20A_MEDIA_NEXT : NRF54LM20A_MEDIA_VOL_UP));
        CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 0);
        CHECK(nrf54lm20a_media_complete(&m, a.token, 7, 0, t++) == 0 && m.pressed);
        CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1 && a.usage == 0);
        CHECK(nrf54lm20a_media_complete(&m, a.token, 7, 0, t++) == 0 && !m.pressed);
    }
    CHECK(!m.count && nrf54lm20a_media_tick(&m, t++, &a) == 0);
    CHECK(nrf54lm20a_media_enqueue(&m, NRF54LM20A_MEDIA_PLAY_PAUSE) == 0);
    CHECK(nrf54lm20a_media_enqueue(&m, NRF54LM20A_MEDIA_PLAY_PAUSE) == 0);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1 && a.usage == NRF54LM20A_MEDIA_PLAY_PAUSE);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 7, 0, t++) == 0);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1 && a.usage == 0);
    uint32_t stale = a.token;
    CHECK(nrf54lm20a_media_link(&m, false, 8) == 0 && m.dropped == 3 && !m.count);
    CHECK(nrf54lm20a_media_complete(&m, stale, 7, 0, t++) == -ESTALE);
    CHECK(nrf54lm20a_media_link(&m, true, 8) == 0);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1 && a.usage == 0 && a.token != stale);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 8, 0, t++) == 0);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 0); /* No replay. */
    CHECK(nrf54lm20a_media_enqueue(&m, NRF54LM20A_MEDIA_PREV) == 0);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == 1);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 8, -EIO, t++) == -EIO && m.dropped == 4);
    CHECK(nrf54lm20a_media_tick(&m, t++, &a) == -EIO);
    nrf54lm20a_media_init(&m);
    CHECK(nrf54lm20a_media_link(&m, true, 1) == 0);
    CHECK(nrf54lm20a_media_tick(&m, UINT32_MAX - 499u, &a) == 1);
    CHECK(nrf54lm20a_media_tick(&m, 499, &a) == 0);
    CHECK(nrf54lm20a_media_tick(&m, 500, &a) == -ETIMEDOUT);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 1, 0, 501) == -ESTALE);
    nrf54lm20a_media_init(&m);
    CHECK(nrf54lm20a_media_link(&m, true, 1) == 0);
    CHECK(nrf54lm20a_media_tick(&m, 0, &a) == 1);
    CHECK(nrf54lm20a_media_complete(&m, a.token, 1, 0, 1000) == -ETIMEDOUT);
    nrf54lm20a_media_init(&m);
    CHECK(nrf54lm20a_media_link(&m, true, 1) == 0);
    m.next_token = UINT32_MAX;
    CHECK(nrf54lm20a_media_tick(&m, 0, &a) == -EOVERFLOW);
    return 0;
}

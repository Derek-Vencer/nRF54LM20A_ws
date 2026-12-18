#include "matrix_filter.h"
#include <errno.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int nrf54lm20a_filter_selftest(void)
{
    /* Static scratch avoids adding a large stack frame to the boot test. */
    static struct nrf54lm20a_debounce d;
    static struct nrf54lm20a_keymap map;
    const struct nrf54lm20a_debounce_config cfg = {1000u, 3000u, 2000u};
    struct nrf54lm20a_matrix_frame raw = {0};
    struct nrf54lm20a_key_state keys = {0}, saved;
    CHECK(nrf54lm20a_debounce_init(&d, cfg) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 0u) == 0);
    raw.s[0] = 1u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 100u) == 0);
    raw.s[0] = 0u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 500u) == 0);
    raw.s[0] = 1u;
    raw.s[7] = UINT32_C(1) << 16;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 600u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 1599u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 1600u) == 2);
    CHECK(d.stable.s[0] == 1u && d.stable.s[7] == raw.s[7]);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 1700u) == 0);
    raw.s[0] = 0u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 1800u) == 0);
    raw.s[0] = 1u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 2000u) == 0);
    raw.s[0] = 0u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 2100u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 4000u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 5099u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 5100u) == 1);
    CHECK(d.stable.s[0] == 0u && d.stable.s[7] == raw.s[7]);
    raw.s[0] = 1u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 5200u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 10000u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 11000u) == 1);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 10999u) == -ERANGE);
    CHECK(d.last_us == 11000u && d.stable.s[0] == 1u);
    raw.s[0] |= UINT32_C(1) << 31;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 12000u) == -ERANGE);
    CHECK(d.last_us == 11000u && d.stable.s[0] == 1u);

    CHECK(nrf54lm20a_debounce_init(&d, cfg) == 0);
    raw.s[0] = 1u;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, UINT32_MAX - 500u) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 499u) == 2);
    CHECK(nrf54lm20a_debounce_init(&d, (struct nrf54lm20a_debounce_config){0, 0, 2000}) == 0);
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 0u) == 2);
    for (unsigned int s = 0; s < NRF54LM20A_MATRIX_S; ++s) raw.s[s] = NRF54LM20A_MATRIX_R_MASK;
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 1u) == 134);
    memset(&raw, 0, sizeof(raw));
    CHECK(nrf54lm20a_debounce_update(&d, &raw, 2u) == 136);
    CHECK(nrf54lm20a_debounce_init(&d, (struct nrf54lm20a_debounce_config){1, 1, 0}) == -EINVAL);

    /* Synthetic fixture only, NOT the nRF54LM20A key layout. */
    memset(&map, 0, sizeof(map));
    map.usage[0][0] = 0x04;
    map.usage[0][1] = 0x04;
    map.usage[7][16] = 0xe1;
    raw.s[0] = 7u;
    raw.s[7] = UINT32_C(1) << 16;
    CHECK(nrf54lm20a_keymap_apply(&map, &raw, &keys) == 0);
    CHECK(nrf54lm20a_key_pressed(&keys, 0x04) && nrf54lm20a_key_pressed(&keys, 0xe1));
    CHECK(!nrf54lm20a_key_pressed(&keys, 0) && !nrf54lm20a_key_pressed(&keys, 0x05));
    raw.s[0] = 2u;
    CHECK(nrf54lm20a_keymap_apply(&map, &raw, &keys) == 0);
    CHECK(nrf54lm20a_key_pressed(&keys, 0x04));
    raw.s[0] = 0u;
    CHECK(nrf54lm20a_keymap_apply(&map, &raw, &keys) == 0);
    CHECK(!nrf54lm20a_key_pressed(&keys, 0x04) && nrf54lm20a_key_pressed(&keys, 0xe1));
    saved = keys;
    map.usage[0][0] = 0xff;
    CHECK(nrf54lm20a_keymap_apply(&map, &raw, &keys) == -ERANGE);
    CHECK(memcmp(&saved, &keys, sizeof(keys)) == 0);
    map.usage[0][0] = 0x04;
    raw.s[0] = UINT32_C(1) << 31;
    CHECK(nrf54lm20a_keymap_apply(&map, &raw, &keys) == -ERANGE);
    CHECK(memcmp(&saved, &keys, sizeof(keys)) == 0);
    return 0;
}

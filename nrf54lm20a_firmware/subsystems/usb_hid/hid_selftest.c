#include "hid_report.h"
#include <errno.h>
#include <stddef.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static void set_key(struct nrf54lm20a_key_state *keys, unsigned int u)
{
    keys->bits[u / 32u] |= UINT32_C(1) << (u % 32u);
}

int nrf54lm20a_hid_selftest(void)
{
    struct nrf54lm20a_key_state keys = {0};
    uint8_t report[NRF54LM20A_NKRO_SIZE], saved[NRF54LM20A_NKRO_SIZE];
    /* Check short-item report bit lengths and no Report ID in descriptor. */
    unsigned int size = 0, count = 0, in_bits = 0, out_bits = 0;
    for (unsigned int i = 0; i < nrf54lm20a_nkro_descriptor_size;) {
        uint8_t tag = nrf54lm20a_nkro_descriptor[i++];
        unsigned int n = tag & 3u;
        CHECK(tag != 0xfeu && n <= 1u && i + n <= nrf54lm20a_nkro_descriptor_size);
        unsigned int value = n ? nrf54lm20a_nkro_descriptor[i] : 0u;
        i += n;
        CHECK((tag & 0xfcu) != 0x84u);
        if (tag == 0x75u) size = value;
        if (tag == 0x95u) count = value;
        if (tag == 0x81u) in_bits += size * count;
        if (tag == 0x91u) out_bits += size * count;
    }
    CHECK(in_bits == NRF54LM20A_NKRO_SIZE * 8u && out_bits == 8u);
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == 0);
    for (unsigned int i = 0; i < sizeof(report); ++i) CHECK(report[i] == 0);
    set_key(&keys, 0xe0); set_key(&keys, 0xe7);
    for (unsigned int u = 4; u < 24; ++u) set_key(&keys, u);
    set_key(&keys, 0xdf);
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == 0);
    CHECK(report[0] == 0x81 && report[1] == 0xff && report[2] == 0xff);
    CHECK(report[3] == 0x0f && report[28] == 0x08);
    for (unsigned int i = 4; i < 28; ++i) CHECK(report[i] == 0);
    memset(&keys, 0, sizeof(keys));
    for (unsigned int u = 4; u <= 0xe7; ++u) set_key(&keys, u);
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == 0);
    for (unsigned int i = 0; i < 28; ++i) CHECK(report[i] == 0xff);
    CHECK(report[28] == 0x0f);
    memcpy(saved, report, sizeof(report));
    set_key(&keys, 1);
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == -ERANGE);
    CHECK(memcmp(saved, report, sizeof(report)) == 0);
    keys.bits[0] &= ~UINT32_C(2); set_key(&keys, 0xe8);
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == -ERANGE);
    CHECK(memcmp(saved, report, sizeof(report)) == 0);
    CHECK(nrf54lm20a_nkro_encode(NULL, report) == -EINVAL);
    CHECK(nrf54lm20a_nkro_encode(&keys, NULL) == -EINVAL);
    memset(&keys, 0, sizeof(keys));
    CHECK(nrf54lm20a_nkro_encode(&keys, report) == 0);
    for (unsigned int i = 0; i < sizeof(report); ++i) CHECK(report[i] == 0);
    return 0;
}
